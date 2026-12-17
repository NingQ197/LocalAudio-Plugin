// Cross-compile as a standalone x64 Windows executable. Only the current
// process and a local event are used, not TS or a sound device.
#include "../shared/capture_watch.h"
#include <cassert>
#include <cstdio>
#include <thread>
int main(){
    HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    assert(ready);
    std::atomic<bool> stop{false},retarget{false};
    la::CaptureWatch watch;
    assert(!watch.waitForSamples(ready));
    assert(watch.open(GetCurrentProcessId()));
    assert(watch.waitForActivation(ready,stop,nullptr,10)==WAIT_TIMEOUT);
    assert(watch.waitForSamples(ready));
    SetEvent(ready);
    assert(watch.waitForActivation(ready,stop,nullptr)==WAIT_OBJECT_0);
    retarget=true;
    assert(watch.waitForActivation(ready,stop,&retarget)==WAIT_FAILED);
    ResetEvent(ready);
    retarget=false;
    const auto start=GetTickCount64();
    std::thread cancel([&]{Sleep(30);stop=true;});
    assert(watch.waitForActivation(ready,stop,&retarget)==WAIT_FAILED);
    cancel.join();
    const auto elapsed=GetTickCount64()-start;
    assert(elapsed<3000);
    watch.close();watch.close();
    assert(!watch.waitForSamples(ready));
    CloseHandle(ready);
    std::printf("PASS wait, timeout, retarget and stop; interrupted activation in %llu ms\n",elapsed);
}
