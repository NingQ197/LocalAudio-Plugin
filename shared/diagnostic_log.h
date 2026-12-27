#pragma once
// Local, opt-in aggregate telemetry. The TS capture callback is the single
// producer (plugin.cpp's existing callback guard); the writer is the only consumer.
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

namespace la::diag {
struct Level {
    uint64_t n=0, squares=0;
    unsigned peak=0;
    void add(const short* s, size_t count) noexcept;
    void merge(const Level& rhs) noexcept;
};
enum Stage { MicIn, MicPost, AppIn, Out, StageCount };
struct Frame {
    uint64_t epoch=0;
    std::array<Level,StageCount> level{};
    uint64_t clipped=0;
    int channels=0, gainPercent=0, model=0, strength=0, wetPercent=0, loaded=0;
    bool mixing=false, capture=false, denoiseEdited=false, forceRequested=false;
};
struct Options {
    std::chrono::milliseconds limit=std::chrono::hours(1), interval=std::chrono::seconds(1);
    uint64_t bytes=4ull*1024*1024;
};
enum class Start { Ok, Already, StorageFull, Error, Unavailable };
enum class End { None, User, Timeout, Shutdown, Size, WriteError };
struct Runtime {
    bool worker=false, mixing=false, keepMic=false, forceSend=false;
    int gainPct=0, model=0, strength=0;
};
using ReadRuntime=Runtime(*)() noexcept; // allowlisted, no user strings or identity
class Recorder {
public:
    explicit Recorder(Options opt={}):opt_(opt){}
    Recorder(const Recorder&)=delete;
    Recorder& operator=(const Recorder&)=delete;
    ~Recorder(){shutdown();}
    // No directory lookup, file, thread or timers until Start is explicitly invoked.
    void enable(ReadRuntime read=nullptr); // plugin initialization, not persistent recording
    Start start(const std::filesystem::path& dir,const char* edition,const char* build) noexcept;
    bool stop() noexcept;
    void shutdown() noexcept; // also serializes/rejects late menu starts
    uint64_t epoch() const noexcept {return active_.load(std::memory_order_acquire);}
    End lastEnd() const noexcept {return last_.load(std::memory_order_acquire);}
    void publish(const Frame& value) noexcept; // producer: no waits/IO/allocation
private:
    static constexpr unsigned N=256; // samples only; drops are counted if the writer falls behind
    static_assert(std::atomic<unsigned>::is_always_lock_free && std::atomic<uint64_t>::is_always_lock_free,
                  "Telemetry must be lock-free on the TS3 audio thread");
    void finishLocked(End reason) noexcept;
    void writeLoop(uint64_t,std::FILE*,uint64_t,uint64_t,uint64_t,std::chrono::steady_clock::time_point) noexcept;
    bool pop(Frame& out) noexcept;
    Options opt_;
    std::array<Frame,N> q_{};
    alignas(64) std::atomic<unsigned> head_{0}, tail_{0};
    std::atomic<uint64_t> active_{0}, dropped_{0};
    uint64_t serial_=0;
    std::atomic<End> last_{End::None};
    std::mutex controls_,signal_;
    std::condition_variable cv_;
    std::thread worker_;
    End stopRequest_=End::None; // protected by signal_
    ReadRuntime read_=nullptr;
    bool enabled_=false; // protected by controls_
};
// TS owns the clean unload sequence. Do not put a joinable C++ thread in a
// DLL global destructor: Windows may already have terminated other threads
// by DLL_PROCESS_DETACH. On normal shutdown detachAfterAudioDrain frees it;
// on abrupt process exit the OS closes its file and reclaims the allocation.
class PluginRecorder {
public:
    void enable(ReadRuntime read) noexcept;
    Start start(const std::filesystem::path& dir,const char* edition,const char* build) noexcept;
    bool stop() noexcept;
    End lastEnd() noexcept;
    void shutdown() noexcept;
    // Caller holds the plugin's capture callback guard. No readers can be
    // executing or enter until it completes (stop flag is already set).
    void detachAfterAudioDrain() noexcept;
    Recorder* forAudio() const noexcept {return recorder_.load(std::memory_order_acquire);}
private:
    static_assert(std::atomic<Recorder*>::is_always_lock_free);
    std::mutex menu_;
    std::atomic<Recorder*> recorder_{nullptr}; // non-owning during process teardown
};
} // namespace la::diag
