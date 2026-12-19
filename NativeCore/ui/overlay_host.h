#pragma once
#include <windows.h>
#include <functional>
#include <optional>
#include <array>
#include <algorithm>
#include "../input/desktop_gate.h"
#include "overlay_tick_registry.h"
#include "overlay_wake.h"
#include "../input/two_contact_drag.h"
namespace touchtoys::ui {
// UI-thread-only popup host. Never activates the foreground app or injects input.
class OverlayHost {
    HWND hwnd_{};
    std::optional<UINT32> pointer_;
    input::TwoContactDrag two_;
    bool mousePressed_{},mouseEnabled_=true,mouseTransparent_{};
    bool mouseRegistered_{},closing_{};
    uint64_t restoreMouseAt_{},tickDue_{};
    inline static HHOOK mouseHook_{};
    inline static std::array<OverlayHost*,128> mouseOwners_{};
    void MouseTransparent(bool value) noexcept {
        if(!hwnd_ || mouseTransparent_==value) return;
        const auto old=GetWindowLongPtrW(hwnd_,GWL_EXSTYLE);
        SetLastError(ERROR_SUCCESS);
        if(SetWindowLongPtrW(hwnd_,GWL_EXSTYLE,value?old|WS_EX_TRANSPARENT:old&~LONG_PTR(WS_EX_TRANSPARENT)) || GetLastError()==ERROR_SUCCESS) mouseTransparent_=value;
    }
    static LRESULT CALLBACK MouseHook(int code,WPARAM wp,LPARAM lp) noexcept {
        if(code==HC_ACTION && lp) {
            bool changed=false;
            const auto& sample=*reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
            const bool touch=(sample.dwExtraInfo&0xffffff00u)==0xff515700u;
            for(auto* owner:mouseOwners_) if(owner) {
                auto& self=*owner;RECT r{};
                const bool pass=!touch && IsWindowVisible(self.hwnd_) && GetWindowRect(self.hwnd_,&r) && PtInRect(&r,sample.pt) &&
                    (self.MousePass?self.MousePass(sample.pt,sample.flags):!self.pointer_ && !self.two_.Consumed());
                const bool was=self.mouseTransparent_;
                self.MouseTransparent(pass);
                if(pass&&self.mouseTransparent_)self.restoreMouseAt_=GetTickCount64()+30;
                changed|=was!=self.mouseTransparent_;
            }
            if(changed)ScheduleOrHide();
        }
        return CallNextHookEx(nullptr,code,wp,lp);
    }
    void RemoveMouseHook() noexcept {
        if(mouseRegistered_) {
            for(auto& owner:mouseOwners_) if(owner==this) owner=nullptr;
            mouseRegistered_=false;
            if(mouseHook_ && std::none_of(mouseOwners_.begin(),mouseOwners_.end(),[](auto* p){return p!=nullptr;})) {
                if(!UnhookWindowsHookEx(mouseHook_))releaseFault_=true;
                mouseHook_=nullptr;
            }
        }
        MouseTransparent(false);
    }
    input::DesktopGate desktop_;
    static constexpr wchar_t ClassName[]=L"TouchToys.Native.Overlay";
    // All shown OverlayHosts on this UI thread share one safety/animation clock.
    // Pointer and action paths still perform their own fresh desktop checks.
    inline static thread_local OverlayTickRegistry<OverlayHost> tickRegistry_;
    inline static thread_local UINT_PTR sharedTimer_{};
    inline static thread_local input::DesktopGate sharedDesktop_;
    inline static thread_local bool dispatching_{},schedulerFailed_{},releaseFault_{};
    inline static thread_local size_t liveWindows_{};
    inline static thread_local uint64_t sharedDue_{};
    bool WantsTick()const noexcept{
        if(!Tick)return false;
        if(!TickNeeded)return true;
        try{return TickNeeded();}catch(...){return true;}
    }
    static bool StopClock()noexcept{
        if(sharedTimer_&&!KillTimer(nullptr,sharedTimer_)){releaseFault_=true;return false;}
        sharedTimer_=0;sharedDue_=0;return true;
    }
    static bool Schedule()noexcept{
        if(schedulerFailed_||releaseFault_)return false;
        if(dispatching_)return true;
        if(!tickRegistry_.Count())return StopClock();
        const auto now=GetTickCount64();
        auto due=now+OverlaySafetyMs;
        const auto snapshot=tickRegistry_.Read();
        for(size_t i=0;i<snapshot.size();++i){
            const auto e=snapshot[i];if(!tickRegistry_.Current(i,e))continue;
            auto& h=*e.host;
            if(h.Tick&&h.TickDeadline){
                try{h.tickDue_=OverlayExactTickDue(h.tickDue_,h.TickDeadline(now));}
                catch(...){h.tickDue_=OverlayTickDue(now,h.tickDue_,true);}
            }else h.tickDue_=OverlayTickDue(now,h.tickDue_,h.WantsTick());
            due=OverlayWakeDue(due,h.tickDue_,h.mouseTransparent_?h.restoreMouseAt_:0);
        }
        // Never postpone an already armed wake; repeated pointer/mouse input
        // must not indefinitely defer the security watchdog or animation.
        if(sharedTimer_&&sharedDue_<=due)return true;
        const UINT delay=UINT(std::clamp<uint64_t>(due>now?due-now:1,1,OverlaySafetyMs));
        if(!StopClock())return false;
        auto timer=SetTimer(nullptr,0,delay,SharedTick);
        if(!timer)return false;
        sharedTimer_=timer;sharedDue_=due;return true;
    }
    static void ScheduleOrHide()noexcept{
        if(Schedule())return;
        // Do not leave an unscheduled visible input surface after failure.
        schedulerFailed_=true;StopClock();
        const auto snapshot=tickRegistry_.Read();
        for(size_t i=0;i<snapshot.size();++i)if(tickRegistry_.Current(i,snapshot[i]))
            try{snapshot[i].host->Hide();}catch(...){}
    }
    static void CALLBACK SharedTick(HWND,UINT,UINT_PTR id,DWORD)noexcept{
        if(!id||id!=sharedTimer_||dispatching_)return;
        if(GetTickCount64()<sharedDue_)return;
        if(!StopClock()){ScheduleOrHide();return;}
        dispatching_=true;
        struct Reset{~Reset(){dispatching_=false;ScheduleOrHide();}} reset;
        const bool safe=sharedDesktop_.CanInteract();
        const auto now=GetTickCount64();
        const auto snapshot=tickRegistry_.Read();
        for(size_t i=0;i<snapshot.size();++i){
            const auto entry=snapshot[i];
            if(!tickRegistry_.Current(i,entry))continue;
            auto* host=entry.host;
            try{
                if(!safe){host->Hide();continue;}
                if(!host->hwnd_||!IsWindowVisible(host->hwnd_)){host->Hide();continue;}
                if(host->mouseTransparent_&&now>=host->restoreMouseAt_){
                    host->MouseTransparent(false);
                    if(host->mouseTransparent_)host->restoreMouseAt_=now+OverlayAnimationMs;
                }
                if(!host->TickDeadline&&!host->WantsTick()){host->tickDue_=0;continue;}
                if(!host->tickDue_||now<host->tickDue_)continue;
                host->tickDue_=host->TickDeadline?0:now+OverlayAnimationMs;
                // Copy before invoking: Ark refresh or another callback can replace hosts.
                auto tick=host->Tick;
                if(tick)tick(now);
            }catch(...){
                if(tickRegistry_.Current(i,entry))try{host->Hide();}catch(...){}
            }
        }
    }
    bool RegisterTick()noexcept{
        if(schedulerFailed_||releaseFault_||closing_||!tickRegistry_.Add(this))return false;
        if(Schedule())return true;
        tickRegistry_.Remove(this);ScheduleOrHide();return false;
    }
    void UnregisterTick()noexcept{
        tickRegistry_.Remove(this);
        tickDue_=0;if(!tickRegistry_.Count())StopClock();
    }
    static LRESULT CALLBACK Proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
        auto* self=reinterpret_cast<OverlayHost*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(msg==WM_NCCREATE) {
            self=static_cast<OverlayHost*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            self->hwnd_=hwnd;++liveWindows_;SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(!self) return DefWindowProcW(hwnd,msg,wp,lp);
        if(msg==WM_NCDESTROY) {
            self->UnregisterTick();self->RemoveMouseHook();
            if(self->pointer_||self->mousePressed_||self->two_.Consumed()||GetCapture()==hwnd)releaseFault_=true;
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);self->hwnd_=nullptr;
            if(liveWindows_)--liveWindows_;else releaseFault_=true;
            return DefWindowProcW(hwnd,msg,wp,lp);
        }
        if(self->closing_&&msg!=WM_PAINT)return DefWindowProcW(hwnd,msg,wp,lp);
        const bool wake=msg==WM_POINTERDOWN||msg==WM_POINTERUPDATE||msg==WM_POINTERUP||
            msg==WM_POINTERCAPTURECHANGED||msg==WM_LBUTTONDOWN||msg==WM_LBUTTONUP||
            msg==WM_MOUSEMOVE||msg==WM_CAPTURECHANGED||msg==WM_CANCELMODE||
            msg==WM_DISPLAYCHANGE||msg==WM_DPICHANGED;
        // No dereference after dispatch: an input callback may destroy this host.
        struct WakeOnExit{bool value;~WakeOnExit(){if(value)ScheduleOrHide();}} guard{wake};
        try {return self->Message(msg,wp,lp);} catch(...) {
            if(GetWindowLongPtrW(hwnd,GWLP_USERDATA)==reinterpret_cast<LONG_PTR>(self))self->Hide();return 0;
        }
    }
    LRESULT Message(UINT msg,WPARAM wp,LPARAM lp) {
        switch(msg) {
        case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
        case WM_NCHITTEST: {
            INPUT_MESSAGE_SOURCE source{};
            if(!mouseEnabled_ && GetCurrentInputMessageSource(&source) && source.deviceType==IMDT_MOUSE) {
                POINT p{static_cast<short>(LOWORD(lp)),static_cast<short>(HIWORD(lp))};
                if(!MousePass || MousePass(p,0)) return HTTRANSPARENT;
            }
            return HTCLIENT;
        }
        case WM_ERASEBKGND:return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};HDC dc=BeginPaint(hwnd_,&ps);
            RECT r{};GetClientRect(hwnd_,&r);
            if(Paint) Paint(dc,r);
            EndPaint(hwnd_,&ps);return 0;
        }

        case WM_POINTERDOWN:case WM_POINTERUPDATE:case WM_POINTERUP: {
            const auto id=GET_POINTERID_WPARAM(wp);POINTER_INFO p{};
            if(!GetPointerInfo(id,&p) || (p.pointerType!=PT_TOUCH && !(RawPointer && p.pointerType==PT_PEN))) break;
            if(!desktop_.CanInteract()) {Hide();return 0;}
            MouseTransparent(false);
            if(p.pointerFlags&POINTER_FLAG_CANCELED) {Cancel();return 0;}
            if(RawPointer) {RawPointer(msg,id,p.ptPixelLocation,GetTickCount64());return 0;}
            if(TwoMove && !mousePressed_ && two_.Feed(id,p.ptPixelLocation,msg==WM_POINTERDOWN,msg==WM_POINTERUP,
                [this]{pointer_.reset();if(TwoBegin) TwoBegin();},
                [this](LONG x,LONG y){TwoMove(x,y);},
                [this]{if(TwoEnd) TwoEnd();})) return 0;
            if(msg==WM_POINTERDOWN) {
                if(pointer_ || mousePressed_) {Cancel();return 0;}
                if(Down && Down(p.ptPixelLocation,GetTickCount64())) pointer_=id;
            } else if(pointer_ && *pointer_==id) {
                if(msg==WM_POINTERUP) {pointer_.reset();if(Up) Up(p.ptPixelLocation,GetTickCount64());}
                else if(Move) Move(p.ptPixelLocation);
            }
            return 0;
        }
        case WM_LBUTTONDOWN:case WM_MOUSEMOVE:case WM_LBUTTONUP: {
            if((!mouseEnabled_ && !MousePass) || pointer_ || (GetMessageExtraInfo()&0xffffff00u)==0xff515700u) return 0;
            if(!desktop_.CanInteract()) {Hide();return 0;}
            POINT p{static_cast<short>(LOWORD(lp)),static_cast<short>(HIWORD(lp))};ClientToScreen(hwnd_,&p);
            if(msg==WM_LBUTTONDOWN && !mousePressed_) {
                if(!mouseEnabled_ && MousePass && MousePass(p,0)) return 0;
                if(Down && Down(p,GetTickCount64())) {mousePressed_=true;SetCapture(hwnd_);}
            } else if(mousePressed_) {
                if(msg==WM_LBUTTONUP) {mousePressed_=false;if(GetCapture()==hwnd_&&(!ReleaseCapture()||GetCapture()==hwnd_))releaseFault_=true;if(Up) Up(p,GetTickCount64());}
                else if(Move) Move(p);
            }
            return 0;
        }
        case WM_POINTERCAPTURECHANGED: if((RawPointer && RawActive && RawActive(GET_POINTERID_WPARAM(wp))) || two_.Consumed() || (pointer_ && *pointer_==GET_POINTERID_WPARAM(wp))) Cancel();return 0;
        case WM_CAPTURECHANGED:if(mousePressed_) Cancel();return 0;
        case WM_CANCELMODE:Cancel();return 0;
        case WM_DISPLAYCHANGE:case WM_DPICHANGED:Cancel();if(DisplayChanged) DisplayChanged();return 0;
        case WM_CLOSE:Hide();return 0;
        }
        return DefWindowProcW(hwnd_,msg,wp,lp);
    }
public:
    std::function<void(UINT,UINT32,POINT,uint64_t)> RawPointer;
    std::function<bool(UINT32)> RawActive;
    std::function<bool(POINT,DWORD)> MousePass;
    std::function<bool(POINT,uint64_t)> Down;
    std::function<void(POINT)> Move;
    std::function<void(POINT,uint64_t)> Up;
    std::function<void()> Cancelled,DisplayChanged,TwoBegin,TwoEnd;
    std::function<void(LONG,LONG)> TwoMove;
    std::function<void(uint64_t)> Tick;
    // Optional side-effect-free predicate; absent means preserve legacy 25ms ticks.
    std::function<bool()> TickNeeded;
    // Exact absolute monotonic deadline; nullopt means no module work.
    std::function<std::optional<uint64_t>(uint64_t)> TickDeadline;
    void WakeTick()noexcept{ScheduleOrHide();}
    std::function<void(HDC,RECT)> Paint;
    OverlayHost()=default;OverlayHost(const OverlayHost&)=delete;
    ~OverlayHost(){Close();}
    HWND Window() const noexcept {return hwnd_;}
    bool Create(HINSTANCE instance,bool mouse) {
        if(hwnd_||closing_||releaseFault_) return false;
        mouseEnabled_=mouse;
        WNDCLASSW wc{};wc.hInstance=instance;wc.lpszClassName=ClassName;wc.lpfnWndProc=Proc;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        if(!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
        return CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_TOPMOST,ClassName,L"TouchToys overlay",WS_POPUP,
            0,0,1,1,nullptr,nullptr,instance,this)!=nullptr;
    }
    void Cancel() {
        pointer_.reset();two_.Reset();mousePressed_=false;
        if(hwnd_&&GetCapture()==hwnd_&&(!ReleaseCapture()||GetCapture()==hwnd_))releaseFault_=true;
        if(Cancelled) Cancelled();
    }
    void Hide() {
        if(!hwnd_) return;
        UnregisterTick();RemoveMouseHook();ShowWindow(hwnd_,SW_HIDE);Cancel();
    }
    bool Show() {
        if(!hwnd_||closing_||releaseFault_||!desktop_.CanInteract()||!RegisterTick()) return false;
        if(!mouseEnabled_ && !mouseRegistered_) {
            auto slot=std::find(mouseOwners_.begin(),mouseOwners_.end(),nullptr);
            if(slot==mouseOwners_.end()) {UnregisterTick();return false;}
            if(!mouseHook_) mouseHook_=SetWindowsHookExW(WH_MOUSE_LL,MouseHook,GetModuleHandleW(nullptr),0);
            if(!mouseHook_) {UnregisterTick();return false;}
            *slot=this;mouseRegistered_=true;
        }
        ShowWindow(hwnd_,SW_SHOWNOACTIVATE);return true;
    }
    void Close() noexcept {
        if(closing_)return;
        closing_=true;
        if(!hwnd_){UnregisterTick();RemoveMouseHook();return;}
        try{Hide();}catch(...){releaseFault_=true;}
        if(hwnd_&&!DestroyWindow(hwnd_)){
            releaseFault_=true;
            // Disconnect the C++ owner even when OS destruction failed.
            SetWindowLongPtrW(hwnd_,GWLP_USERDATA,0);
            hwnd_=nullptr;
        }
    }
    bool HiddenConfirmed()const noexcept{
        if(!hwnd_||IsWindowVisible(hwnd_)||pointer_||two_.Consumed()||mousePressed_||mouseRegistered_||
            GetCapture()==hwnd_||releaseFault_||schedulerFailed_)return false;
        const auto snapshot=tickRegistry_.Read();
        return std::none_of(snapshot.begin(),snapshot.end(),[this](const auto& e){return e.host==this;});
    }
    static bool AllStopped()noexcept{
        return !releaseFault_&&!schedulerFailed_&&!liveWindows_&&!sharedTimer_&&!sharedDue_&&!dispatching_&&
            !tickRegistry_.Count()&&!mouseHook_&&std::none_of(mouseOwners_.begin(),mouseOwners_.end(),[](auto* p){return p!=nullptr;});
    }
};
}
