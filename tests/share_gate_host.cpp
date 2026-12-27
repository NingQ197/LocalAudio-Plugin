// Host-side fixture for the actual selected edition's TS edit/hold functions.
// Can also link the Windows objects directly, independent of the extraction harness.
#include "common.h"
#include "ts3_bridge.h"
#include "teamspeak/public_definitions.h"
#include "teamspeak/public_errors.h"
#include "teamlog/logtypes.h"
#include "ts3_functions.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
extern "C" void ts3plugin_setFunctionPointers(TS3Functions);
extern "C" void ts3plugin_onEditCapturedVoiceDataEvent(uint64,short*,int,int,int*);

namespace {
uint64 current=7;
int gate=INPUT_DEACTIVATED,muted=0;
bool failMute=false;
std::string vad="true";
void pauseMs(unsigned x) {
#ifdef _WIN32
    Sleep(x);
#else
    extern void advanceClock(unsigned);advanceClock(x);
#endif
}
#ifndef _WIN32
void advanceClock(unsigned ms){testClock+=ms;}
#endif
void observe(const int16_t* app,size_t count) {
#if !defined(OLD_PLUGIN)
    auto& s=la::State();s.programActivity.observe(app,count,s.gain.load(),GetTickCount64());
#endif
}
int edit(std::array<int16_t,480>& app,std::array<short,480>& mic,int hostFlags=0){
    auto& s=la::State();assert(s.ring.write(app.data(),app.size())==app.size());
    int f=hostFlags;ts3plugin_onEditCapturedVoiceDataEvent(current,mic.data(),480,1,&f);
    return f;
}
}
int main() {
    TS3Functions api{};
    api.getCurrentServerConnectionHandlerID=[]()->uint64{return current;};
    api.getConnectionStatus=[](uint64,int *v)->unsigned{*v=STATUS_CONNECTION_ESTABLISHED;return ERROR_ok;};
    api.getClientSelfVariableAsInt=[](uint64,size_t flag,int *v)->unsigned{ if(flag==CLIENT_INPUT_MUTED){if(failMute)return ERROR_not_connected; *v=muted;}else if(flag==CLIENT_INPUT_DEACTIVATED)*v=gate;else return ERROR_parameter_invalid;return ERROR_ok;};
    api.setClientSelfVariableAsInt=[](uint64,size_t f,int v)->unsigned{assert(f==CLIENT_INPUT_DEACTIVATED);gate=v;return ERROR_ok;};
    api.flushClientSelfUpdates=[](uint64,const char*)->unsigned{return ERROR_ok;};
    api.getPreProcessorConfigValue=[](uint64,const char* k,char** v)->unsigned{assert(std::string(k)=="vad");*v=(char*)std::malloc(vad.size()+1);std::strcpy(*v,vad.c_str());return ERROR_ok;};
    api.setPreProcessorConfigValue=[](uint64,const char* k,const char* v)->unsigned{assert(std::string(k)=="vad");vad=v;return ERROR_ok;};
    api.freeMemory=[](void* p)->unsigned{std::free(p);return ERROR_ok;};
    ts3plugin_setFunctionPointers(api);
    auto& s=la::State();s.mixing=true;s.keepMicActive=true;s.forceSend=true;s.gain=1;
    la::Ts3TransmitHoldBegin();
    std::array<int16_t,480> app{};std::array<short,480> mic{};
    unsigned forced=0,changed=0;mic.fill(25); // nonzero microphone room tone, no app audio
    for(int n=0;n<1000;++n){
        pauseMs(10);observe(app.data(),app.size());la::Ts3TransmitHoldTick();
        auto before=mic;int f=edit(app,mic,4);forced+=(f&2)!=0;changed+=(f&1)!=0;
        assert((f&4)&&before==mic);
    }
    std::printf("silent app 10s / 1000 frames: force=%u changed=%u vad=%s input=%s\n",forced,changed,vad.c_str(),gate==INPUT_ACTIVE?"open":"original");
#ifdef OLD_PLUGIN
    assert(forced==1000&&changed==1000&&vad=="false"&&gate==INPUT_ACTIVE);
#else
    assert(!forced&&!changed&&vad=="true"&&gate==INPUT_DEACTIVATED);
#endif
    int host=edit(app,mic,6);assert((host&6)==6); // Preserve TS/another plugin's own decision.
    app.fill(1); // The smallest non-silent PCM sample is never discarded.
    observe(app.data(),app.size());la::Ts3TransmitHoldTick();
    assert(vad=="false"&&gate==INPUT_ACTIVE);
    assert((edit(app,mic)&2)!=0);
    constexpr double pi=3.14159265358979323846;
    double quadr[3]{},count[3]{};
    for(int block=0; block<1800; ++block){
        int section=block/600;std::array<short,480> before;
        for(int i=0;i<480;++i){double t=(block*480+i)/48000.0;
            app[i]=static_cast<int16_t>(std::lround(400*std::sin(2*pi*1700*t)));
            const double syllable=std::pow(std::max(0.0,std::sin(2*pi*3.2*t)),.7);
            mic[i]=25+(section==1?static_cast<short>(std::lround(9000*syllable*(.7*std::sin(2*pi*160*t)+.3*std::sin(2*pi*480*t)))):0);
        }
        before=mic;observe(app.data(),app.size());la::Ts3TransmitHoldTick();assert((edit(app,mic)&2)!=0);
        for(int i=0;i<480;++i){int residual=mic[i]-before[i];assert(std::abs(residual-app[i])<=1);quadr[section]+=residual*residual;++count[section];}
    }
    std::printf("1700 Hz test signal with mic quiet / voiced / quiet (dBFS RMS):");
    for(int i=0;i<3;++i)std::printf(" %.3f",20*std::log10(std::sqrt(quadr[i]/count[i])/32768));std::puts("");
    s.gain=0;la::Ts3TransmitHoldTick();app.fill(2000);
    unsigned mutedForced=0;for(int i=0;i<100;++i){mic.fill(25);observe(app.data(),app.size());mutedForced+=(edit(app,mic)&2)!=0;}
    std::printf("app volume zero: force=%u/100\n",mutedForced);
#ifdef OLD_PLUGIN
    assert(mutedForced==100);
#else
    assert(mutedForced==0 && gate==INPUT_DEACTIVATED && vad=="true");
#endif
#ifndef OLD_PLUGIN
    pauseMs(250);s.gain=.5f;app.fill(1);observe(app.data(),app.size());la::Ts3TransmitHoldTick();assert(gate==INPUT_DEACTIVATED&&vad=="true");
    s.gain=1;app.fill(100);failMute=true;observe(app.data(),app.size());la::Ts3TransmitHoldTick();assert(gate==INPUT_DEACTIVATED&&vad=="true");failMute=false;
#endif
    s.gain=1;observe(app.data(),app.size());la::Ts3TransmitHoldTick();assert(gate==INPUT_ACTIVE&&vad=="false");
    pauseMs(250);app.fill(0);observe(app.data(),app.size());la::Ts3TransmitHoldTick();
#ifndef OLD_PLUGIN
    assert(gate==INPUT_DEACTIVATED&&vad=="true"); // also expires if WASAPI produces no more frames
    muted=1;app.fill(3);observe(app.data(),app.size());la::Ts3TransmitHoldTick();assert(gate==INPUT_DEACTIVATED&&vad=="true");muted=0;
    app.fill(300);observe(app.data(),app.size());la::Ts3TransmitHoldTick();assert(gate==INPUT_ACTIVE);
    s.keepMicActive=false;la::Ts3TransmitHoldTick();assert(gate==INPUT_DEACTIVATED&&vad=="true");
    s.forceSend=false;mic.fill(0);assert((edit(app,mic)&2)==0);
#endif
    la::Ts3TransmitHoldEnd();assert(gate==INPUT_DEACTIVATED&&vad=="true");
    std::puts("PASS gate ownership, per-frame flags, mic preservation, quiet material and mixed levels");
}
