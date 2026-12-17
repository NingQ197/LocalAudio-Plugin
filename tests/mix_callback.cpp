// Link the selected edition's actual CMake object files with this synthetic
// host instead of a Windows audio device. No TeamSpeak connection is made.
#include "common.h"
#include "teamspeak/public_definitions.h"
#include "teamlog/logtypes.h"
#include "ts3_functions.h"
#include "ts3_bridge.h"
#include "denoise_engine.h"
#include "../shared/capture_pcm.h"
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>

extern "C" void ts3plugin_setFunctionPointers(TS3Functions);
extern "C" void ts3plugin_onEditCapturedVoiceDataEvent(uint64,short*,int,int,int*);

int main(){
    TS3Functions api{};
    api.getCurrentServerConnectionHandlerID=[]()->uint64{return 42;};
    api.getConnectionStatus=[](uint64,int* status)->unsigned int{*status=STATUS_CONNECTION_ESTABLISHED;return 0;};
    ts3plugin_setFunctionPointers(api);
    auto& state=la::State();
    state.keepMicActive=false;
    state.mixing=true;
    state.gain=1;
    la::Ts3TransmitHoldBegin();
    la::CapturePcm converter;
    assert(converter.configure(48000,16));
    std::array<int16_t,960> src;
    src.fill(12000);
    const auto feed=[&]{
        converter.feed(reinterpret_cast<const uint8_t*>(src.data()),480,[&](auto p,size_t n){
            assert(state.ring.write(p,n)==480);
        });
    };
    feed();
    int edited=4;
    std::array<short,960> mic{};
    ts3plugin_onEditCapturedVoiceDataEvent(7,mic.data(),480,2,&edited);
    assert(edited==4&&state.ring.available()==480&&mic.back()==0);
    ts3plugin_onEditCapturedVoiceDataEvent(42,mic.data(),480,2,&edited);
    assert(edited==7&&state.ring.available()==0&&mic.back()>7000);
    for(size_t i=0;i<mic.size();i+=2)assert(mic[i]==mic[i+1]);
    state.forceSend=false;
    for(int sign:{-1,1}){
        src.fill(static_cast<short>(sign*20000));
        feed();
        mic.fill(static_cast<short>(sign*30000));
        edited=0;
        ts3plugin_onEditCapturedVoiceDataEvent(42,mic.data(),480,2,&edited);
        assert(edited==1);
        for(auto x:mic)assert(x==(sign<0?-32768:32767));
    }
    auto before=mic;edited=0;
    ts3plugin_onEditCapturedVoiceDataEvent(42,mic.data(),480,2,&edited);
    assert(edited==0&&mic==before);
    la::Ts3TransmitHoldEnd();
    assert(!la::Ts3ShouldMixOnHandler(42));
    state.mixing=false;
    std::puts("PASS real TS edit callback: handler, stereo, gain ramp, clipping, send flags and empty queue");
    la::DenoiseStream rn(L".",2,1);
    std::array<float,480> in{},out{};
    for(size_t i=0;i<in.size();++i)in[i]=0.25f*std::sin(float(i)*0.1f);
    for(int j=0;j<5;++j){
        rn.Feed(in.data(),480,0.6f);
        assert(rn.Read(out.data(),480)==480);
        for(float x:out)assert(std::isfinite(x)&&std::abs(x)<=1.0f);
    }
    rn.Reset();
    assert(rn.Read(out.data(),480)==0);
    std::puts("PASS real RNNoise 5 x 10 ms synthetic frames and reset");
}
