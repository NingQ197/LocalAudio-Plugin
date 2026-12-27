// g++ -std=c++17 -pthread tests/diagnostic_log.cpp shared/diagnostic_log.cpp -o diagnostic-log-test
// Run in a scratch directory. For abrupt-exit exercise run --crash DIR and then --recover DIR.
#include "../shared/diagnostic_log.h"
#include <algorithm>
#include <cassert>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif
using namespace std::chrono_literals;
using namespace la::diag;
namespace fs=std::filesystem;
static void ck(bool ok,const char* msg){if(!ok){std::cerr<<"FAIL "<<msg<<std::endl;std::exit(1);}}
static std::string read(const fs::path& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static std::vector<fs::path> logs(const fs::path& d){
    std::vector<fs::path> p;for(auto& f:fs::directory_iterator(d))if(f.path().extension()==".log")p.push_back(f.path());
    std::sort(p.begin(),p.end());return p;
}
static bool contains(const std::string& s,const char* item){return s.find(item)!=std::string::npos;}
template<class Pred> static void await(Pred p,const char* why){
    auto end=std::chrono::steady_clock::now()+5s;
    while(!p()&&std::chrono::steady_clock::now()<end)std::this_thread::sleep_for(3ms);
    ck(p(),why);
}
static Frame frame(Recorder& r){
    Frame f;f.epoch=r.epoch();f.channels=2;f.gainPercent=95;f.model=2;f.loaded=2;f.wetPercent=90;
    f.strength=65;f.mixing=true;f.capture=true;f.forceRequested=true;f.clipped=1;
    short mic[]={0,0,0,0}, app[]={16384,-16384}, out[]={32767,-32768};
    f.level[MicIn].add(mic,4);f.level[MicPost].add(mic,4);f.level[AppIn].add(app,2);f.level[Out].add(out,2);return f;
}
static Options opts(){Options o;o.interval=40ms;o.limit=5s;return o;}
int main(int argc,char** argv){
    if(argc==3&&(std::string(argv[1])=="--crash"||std::string(argv[1])=="--unclean-exit")){
        fs::path d=argv[2];static PluginRecorder host;host.enable(nullptr);
        ck(host.start(d,"audio","test")==Start::Ok,"crash test start");
        auto& r=*host.forAudio();r.publish(frame(r));
        auto p=logs(d).at(0);await([&]{return contains(read(p),"app_in=-6.0/-6.0");},"active record readable");
        if(std::string(argv[1])=="--unclean-exit")std::exit(77); // no ts3plugin_shutdown: no join under DLL teardown
#ifdef _WIN32
        TerminateProcess(GetCurrentProcess(),77);
#else
        std::raise(SIGKILL);
#endif
        return 77;
    }
    if(argc==3&&std::string(argv[1])=="--recover"){
        fs::path d=argv[2];auto p=logs(d).at(0);auto previous=read(p);
        ck(contains(previous,"app_in=-6.0/-6.0")&&!contains(previous,"END reason="),"complete pre-crash line, no false closure");
        Recorder r(opts());r.enable();ck(!r.epoch()&&!r.stop(),"restart does not record");
        ck(logs(d).size()==1&&read(p)==previous,"previous report unchanged");
        ck(r.start(d,"audio","test")==Start::Ok,"start after crash");r.shutdown();
        ck(logs(d).size()==2&&read(p)==previous,"post-crash start creates new file");std::puts("PASS forced exit/restart");return 0;
    }
    ck(argc==2,"pass new scratch path");fs::path root=argv[1];ck(fs::create_directory(root),"new scratch directory");
    ck(Options{}.limit==std::chrono::hours(1),"production limit exactly one hour");
    Recorder r(opts());const auto manual=root/"manual";
    ck(r.start(manual,"audio","test")==Start::Unavailable&&!fs::exists(manual),"disabled by default");
    r.enable();ck(!r.epoch()&&!fs::exists(manual),"init never starts logging");
    ck(r.start(manual,"audio","test")==Start::Ok&&r.start(manual,"audio","test")==Start::Already,"start/repeated start");
    auto first=logs(manual).at(0);ck(contains(read(first),"edition=audio build=test start_utc="),"header immediately readable");
    r.publish(frame(r));ck(r.stop()&&!r.epoch(),"manual stop");auto s=read(first);
    for(auto needle:{"callbacks=1","mic_in=-inf/-inf","mic_post=-inf/-inf","app_in=-6.0/-6.0",
                       "out=0.0/","mix_clipped=1","requested_model=2 strength_pct=65 loaded_model=2 wet_pct=90","END reason=manual"})
        ck(contains(s,needle),needle);
    ck(!r.stop(),"stop idempotent");
    ck(r.start(manual,"screen","test")==Start::Ok,"screen edition start");auto stale=frame(r);
    r.shutdown();auto all=logs(manual);ck(all.size()==2,"unique file each session");
    std::string second;for(auto& p:all)if(p!=first)second=read(p);
    ck(contains(second,"edition=screen")&&contains(second,"END reason=client_shutdown"),"graceful active shutdown");
    ck(r.start(manual,"audio","test")==Start::Unavailable,"late start blocked after shutdown");
    r.enable();ck(!r.epoch(),"re-init is off after shutdown");
    auto after=root/"next";ck(r.start(after,"audio","test")==Start::Ok,"next session");
    r.publish(stale);r.stop();ck(!contains(read(logs(after).at(0)),"app_in="),"stale callback not recorded on restart");
    {auto o=opts();o.limit=220ms;Recorder timed(o);timed.enable(+[]() noexcept -> Runtime {return {true,false,true,true,80,2,30};});auto d=root/"timed";
        auto start=std::chrono::steady_clock::now();ck(timed.start(d,"screen","test")==Start::Ok,"timed begin");
        std::this_thread::sleep_for(40ms);ck(timed.start(d,"screen","test")==Start::Already,"repeat start/timeout");
        await([&]{return timed.lastEnd()==End::Timeout;},"automatic idle timeout with no audio callbacks");
        ck(std::chrono::steady_clock::now()-start>=o.limit&&!timed.epoch()&&!timed.stop(),"timer did not fire early");
        auto body=read(logs(d).at(0));ck(contains(body,"callbacks=0")&&contains(body,"END reason=one_hour")&&contains(body,"worker_on=1 mix_on=0 keep_mic_on=1 force_send_on=1 configured_gain_pct=80"),"idle heartbeat/state/timeout footer");
        ck(timed.start(d,"screen","test")==Start::Ok,"restart after expiry");timed.stop();}
    {auto o=opts();o.bytes=640;Recorder sized(o);sized.enable();auto d=root/"size";
        ck(sized.start(d,"audio","test")==Start::Ok,"size begin");sized.publish(frame(sized));
        await([&]{return sized.lastEnd()==End::Size;},"size cap");
        auto p=logs(d).at(0);ck(fs::file_size(p)<=o.bytes&&contains(read(p),"END reason=size_limit"),"bounded on disk");}
    {Recorder bad(opts());bad.enable();auto p=root/"not-a-folder";std::ofstream(p)<<"existing";
        ck(bad.start(p,"audio","test")==Start::Error&&!bad.epoch()&&read(p)=="existing","refuse invalid folder / never overwrite");
        auto d=root/"full";fs::create_directory(d);auto p2=d/"LocalAudio-test.log";std::ofstream(p2)<<"old";
        fs::resize_file(p2,64ull*1024*1024);
        ck(bad.start(d,"audio","test")==Start::StorageFull&&!bad.epoch()&&fs::exists(p2),"storage limit preserves old file");}
    {Recorder concurrent(opts());concurrent.enable();auto d=root/"races";std::atomic<bool> keep{true};
        std::thread audio([&]{while(keep){if(concurrent.epoch())concurrent.publish(frame(concurrent));else std::this_thread::yield();}});
        for(int i=0;i<12;++i){ck(concurrent.start(d,"audio","test")==Start::Ok,"race start");std::this_thread::sleep_for(3ms);
            concurrent.stop();}keep=false;audio.join();
        auto files=logs(d);ck(files.size()==12,"no overwritten sessions on restart");
        for(auto& p:files)ck(contains(read(p),"END reason=manual"),"race footer");}
    {PluginRecorder host;auto d=root/"host";
        ck(!host.forAudio()&&host.start(d,"audio","test")==Start::Unavailable,"no recorder at DLL load");
        host.enable(nullptr);ck(host.start(d,"audio","test")==Start::Ok,"host begin");
        host.shutdown();ck(host.lastEnd()==End::Shutdown,"host normal end");
        host.detachAfterAudioDrain();ck(!host.forAudio(),"host removed after callback drain");
        host.enable(nullptr);ck(!host.forAudio()->epoch(),"re-enable starts off");
        host.shutdown();host.detachAfterAudioDrain();}
    std::puts("PASS default-off, unique start, repeat, meters, manual stop, forced deadline without callbacks, "
              "new sessions, stale callback rejection, graceful shutdown, storage errors and producer/stop race");
}
