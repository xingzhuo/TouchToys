#pragma once
#include <windows.h>
#include <atomic>
namespace touchtoys::app {
// A modal loop may dispatch window messages but not RenderLoop's wait handles.
// The system thread pool only posts a wake; all shutdown work remains on the UI thread.
class ModalLifecycleWake {
    std::atomic<HWND> target_{};
    std::atomic_bool postFault_{};
    PTP_WAIT ownerWait_{},stopWait_{};
    HANDLE owner_{},stop_{};
    static void CALLBACK Notify(PTP_CALLBACK_INSTANCE,void* raw,PTP_WAIT,TP_WAIT_RESULT result) noexcept {
        auto& self=*static_cast<ModalLifecycleWake*>(raw);
        if(result==WAIT_OBJECT_0)if(auto hwnd=self.target_.load(std::memory_order_acquire))
            if(!PostMessageW(hwnd,Message,0,0))self.postFault_=true;
    }
    static void CloseWait(PTP_WAIT& wait) noexcept {
        if(!wait)return;
        SetThreadpoolWait(wait,nullptr,nullptr);
        WaitForThreadpoolWaitCallbacks(wait,TRUE);
        CloseThreadpoolWait(wait);wait=nullptr;
    }
public:
    static constexpr UINT Message=WM_APP+199;
    ModalLifecycleWake()=default;
    ModalLifecycleWake(const ModalLifecycleWake&)=delete;
    ModalLifecycleWake& operator=(const ModalLifecycleWake&)=delete;
    ~ModalLifecycleWake(){Stop();}
    bool Start(HWND target,HANDLE owner,HANDLE stop) noexcept {
        if(postFault_||!target||!owner||!stop||owner==stop||ownerWait_||stopWait_)return false;
        ownerWait_=CreateThreadpoolWait(Notify,this,nullptr);
        stopWait_=CreateThreadpoolWait(Notify,this,nullptr);
        if(!ownerWait_||!stopWait_){Stop();return false;}
        owner_=owner;stop_=stop;target_.store(target,std::memory_order_release);
        SetThreadpoolWait(ownerWait_,owner_,nullptr);
        SetThreadpoolWait(stopWait_,stop_,nullptr);
        return true;
    }
    // A posted window message is not authority: recheck the real handles.
    bool Signaled() const noexcept {
        return owner_&&stop_&&(WaitForSingleObject(owner_,0)!=WAIT_TIMEOUT||
                              WaitForSingleObject(stop_,0)!=WAIT_TIMEOUT);
    }
    bool Confirmed()const noexcept{return !postFault_&&!target_.load()&&!ownerWait_&&!stopWait_&&!owner_&&!stop_;}
    void Stop() noexcept {
        target_.store(nullptr,std::memory_order_release);
        CloseWait(ownerWait_);CloseWait(stopWait_);
        owner_=stop_=nullptr;
    }
};
// Ask only the innermost enabled same-thread standard dialog owned by
// this panel to close. Do not destroy a dialog, send an approval, or touch
// another process. Modal APIs which ignore WM_CLOSE need their own cancellation.
inline void RequestOwnedModalClose(HWND panel) noexcept {
    EndMenu();
    EnumThreadWindows(GetCurrentThreadId(),[](HWND dialog,LPARAM arg)->BOOL{
        const auto root=reinterpret_cast<HWND>(arg);
        wchar_t cls[16]{};
        if(dialog!=root&&IsWindowEnabled(dialog)&&IsWindowVisible(dialog)&&
           GetAncestor(dialog,GA_ROOTOWNER)==root&&GetWindow(dialog,GW_OWNER)&&
           GetClassNameW(dialog,cls,16)&&lstrcmpW(cls,L"#32770")==0)
            PostMessageW(dialog,WM_CLOSE,0,0);
        return TRUE;
    },reinterpret_cast<LPARAM>(panel));
}
}
