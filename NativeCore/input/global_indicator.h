#pragma once
#include "indicator_visual.h"
#include "indicator_bindings.h"
#include <shellscalingapi.h>
#include <memory>
#include <span>
#include <optional>
namespace touchtoys::input {
inline bool RealMouseActivity(ULONG_PTR extra,DWORD flags) noexcept {
    return (extra&0xffffff00u)!=0xff515700u && !(flags&LLMHF_INJECTED);
}
inline bool IndicatorMayShow(uint64_t now,uint64_t lastMouse,bool physicalActive) noexcept {
    return !physicalActive && (!lastMouse || (now>=lastMouse && now-lastMouse>=500));
}
class GlobalIndicatorSequence {
    EdgeTracker tracker_;
    IndicatorTaps taps_;
    std::optional<UINT32> id_;
    POINT origin_{};
    double scale_=1;
    int token_=1;
public:
    bool Active() const noexcept {return id_.has_value();}
    void Reset() {tracker_.Cancel([](auto){});id_.reset();taps_.Reset();}
    bool Begin(UINT32 id,POINT origin,double scale,uint64_t now) {
        if(id_ || !tracker_.Begin(token_,Edge::Bottom,origin,scale,now,true)) return false;
        id_=id;origin_=origin;scale_=scale;taps_.Press();return true;
    }
    template<class Emit> void Frame(std::span<const POINTER_TOUCH_INFO> frame,uint64_t now,Emit emit) {
        if(!id_) return;
        for(const auto& t:frame) {
            const auto& p=t.pointerInfo;
            if((p.pointerId!=*id_ && (p.pointerFlags&POINTER_FLAG_DOWN)) ||
                (p.pointerId==*id_ && (p.pointerFlags&POINTER_FLAG_CANCELED))) {Reset();return;}
        }
        for(const auto& t:frame) if(t.pointerInfo.pointerId==*id_) {
            const auto& p=t.pointerInfo;
            const bool up=(p.pointerFlags&POINTER_FLAG_UP)!=0;
            taps_.Motion(std::hypot(double(p.ptPixelLocation.x)-origin_.x,double(p.ptPixelLocation.y)-origin_.y)/scale_);
            const auto result=tracker_.Sample(p.ptPixelLocation,now,up,[](auto){});
            if(up) {id_.reset();taps_.Release(result,origin_,scale_,now,GetDoubleClickTime(),emit);}
            break;
        }
    }
    template<class Emit> void Tick(uint64_t now,Emit emit) {taps_.Flush(now,emit);}
};
class GlobalIndicator {
    struct Bar {RECT screen{},hit{};double scale=1;std::unique_ptr<IndicatorVisual> visual;};
    std::vector<Bar> bars_;
    GlobalIndicatorSequence sequence_;
    IndicatorBindings bindings_{};
    HINSTANCE instance_{};
    HWND foreground_{};
    uint64_t hideAt_{},refreshAt_{},lastMouse_{};
    bool enabled_{},visible_{},suppressed_{},mouseHidePending_{},releaseFault_{};
    void ClearBars()noexcept{for(auto& bar:bars_)if(!bar.visual->Close())releaseFault_=true;bars_.clear();}
    static BOOL CALLBACK Monitor(HMONITOR m,HDC,LPRECT,LPARAM data) {
        auto& self=*reinterpret_cast<GlobalIndicator*>(data);
        MONITORINFO mi{sizeof(mi)};UINT x=96,y=96;
        if(GetMonitorInfoW(m,&mi)&&SUCCEEDED(GetDpiForMonitor(m,MDT_EFFECTIVE_DPI,&x,&y))) {
            try {self.bars_.push_back({mi.rcMonitor,{},x/96.,std::make_unique<IndicatorVisual>()});}
            catch(...) {return FALSE;}
        }
        return TRUE;
    }
    bool Refresh() {
        for(auto& bar:bars_) {
            auto g=BuildEdgeGeometry(bar.screen,bar.scale,false,false,33,33,40,TaskbarAnchor(bar.screen));
            bar.hit=g.indicatorInput;
            if(!bar.visual->Show(instance_,g.indicator)) return false;
        }
        return !bars_.empty();
    }
public:
    void Hide() {
        sequence_.Reset();visible_=false;mouseHidePending_=false;
        for(auto& bar:bars_) bar.visual->Hide();
    }
    void Configure(HINSTANCE instance,IndicatorBindings bindings,bool enabled) {
        Hide();ClearBars();instance_=instance;bindings_=std::move(bindings);
        enabled_=enabled && std::any_of(bindings_.actions.begin(),bindings_.actions.end(),[](auto a){return a!=IndicatorCommand::None;});
        foreground_=nullptr;
    }
    void MouseActivity(uint64_t now,bool physicalActive) {
        lastMouse_=now;
        if(!physicalActive && !sequence_.Active()) Hide();else mouseHidePending_=true;
    }
    void DisplayChanged() {Hide();ClearBars();foreground_=nullptr;}
    bool Stop()noexcept{Hide();ClearBars();enabled_=false;foreground_=nullptr;return !releaseFault_&&!visible_&&!sequence_.Active()&&bars_.empty();}
    void Show(uint64_t now) {
        if(!enabled_ || suppressed_ || sequence_.Active()) return;
        if(!visible_) {
            ClearBars();
            if(releaseFault_)return;
            if(!EnumDisplayMonitors(nullptr,nullptr,Monitor,reinterpret_cast<LPARAM>(this))) {Hide();return;}
        }
        if(!Refresh()) {Hide();return;}
        visible_=true;hideAt_=now+3000;refreshAt_=now+250;
    }
    void Suppress(bool value) {if(value!=suppressed_) {suppressed_=value;if(value) Hide();else foreground_=nullptr;}}
    bool Enabled() const noexcept {return enabled_;}
    bool NeedsTick()const noexcept{return enabled_&&!suppressed_&&(visible_||sequence_.Active()||mouseHidePending_);}
    bool Reserve(std::span<const POINTER_TOUCH_INFO> frame,size_t active,uint64_t now) {
        if(!visible_ || active || sequence_.Active()) return false;
        const POINTER_INFO* first=nullptr;
        for(const auto& t:frame) if(t.pointerInfo.pointerFlags&POINTER_FLAG_DOWN) {
            if(first) return false;
            first=&t.pointerInfo;
        }
        if(!first || first->pointerFlags&(POINTER_FLAG_UP|POINTER_FLAG_CANCELED)) return false;
        for(auto& bar:bars_) if(PtInRect(&bar.hit,first->ptPixelLocation))
            return sequence_.Begin(first->pointerId,first->ptPixelLocation,bar.scale,now);
        return false;
    }
    template<class Emit> void Frame(std::span<const POINTER_TOUCH_INFO> frame,uint64_t now,Emit emit) {
        if(!sequence_.Active()) return;
        sequence_.Frame(frame,now,[&](auto a,auto p){emit(bindings_,a,p);});
        if(!sequence_.Active()) hideAt_=now+3000;
    }
    template<class Emit> void Tick(uint64_t now,bool physicalActive,Emit emit) {
        if(!enabled_ || suppressed_) return;
        if(!physicalActive && mouseHidePending_) Hide();
        if(!physicalActive) {
            const auto hwnd=GetForegroundWindow();DWORD pid{};
            if(hwnd && GetWindowThreadProcessId(hwnd,&pid) && pid!=GetCurrentProcessId() && hwnd!=foreground_) {
                foreground_=hwnd;
                if(IndicatorMayShow(now,lastMouse_,physicalActive)) Show(now);
            }
        }
        if(!visible_) return;
        sequence_.Tick(now,[&](auto a,auto p){emit(bindings_,a,p);});
        if(!physicalActive && !sequence_.Active()) {
            if(now>=hideAt_) Hide();
            else if(now>=refreshAt_) {refreshAt_=now+250;if(!Refresh()) Hide();}
        }
    }
};
}
