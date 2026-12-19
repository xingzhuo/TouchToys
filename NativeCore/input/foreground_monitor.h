#pragma once
#include "app_identity.h"
#include <mutex>
#include <memory>
#include <utility>
namespace touchtoys::input {
struct ForegroundSnapshot {
    HWND window{};DWORD pid{};
    std::vector<std::wstring> identities;
    bool External()const noexcept{return window&&pid&&pid!=GetCurrentProcessId();}
};
inline ForegroundSnapshot ReadForegroundSnapshot(){
    ForegroundSnapshot s;s.window=GetForegroundWindow();
    if(!s.window||!GetWindowThreadProcessId(s.window,&s.pid))return {};
    if(s.External())s.identities=WindowIdentities(s.window);
    DWORD pid{};
    if(GetForegroundWindow()!=s.window||!GetWindowThreadProcessId(s.window,&pid)||pid!=s.pid)return {};
    return s;
}
inline bool SameForeground(HWND a,DWORD ap,HWND b,DWORD bp)noexcept{return a==b&&ap==bp;}
inline bool ForegroundMatches(const ForegroundSnapshot& s)noexcept{
    auto h=GetForegroundWindow();DWORD pid{};
    if(h)GetWindowThreadProcessId(h,&pid);
    return SameForeground(h,pid,s.window,s.pid);
}
// Latest-only immutable handoff: no growing queue during rapid app switching.
class ForegroundMailbox {
    std::mutex mutex_;
    std::shared_ptr<const ForegroundSnapshot> latest_;
public:
    void Publish(std::shared_ptr<const ForegroundSnapshot> snapshot){
        std::lock_guard guard(mutex_);latest_=std::move(snapshot);
    }
    std::shared_ptr<const ForegroundSnapshot> Take(){
        std::lock_guard guard(mutex_);return std::exchange(latest_,{});
    }
};
class ForegroundMonitor {
    HWND owner_{};HWINEVENTHOOK hook_{};bool queued_{},stopFault_{};
    inline static ForegroundMonitor* active_{};
    static void CALLBACK Event(HWINEVENTHOOK hook,DWORD,HWND,LONG,LONG,DWORD,DWORD){
        auto self=active_;if(!self||self->hook_!=hook||self->queued_)return;
        self->queued_=PostMessageW(self->owner_,Message,0,0)!=FALSE;
        if(!self->queued_)self->stopFault_=true;
    }
public:
    static constexpr UINT Message=WM_APP+82;
    ~ForegroundMonitor(){Stop();}
    ForegroundMonitor()=default;ForegroundMonitor(const ForegroundMonitor&)=delete;
    bool Start(HWND owner){
        if(hook_)return true;
        if(stopFault_||!owner||active_)return false;
        owner_=owner;active_=this;
        hook_=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,Event,0,0,WINEVENT_OUTOFCONTEXT);
        if(!hook_){active_=nullptr;owner_=nullptr;return false;}
        return true;
    }
    void Stop()noexcept{
        if(active_==this)active_=nullptr;
        if(hook_&&!UnhookWinEvent(hook_))stopFault_=true;
        hook_=nullptr;owner_=nullptr;queued_=false;
    }
    bool Active()const noexcept{return hook_!=nullptr;}
    bool StopConfirmed()const noexcept{return !stopFault_&&!hook_&&!owner_&&active_!=this;}
    ForegroundSnapshot Read(){queued_=false;return ReadForegroundSnapshot();}
};
}