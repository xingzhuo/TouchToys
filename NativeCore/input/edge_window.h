#pragma once
#include "pointer_edge.h"
#include "input_owner.h"
#include "desktop_gate.h"
#include <memory>
#include <functional>
#include <vector>
namespace touchtoys::input {
// Add acquires a process-lifetime input lease before creating any window.
class EdgeWindows {
    struct Target {
        EdgeWindows* parent;
        HWND window{};
        Edge edge;
        double scale;
        bool compat;
        bool mouseTransparent{};
        bool indicator{};
    };
    InputOwner owner_;
    DesktopGate desktop_;
    PointerEdge pointer_;
    std::vector<std::unique_ptr<Target>> targets_;
    std::function<void(GesturePacket)> emit_;
    std::function<void(Indicator,POINT)> indicate_;
    std::function<void(int,POINT,double)> lifecycle_;
    std::function<void()> mouseActivity_;
    std::function<bool()> admission_;
    static constexpr wchar_t ClassName[]=L"TouchToys.Native.EdgeTarget";
    HHOOK mouseHook_{};
    bool stopFault_{},clearing_{};
    inline static EdgeWindows* hookOwner_{};
    static bool Contains(RECT r,POINT p) noexcept {
        return p.x>=r.left && p.x<r.right && p.y>=r.top && p.y<r.bottom;
    }
    static bool Round(Target& target,LONG width,LONG height) noexcept {
        if(!target.compat || !target.window) return true;
        const int d=static_cast<int>(std::clamp(std::round(12*target.scale),1.,double((std::min)(width,height))));
        HRGN region=CreateRoundRectRgn(0,0,width+1,height+1,d,d);
        if(!region) return false;
        if(!SetWindowRgn(target.window,region,TRUE)) { DeleteObject(region); return false; }
        return true;
    }
    static void SetMouseTransparent(Target& target,bool value) noexcept {
        if(!target.window || target.mouseTransparent==value) return;
        const auto style=GetWindowLongPtrW(target.window,GWL_EXSTYLE);
        const auto next=value ? style|WS_EX_TRANSPARENT : style&~LONG_PTR(WS_EX_TRANSPARENT);
        SetLastError(ERROR_SUCCESS);
        if(SetWindowLongPtrW(target.window,GWL_EXSTYLE,next) || GetLastError()==ERROR_SUCCESS)
            target.mouseTransparent=value;
    }
    void OnMouse(const MSLLHOOKSTRUCT& sample) noexcept {
        // Only adjust our own target windows. Never swallow or synthesize input.
        const bool touch=(sample.dwExtraInfo&0xffffff00u)==0xff515700u;
        if(!touch && mouseActivity_) mouseActivity_();
        for(auto& target:targets_) {
            RECT r{};
            const bool pass=!touch && !pointer_.Active() && target->window &&
                IsWindowVisible(target->window) && GetWindowRect(target->window,&r) &&
                Contains(r,sample.pt);
            SetMouseTransparent(*target,pass);
        }
    }
    static LRESULT CALLBACK MouseProc(int code,WPARAM wp,LPARAM lp) {
        if(code==HC_ACTION && hookOwner_ && lp)
            hookOwner_->OnMouse(*reinterpret_cast<const MSLLHOOKSTRUCT*>(lp));
        return CallNextHookEx(nullptr,code,wp,lp);
    }
    bool InstallMouseHook(HINSTANCE instance) noexcept {
        if(mouseHook_) return true;
        if(hookOwner_) return false;
        hookOwner_=this;
        mouseHook_=SetWindowsHookExW(WH_MOUSE_LL,MouseProc,instance,0);
        if(!mouseHook_) hookOwner_=nullptr;
        return mouseHook_!=nullptr;
    }
    void RemoveMouseHook() noexcept {
        if(hookOwner_==this) hookOwner_=nullptr;
        if(mouseHook_) {if(!UnhookWindowsHookEx(mouseHook_))stopFault_=true; mouseHook_=nullptr;}
    }
    void DestroyTarget(Target& target)noexcept{
        if(target.window&&!DestroyWindow(target.window)){
            stopFault_=true;SetWindowLongPtrW(target.window,GWLP_USERDATA,0);target.window=nullptr;
        }
    }
    bool FailedAdd() noexcept {
        if(targets_.empty()) { RemoveMouseHook(); if(!stopFault_&&pointer_.ContactsReleased())owner_.Release();else stopFault_=true; }
        return false;
    }
    static LRESULT CALLBACK Proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
        auto* target=reinterpret_cast<Target*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(msg==WM_NCCREATE) {
            target=static_cast<Target*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(target));
            target->window=hwnd;
        }
        if(!target) return DefWindowProcW(hwnd,msg,wp,lp);
        auto& self=*target->parent;
        if(msg==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if(msg==WM_NCHITTEST) {
            // Pointer capture is implicit for touch. Ordinary mouse must pass through.
            INPUT_MESSAGE_SOURCE source{};
            if(self.pointer_.Owner()!=hwnd &&
               GetCurrentInputMessageSource(&source) && source.deviceType==IMDT_MOUSE)
                return HTTRANSPARENT;
            return HTCLIENT;
        }
        const bool pointerMessage=msg==WM_POINTERDOWN || msg==WM_POINTERUPDATE || msg==WM_POINTERUP;
        if(self.clearing_&&pointerMessage)return 0;
        const bool enabled=!pointerMessage || ((!self.admission_||self.admission_())&&self.desktop_.CanInteract());
        if(self.pointer_.Handle(hwnd,msg,wp,target->edge,target->scale,target->compat,
                enabled,self.emit_,
                [&](Indicator result,POINT origin){
                    if(target->indicator && self.indicate_) self.indicate_(result,origin);
                },[&](int phase,POINT origin,double travel){
                    /* Fixed compatibility hit area: no touch-down expansion. */
                    if(target->indicator && self.lifecycle_) self.lifecycle_(phase,origin,travel);
                })) return 0;
        if(pointerMessage && !enabled) return 0;
        if(msg==WM_NCDESTROY) {
            target->window=nullptr;
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
public:
    using Emit=std::function<void(GesturePacket)>;
    using Indicate=std::function<void(Indicator,POINT)>;
    EdgeWindows(Emit emit,Indicate indicate,
        std::function<void(int,POINT,double)> lifecycle={},std::function<void()> mouseActivity={},std::function<bool()> admission={})
        :emit_(std::move(emit)),indicate_(std::move(indicate)),lifecycle_(std::move(lifecycle)),
         mouseActivity_(std::move(mouseActivity)),admission_(std::move(admission)) {}
    EdgeWindows(const EdgeWindows&)=delete;
    EdgeWindows& operator=(const EdgeWindows&)=delete;
    ~EdgeWindows(){Clear();}
    bool Add(HINSTANCE instance,RECT bounds,Edge edge,double scale,bool compat,BYTE alpha=1,bool indicator=false) {
        if(stopFault_||clearing_||bounds.right<=bounds.left || bounds.bottom<=bounds.top || !std::isfinite(scale) || scale<=0) return false;
        if(!desktop_.CanInteract() || !owner_.Acquire()) return false;
        if(!InstallMouseHook(instance)) { owner_.Release(); return false; }
        WNDCLASSW wc{};
        wc.hInstance=instance; wc.lpfnWndProc=Proc; wc.lpszClassName=ClassName;
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW); wc.hbrBackground=GetSysColorBrush(COLOR_WINDOW);
        if(!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return FailedAdd();
        auto target=std::make_unique<Target>();
        target->parent=this; target->edge=edge; target->scale=scale; target->compat=compat; target->indicator=indicator;
        auto hwnd=CreateWindowExW(WS_EX_LAYERED|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TOPMOST,
            ClassName,L"TouchToys Native Edge",WS_POPUP,bounds.left,bounds.top,
            bounds.right-bounds.left,bounds.bottom-bounds.top,nullptr,nullptr,instance,target.get());
        if(!hwnd) return FailedAdd();
        if(!SetLayeredWindowAttributes(hwnd,0,(std::max)(BYTE{1},alpha),LWA_ALPHA)) {
            DestroyTarget(*target); return FailedAdd();
        }
        if(!Round(*target,bounds.right-bounds.left,bounds.bottom-bounds.top)) {
            DestroyTarget(*target); return FailedAdd();
        }
        targets_.push_back(std::move(target));
        if(!indicator) ShowWindow(hwnd,SW_SHOWNOACTIVATE);
        return true;
    }
    bool Active() const noexcept { return pointer_.Active(); }
    bool OwnsInput() const noexcept { return owner_.Held(); }
    bool AcquireInput() noexcept { return !stopFault_&&!clearing_&&desktop_.CanInteract() && owner_.Acquire(); }
    bool MoveIndicator(size_t index,RECT bounds) {
        if(pointer_.Active() || bounds.right<=bounds.left || bounds.bottom<=bounds.top) return false;
        for(auto& target:targets_) {
            if(!target->indicator) continue;
            if(index--!=0) continue;
            return target->window && SetWindowPos(target->window,nullptr,bounds.left,bounds.top,
                bounds.right-bounds.left,bounds.bottom-bounds.top,SWP_NOACTIVATE|SWP_NOZORDER)!=FALSE;
        }
        return false;
    }
    void ShowIndicators(bool visible) {
        for(auto& target:targets_) if(target->indicator && target->window)
            ShowWindow(target->window,visible?SW_SHOWNOACTIVATE:SW_HIDE);
    }
    // The host calls Suspend for session lock/disconnect and Resume on unlock.
    void Suspend() {
        RemoveMouseHook();
        pointer_.Cancel(emit_);
        for(auto& target:targets_) {
            SetMouseTransparent(*target,false);
            if(target->window) ShowWindow(target->window,SW_HIDE);
        }
    }
    bool Resume(HINSTANCE instance) {
        if(targets_.empty() || !desktop_.CanInteract() || !InstallMouseHook(instance)) return false;
        for(auto& target:targets_) if(target->window) ShowWindow(target->window,SW_SHOWNOACTIVATE);
        return true;
    }
    void Clear() {
        if(clearing_)return;
        clearing_=true;
        Suspend();
        for(auto& target:targets_)DestroyTarget(*target);
        targets_.clear();
        // Never hand off a live or unknown cancelled touch as a clean stop.
        if(!pointer_.ContactsReleased())stopFault_=true;
        if(!stopFault_)owner_.Release();
        clearing_=false;
    }
    bool StopConfirmed()const noexcept{return desktop_.ReleaseConfirmed()&&!stopFault_&&!clearing_&&!mouseHook_&&hookOwner_!=this&&targets_.empty()&&!pointer_.Active()&&!pointer_.Owner()&&owner_.Released();}
};
}
