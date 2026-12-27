#include "diagnostic_log.h"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <ctime>
#include <cstring>
#include <memory>
#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace la::diag {
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
using namespace std::chrono;
namespace {
const char* reason(End r) {
    switch (r) {
    case End::User:return "manual"; case End::Timeout:return "one_hour";
    case End::Shutdown:return "client_shutdown"; case End::Size:return "size_limit";
    case End::WriteError:return "write_error"; default:return "unknown";
    }
}
// Exclusive creation: two TS processes / plugin variants must never overwrite a report.
std::FILE* createNew(const fs::path& name){
#ifdef _WIN32
    HANDLE h=CreateFileW(name.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE)return nullptr;
    int fd=_open_osfhandle(reinterpret_cast<intptr_t>(h),_O_BINARY|_O_WRONLY);
    if(fd<0){CloseHandle(h);return nullptr;}
    std::FILE* f=_fdopen(fd,"wb");if(!f)_close(fd);return f;
#else
    int fd=::open(name.c_str(),O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
    if(fd<0)return nullptr;
    auto* f=fdopen(fd,"wb");if(!f)::close(fd);return f;
#endif
}
bool append(std::FILE* f,const char* text, size_t n) noexcept {
    return std::fwrite(text,1,n,f)==n && std::fflush(f)==0;
}
bool syncFile(std::FILE* f) noexcept {
#ifdef _WIN32
    return _commit(_fileno(f))==0;
#else
    return ::fsync(fileno(f))==0;
#endif
}
struct Window {
    Frame last;
    std::array<Level,StageCount> totals{};
    uint64_t count=0,clipped=0,mixing=0,capturing=0,denoised=0,send=0;
    void merge(const Frame& f){
        last=f;++count;clipped+=f.clipped;mixing+=f.mixing;capturing+=f.capture;
        denoised+=f.denoiseEdited;send+=f.forceRequested;
        for(unsigned i=0;i<StageCount;++i)totals[i].merge(f.level[i]);
    }
};
void formatLevel(char (&out)[80],const Level& l){
    if(!l.n){std::snprintf(out,sizeof(out),"na");return;}
    if(!l.peak){std::snprintf(out,sizeof(out),"-inf/-inf");return;}
    const double rms=std::sqrt(static_cast<double>(l.squares)/static_cast<double>(l.n));
    std::snprintf(out,sizeof(out),"%.1f/%.1f",20*std::log10(l.peak/32768.),20*std::log10(rms/32768.));
}
}
void Level::add(const short* s,size_t count) noexcept {
    n+=count;
    for(size_t i=0;i<count;++i){
        const int v=s[i];peak=std::max(peak,static_cast<unsigned>(v<0?-v:v));
        squares+=static_cast<unsigned>(v*v); // int16 squared always fits int32
    }
}
void Level::merge(const Level& r) noexcept {n+=r.n;squares+=r.squares;peak=std::max(peak,r.peak);}
void Recorder::enable(ReadRuntime read){
    std::lock_guard<std::mutex> l(controls_);if(enabled_)return;
    read_=read;enabled_=true;
}
void Recorder::publish(const Frame& f) noexcept {
    if(!f.epoch||f.epoch!=epoch())return;
    const auto h=head_.load(std::memory_order_relaxed), next=(h+1)%N;
    if(next==tail_.load(std::memory_order_acquire)){dropped_.fetch_add(1,std::memory_order_relaxed);return;}
    q_[h]=f;head_.store(next,std::memory_order_release);
}
bool Recorder::pop(Frame& f) noexcept {
    const auto t=tail_.load(std::memory_order_relaxed);
    if(t==head_.load(std::memory_order_acquire))return false;
    f=q_[t];tail_.store((t+1)%N,std::memory_order_release);return true;
}
Start Recorder::start(const fs::path& dir,const char* edition,const char* build) noexcept {
    try{
        std::lock_guard<std::mutex> l(controls_);
        if(!enabled_)return Start::Unavailable;
        if(epoch())return Start::Already; // a second click never restarts the hour
        if(worker_.joinable())worker_.join();
        fs::create_directories(dir);
        // Don't delete reports the user might be collecting. Only own files count.
        uint64_t used=0;unsigned records=0;
        for(const auto& e:fs::directory_iterator(dir)){
            const auto p=e.path();const auto file=p.filename().u8string();
            if(file.rfind("LocalAudio-",0)!=0||p.extension()!=".log"||!fs::is_regular_file(e.symlink_status()))continue;
            auto bytes=e.file_size();
            if(++records>=1000||bytes>=64ull*1024*1024-used)return Start::StorageFull;
            used+=bytes;
        }
        const auto allowance=std::min<uint64_t>(opt_.bytes,64ull*1024*1024-used);
        if(allowance<512)return Start::StorageFull;
        const auto now=std::time(nullptr);std::tm utc{};
#ifdef _WIN32
        if(gmtime_s(&utc,&now)!=0)return Start::Error;
#else
        if(!gmtime_r(&now,&utc))return Start::Error;
#endif
        char date[32],iso[32];
        if(!std::strftime(date,sizeof(date),"%Y%m%d-%H%M%S",&utc)||
           !std::strftime(iso,sizeof(iso),"%Y-%m-%dT%H:%M:%SZ",&utc))return Start::Error;
        std::unique_ptr<std::FILE,int(*)(std::FILE*)> file(nullptr,&std::fclose);
        for(unsigned i=0;i<100&&!file;++i){
            char name[96];std::snprintf(name,sizeof(name),"LocalAudio-%s-%s-%02u.log",edition,date,i);
            const auto candidate=dir/name;file.reset(createNew(candidate));
            if(!file&&!fs::exists(candidate))return Start::Error;
        }
        if(!file)return Start::Error;
        char header[768];const int len=std::snprintf(header,sizeof(header),
            "LocalAudio diagnostic v1 | edition=%s build=%s start_utc=%s limit_s=%lld\n"
            "Scope: outgoing TS capture callback only; aggregate levels are peak/RMS dBFS, na=no samples, -inf=silence.\n"
            "Model: 0=off 1=GTCRN 2=RNNoise 3=DPDFNet. No audio, identity, server or application names.\n"
            "A missing END can indicate an interrupted session; previous complete lines remain readable.\n",
            edition,build,iso,static_cast<long long>(duration_cast<seconds>(opt_.limit).count()));
        if(len<0||static_cast<size_t>(len)>=sizeof(header)||!append(file.get(),header,len)||!syncFile(file.get()))return Start::Error;
        {std::lock_guard<std::mutex> g(signal_);stopRequest_=End::None;}
        if(++serial_==0)++serial_;
        const auto started=Clock::now();
        last_.store(End::None,std::memory_order_release);
        const auto firstDrop=dropped_.load(std::memory_order_relaxed);
        active_.store(serial_,std::memory_order_release);
        try{
            worker_=std::thread(&Recorder::writeLoop,this,serial_,file.get(),static_cast<uint64_t>(len),allowance,firstDrop,started);
            file.release(); // ownership transferred to the writer
        }catch(...){active_.store(0,std::memory_order_release);return Start::Error;}
        return Start::Ok;
    }catch(...){return Start::Error;}
}
void Recorder::finishLocked(End reason) noexcept {
    if(!worker_.joinable())return;
    {std::lock_guard<std::mutex> l(signal_);active_.store(0,std::memory_order_release);stopRequest_=reason;}
    cv_.notify_one();worker_.join();
}
bool Recorder::stop() noexcept {
    std::lock_guard<std::mutex> l(controls_);const bool was=epoch()!=0;finishLocked(End::User);return was;
}
void Recorder::shutdown() noexcept {
    std::lock_guard<std::mutex> l(controls_);enabled_=false;finishLocked(End::Shutdown);
}
void Recorder::writeLoop(uint64_t generation,std::FILE* file,uint64_t bytes,uint64_t allowance,
                         uint64_t previousDrops,Clock::time_point started) noexcept {
    auto next=started+opt_.interval;const auto deadline=started+opt_.limit;
    End end=End::None;
    for(;;){
        {
            std::unique_lock<std::mutex> l(signal_);
            cv_.wait_until(l,std::min(next,deadline),[this]{return stopRequest_!=End::None;});
            const auto now=Clock::now();
            end=now>=deadline?End::Timeout:stopRequest_;
            if(end!=End::None)active_.store(0,std::memory_order_release);
        }
        Window w;Frame f;
        // Bound a drain even if a very fast producer is active. Never block the producer.
        for(unsigned i=0;i<N&&pop(f);++i)if(f.epoch==generation)w.merge(f);
        const auto elapsed=duration_cast<milliseconds>(Clock::now()-started).count();
        const auto drops=dropped_.load(std::memory_order_relaxed);const auto lost=drops-previousDrops;previousDrops=drops;
        char line[1024];int len;
        char state[185]={0};
        if(read_){
            const auto r=read_();std::snprintf(state,sizeof(state),
                " worker_on=%d mix_on=%d keep_mic_on=%d force_send_on=%d configured_gain_pct=%d model=%d configured_strength_pct=%d",
                r.worker,r.mixing,r.keepMic,r.forceSend,r.gainPct,r.model,r.strength);
        }
        if(w.count){
            char levels[StageCount][80];for(unsigned i=0;i<StageCount;++i)formatLevel(levels[i],w.totals[i]);
            len=std::snprintf(line,sizeof(line),
                "t_ms=%lld callbacks=%llu dropped=%llu mic_in=%s mic_post=%s app_in=%s out=%s "
                "app_samples=%llu mix_clipped=%llu mixing_cb=%llu capture_cb=%llu denoise_edit_cb=%llu final_send_flag_cb=%llu "
                "last_channels=%d gain_pct=%d requested_model=%d strength_pct=%d loaded_model=%d wet_pct=%d%s\n",
                static_cast<long long>(elapsed),(unsigned long long)w.count,(unsigned long long)lost,levels[0],levels[1],levels[2],levels[3],
                (unsigned long long)w.totals[AppIn].n,(unsigned long long)w.clipped,(unsigned long long)w.mixing,
                (unsigned long long)w.capturing,(unsigned long long)w.denoised,(unsigned long long)w.send,
                w.last.channels,w.last.gainPercent,w.last.model,w.last.strength,w.last.loaded,w.last.wetPercent,state);
        }else len=std::snprintf(line,sizeof(line),"t_ms=%lld callbacks=0 dropped=%llu%s\n",static_cast<long long>(elapsed),(unsigned long long)lost,state);
        if(len<=0||static_cast<size_t>(len)>=sizeof(line))end=End::WriteError;
        else if(bytes+static_cast<unsigned>(len)+120>allowance)end=End::Size;
        else if(!append(file,line,len))end=End::WriteError;
        else bytes+=static_cast<unsigned>(len);
        if(end!=End::None)break;
        next=Clock::now()+opt_.interval;
    }
    active_.store(0,std::memory_order_release); // no further samples even on disk error
    char foot[120];const int len=std::snprintf(foot,sizeof(foot),"END reason=%s elapsed_ms=%lld\n",reason(end),
        static_cast<long long>(duration_cast<milliseconds>(Clock::now()-started).count()));
    if(len<=0||static_cast<size_t>(len)>=sizeof(foot)||!append(file,foot,len)||!syncFile(file))end=End::WriteError;
    if(std::fclose(file)!=0)end=End::WriteError;
    last_.store(end,std::memory_order_release);
}

void PluginRecorder::enable(ReadRuntime read) noexcept {
    std::lock_guard<std::mutex> l(menu_);
    if(forAudio())return;
    try{
        auto s=std::make_unique<Recorder>();s->enable(read);recorder_.store(s.release(),std::memory_order_release);
    }catch(...){/* Other plugin features remain usable when diagnostic setup fails. */}
}
Start PluginRecorder::start(const fs::path& dir,const char* edition,const char* version) noexcept {
    std::lock_guard<std::mutex> l(menu_);auto* r=forAudio();return r?r->start(dir,edition,version):Start::Unavailable;
}
bool PluginRecorder::stop() noexcept {
    std::lock_guard<std::mutex> l(menu_);auto* r=forAudio();return r&&r->stop();
}
End PluginRecorder::lastEnd() noexcept {
    std::lock_guard<std::mutex> l(menu_);auto* r=forAudio();return r?r->lastEnd():End::None;
}
void PluginRecorder::shutdown() noexcept {
    std::lock_guard<std::mutex> l(menu_);if(auto* r=forAudio())r->shutdown();
}
void PluginRecorder::detachAfterAudioDrain() noexcept {
    std::lock_guard<std::mutex> l(menu_);delete recorder_.exchange(nullptr,std::memory_order_acq_rel);
}
} // namespace la::diag
