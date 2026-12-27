#pragma once
#include "diagnostic_log.h"
#include "common.h"
#include "denoise_engine.h"
#include "process_loopback.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace la::diag {
inline int gainPct(float gain) noexcept {
    return std::isfinite(gain)?static_cast<int>(std::lround(std::clamp(gain,0.f,2.f)*100)):100;
}
// CaptureController::Get is initialized by plugin init before recording is enabled.
// Only atomic state, never target name, executable, channel or server info.
inline Runtime runtimeState() noexcept {
    auto& s=State();const auto cfg=GetDenoiseConfig();
    return {CaptureController::Get().Running(),s.mixing.load(std::memory_order_relaxed),
            s.keepMicActive.load(std::memory_order_relaxed),s.forceSend.load(std::memory_order_relaxed),
            gainPct(s.gain.load(std::memory_order_relaxed)),cfg.model,cfg.strength};
}
// Scoped after the TS callback guard. It observes the original samples, never
// edits them. Early returns (including idle/no ring data) still have an OUT meter.
class CaptureMeter {
public:
    CaptureMeter(PluginRecorder& owner,uint64_t handler,const short* samples,int frames,int channels,
                 const int* editFlags,bool mixing) noexcept:
        log_(owner.forAudio()),handler_(handler),samples_(samples),flags_(editFlags),
        count_(static_cast<size_t>(frames)*channels) {
        const auto generation=log_?log_->epoch():0;
        if(!generation)return; // no allocation, clock, meter scans or file IO when off
        auto& f=frame_.emplace();
        f.epoch=generation;f.channels=channels;f.mixing=mixing;
        f.capture=CaptureController::Get().Running();
        const float gain=State().gain.load(std::memory_order_relaxed);
        f.gainPercent=gainPct(gain);
        f.level[MicIn].add(samples_,count_);
    }
    ~CaptureMeter(){
        if(!frame_)return;
        frame_->level[Out].add(samples_,count_);
        frame_->forceRequested=(*flags_&2)!=0;
        log_->publish(*frame_);
    }
    void afterDenoise(bool edited) noexcept {
        if(!frame_)return;
        auto& f=*frame_;f.denoiseEdited=edited;
        f.level[MicPost].add(samples_,count_);
        const auto cfg=GetDenoiseConfig();f.model=cfg.model;f.strength=cfg.strength;
        const auto effective=DenoiseMeterSnapshot(handler_,f.channels);
        f.loaded=effective.loaded;f.wetPercent=effective.wetPercent;
    }
    void application(const short* samples,size_t n) noexcept {if(frame_)frame_->level[AppIn].add(samples,n);}
    void clip() noexcept {if(frame_)++frame_->clipped;}
private:
    Recorder* log_;uint64_t handler_;const short* samples_;const int* flags_;size_t count_;
    std::optional<Frame> frame_;
};
}
