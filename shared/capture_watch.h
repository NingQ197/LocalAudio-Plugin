#pragma once
#include <windows.h>
#include <atomic>

namespace la {

// Retain one SYNCHRONIZE-only handle per session, not a fresh handle for
// every packet. Tracking the process object also avoids following a reused PID.
class CaptureWatch {
public:
    CaptureWatch()=default;
    CaptureWatch(const CaptureWatch&)=delete;
    CaptureWatch& operator=(const CaptureWatch&)=delete;
    ~CaptureWatch(){close();}

    bool open(DWORD pid) {
        close();
        process_=OpenProcess(SYNCHRONIZE,FALSE,pid);
        return process_!=nullptr;
    }
    void close() {
        if(process_) CloseHandle(process_);
        process_=nullptr;
    }

    // Activation is asynchronous. Bound the UI thread's stop/join delay
    // while waiting; COM still owns its completion handler on early return.
    DWORD waitForActivation(HANDLE ready,const std::atomic<bool>& stop,
                            const std::atomic<bool>* retarget,DWORD timeout=5000) const {
        const ULONGLONG start=GetTickCount64();
        for (;;) {
            if(stop.load()||(retarget&&retarget->load())) return WAIT_FAILED;
            const auto elapsed=GetTickCount64()-start;
            if(elapsed>=timeout) return WAIT_TIMEOUT;
            const DWORD remaining=timeout-static_cast<DWORD>(elapsed);
            const DWORD result=wait(ready,remaining<20 ? remaining : 20);
            if(result!=WAIT_TIMEOUT) return result;
        }
    }

    bool waitForSamples(HANDLE ready) const {
        const DWORD result=wait(ready,20);
        return result==WAIT_OBJECT_0||result==WAIT_TIMEOUT;
    }

private:
    DWORD wait(HANDLE ready,DWORD timeout) const {
        if(!process_||!ready) return WAIT_FAILED;
        const HANDLE handles[]={process_,ready};
        const DWORD result=WaitForMultipleObjects(2,handles,FALSE,timeout);
        if(result==WAIT_OBJECT_0+1) return WAIT_OBJECT_0;
        if(result==WAIT_TIMEOUT) return WAIT_TIMEOUT;
        return WAIT_FAILED; // exited process, abandoned wait or invalid handle
    }
    HANDLE process_=nullptr;
};

} // namespace la
