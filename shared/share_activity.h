#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cmath>

namespace la {
// No microphone threshold or noise gate. Only decide whether *the app* needs TS
// to open its voice gate. Even -90 dB material is kept if it survives PCM16.
class SharedMusicActivity {
public:
    static constexpr uint64_t tailMs = 240;
    void clear() noexcept { until_.store(0, std::memory_order_relaxed); }
    void observe(const int16_t* pcm, size_t n, float gain, uint64_t now) noexcept {
        if (!std::isfinite(gain)) gain=1.0f;
        if (gain<=0 || !pcm) return;
        for (size_t i=0;i<n;++i) {
            if (std::fabs(static_cast<float>(pcm[i])*gain)>0.5f) {
                until_.store(now+tailMs,std::memory_order_relaxed);
                return;
            }
        }
    }
    bool active(uint64_t now) const noexcept { return now<until_.load(std::memory_order_relaxed); }
private:
    std::atomic<uint64_t> until_{0};
};
}
