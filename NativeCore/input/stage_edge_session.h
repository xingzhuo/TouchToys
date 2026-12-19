#pragma once
#include "edge_window.h"
#include "edge_geometry.h"
#include "edge_route.h"
#include "indicator_bindings.h"
#include "indicator_visual.h"
#include "../app/relay_timer_set.h"
#include <shellscalingapi.h>
#include <wtsapi32.h>
namespace touchtoys::input {
// Explicit experimental native input modes. Other configured actions are not intercepted.
class StageEdgeSession {
    struct Bar { RECT screen,bounds,input; double scale; std::unique_ptr<IndicatorVisual> visual; };
    HWND host_{};
    app::WindowTimerSet<402,404,0x560000> timers_;
    bool stopping_{},stopFault_{},revoked_{};
    const bool externalSession_;
    HINSTANCE instance_{};
    bool registered_{}, suspended_{}, configured_{}, showIndicator_{}, visible_{}, mousePosted_{}, suppressed_{};
    const bool stageEnabled_, centerEnabled_, indicatorEnabled_, overviewEnabled_,topEnabled_,customEnabled_;
    TopEdgeConfig topEdges_{};
    EdgeBindings bindings_{};
    IndicatorBindings indicatorBindings_{};
    IndicatorTaps taps_;
    DesktopGate desktop_;
    HWINEVENTHOOK foregroundHook_{};
    inline static StageEdgeSession* foregroundOwner_{};
    std::uint64_t lastMouse_{};
    static void CALLBACK Foreground(HWINEVENTHOOK hook,DWORD,HWND hwnd,LONG,LONG,DWORD,DWORD) {
        if(!foregroundOwner_||foregroundOwner_->foregroundHook_!=hook||!hwnd)return;
        DWORD pid{}; GetWindowThreadProcessId(hwnd,&pid);
        if(pid && pid!=GetCurrentProcessId())
            if(!PostMessageW(foregroundOwner_->host_,ForegroundMessage,0,0))foregroundOwner_->stopFault_=true;
    }
    std::vector<Bar> bars_;
    EdgeRouter router_;
    std::function<bool(EdgeAction,GesturePacket)> dispatch_;
    std::function<void(IndicatorCommand,POINT)> indicatorDispatch_;
    std::function<bool()> recoverShell_,admission_;
    bool Admitted()const{return !admission_||admission_();}
    EdgeWindows windows_;
    bool Dispatch(EdgeAction action,GesturePacket packet) {
        if((stopping_||revoked_||stopFault_||!Admitted())&&packet.phase!=3)return false;
        if(action!=EdgeAction::Discrete) return dispatch_(action,packet);
        if(packet.edge<0 || packet.edge>=5 || !bindings_.custom[packet.edge].Valid()) return false;
        if(packet.phase==2 && DiscreteCommit(packet.edge,packet.distance) &&
            !suspended_ && windows_.OwnsInput() && desktop_.CanInteract())
            return ExecuteCustom(bindings_.custom[packet.edge]);
        return true;
    }
    void Emit(IndicatorAction action,POINT origin) {
        if(stopping_||revoked_||stopFault_||!Admitted()||suspended_ || !visible_ || !desktop_.CanInteract()) return;
        const auto command=indicatorBindings_.For(action);
        if(command==IndicatorCommand::Custom) {
            const int i=static_cast<int>(action)-1;
            if(customEnabled_ && windows_.OwnsInput() && i>=0 && i<6)
                ExecuteCustom(indicatorBindings_.custom[i]);
        } else if(command!=IndicatorCommand::None) indicatorDispatch_(command,origin);
    }
    void Hide() {
        timers_.Stop(HideTimer); timers_.Stop(TapTimer); timers_.Stop(RefreshTimer);
        taps_.Reset(); visible_=false;
        windows_.ShowIndicators(false);
        for(auto& bar:bars_) bar.visual->Hide();
    }
    bool Refresh() {
        if(windows_.Active()) return true;
        for(size_t i=0;i<bars_.size();++i) {
            auto& bar=bars_[i];
            const auto g=BuildEdgeGeometry(bar.screen,bar.scale,false,false,33,33,40,TaskbarAnchor(bar.screen));
            if(!EqualRect(&bar.input,&g.indicatorInput)) {
                if(!windows_.MoveIndicator(i,g.indicatorInput)) return false;
                bar.input=g.indicatorInput;
            }
            bar.bounds=g.indicator;
            if(!bar.visual->Show(instance_,bar.bounds)) return false;
        }
        return true;
    }
    void Show() {
        if(stopping_||revoked_||stopFault_||!Admitted()||suspended_ || suppressed_ || bars_.empty() || windows_.Active() || !desktop_.CanInteract()) return;
        if(!Refresh() || !timers_.Arm(host_,HideTimer,3000) ||
            !timers_.Arm(host_,RefreshTimer,250)) { Hide(); return; }
        visible_=true; windows_.ShowIndicators(true);
    }
    void Lifecycle(int phase,POINT,double travel) {
        if(phase==0) { taps_.Press(); timers_.Stop(TapTimer); timers_.Stop(HideTimer); }
        else if(phase==1) taps_.Motion(travel);
        else if(phase==2) {
            if(visible_ && !timers_.Arm(host_,HideTimer,3000)) Hide();
        } else { taps_.Reset(); timers_.Stop(TapTimer); Hide(); }
    }
    void Indicate(Indicator result,POINT origin) {
        UINT x=96,y=96;
        const auto m=MonitorFromPoint(origin,MONITOR_DEFAULTTONEAREST);
        if(FAILED(GetDpiForMonitor(m,MDT_EFFECTIVE_DPI,&x,&y))) { taps_.Reset(); return; }
        taps_.Release(result,origin,x/96.,GetTickCount64(),GetDoubleClickTime(),
            [this](auto a,auto p){Emit(a,p);});
        if(taps_.Pending() && !timers_.Arm(host_,TapTimer,GetDoubleClickTime())) taps_.Reset();
    }
    void StopForeground()noexcept{
        if(foregroundOwner_==this)foregroundOwner_=nullptr;
        if(foregroundHook_){if(!UnhookWinEvent(foregroundHook_))stopFault_=true;foregroundHook_=nullptr;}
    }
    void Clear() {
        Hide();
        // Cancel before releasing the lease; a close callback may try to show
        // the bar again, so hide once more after all windows have been destroyed.
        if(windows_.OwnsInput() && recoverShell_ && !recoverShell_())stopFault_=true;
        windows_.Clear();
        router_.Cancel([this](auto a,auto p){return Dispatch(a,p);});
        Hide();
        for(auto& bar:bars_)if(!bar.visual->Close())stopFault_=true;
        bars_.clear();if(!windows_.StopConfirmed())stopFault_=true;
    }
    static BOOL CALLBACK Monitor(HMONITOR monitor,HDC,LPRECT rect,LPARAM context) {
        auto& self=*reinterpret_cast<StageEdgeSession*>(context);
        UINT x=96,y=96;
        if(FAILED(GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&x,&y))) return FALSE;
        const double scale=x/96.;
        const auto geometry=BuildEdgeGeometry(*rect,scale,false,false,33,33,40,TaskbarAnchor(*rect));
        for(int i:{0,3,2}) if(self.bindings_.For(i)!=EdgeAction::None &&
            !self.windows_.Add(self.instance_,geometry.edges[i],static_cast<Edge>(i),scale,self.externalSession_&&i!=2,
                self.externalSession_?self.topEdges_.Alpha(i):BYTE{1})) return FALSE;
        const auto top=BuildEdgeGeometry(*rect,scale,true,false,self.topEdges_.left,self.topEdges_.right,LONG(std::round(self.topEdges_.height*scale)),rect->bottom);
        for(int i:{1,4}) if(self.bindings_.For(i)!=EdgeAction::None &&
            !self.windows_.Add(self.instance_,top.edges[i],static_cast<Edge>(i),scale,true,self.topEdges_.Alpha(i))) return FALSE;
        if(self.showIndicator_) {
            if(!self.windows_.Add(self.instance_,geometry.indicatorInput,Edge::Bottom,scale,true,self.externalSession_?self.topEdges_.Alpha(2):BYTE{1},true)) return FALSE;
            self.bars_.push_back({*rect,geometry.indicator,geometry.indicatorInput,scale,std::make_unique<IndicatorVisual>()});
        }
        return TRUE;
    }
public:
    static constexpr UINT_PTR HideTimer=402,TapTimer=403,RefreshTimer=404;
    static constexpr UINT MouseActivityMessage=WM_APP+42,ForegroundMessage=WM_APP+43;
    StageEdgeSession(HWND host,HINSTANCE instance,bool stageEnabled,bool centerEnabled,bool indicatorEnabled,bool overviewEnabled,bool topEnabled,bool customEnabled,
        std::function<bool(EdgeAction,GesturePacket)> dispatch,
        std::function<void(IndicatorCommand,POINT)> indicatorDispatch,std::function<bool()> recoverShell,bool externalSession=false,std::function<bool()> admission={})
        :host_(host),externalSession_(externalSession),instance_(instance),stageEnabled_(stageEnabled),centerEnabled_(centerEnabled),
         indicatorEnabled_(indicatorEnabled),overviewEnabled_(overviewEnabled),topEnabled_(topEnabled),customEnabled_(customEnabled),
         dispatch_(std::move(dispatch)),indicatorDispatch_(std::move(indicatorDispatch)),
         recoverShell_(std::move(recoverShell)),admission_(std::move(admission)),
         windows_([this](GesturePacket p){router_.Route(p,[this](auto a,auto q){return Dispatch(a,q);});},
                  [this](auto a,auto p){Indicate(a,p);},
                  [this](auto phase,auto p,auto travel){Lifecycle(phase,p,travel);},
                  [this]{lastMouse_=GetTickCount64(); if(visible_ && !mousePosted_ && !windows_.Active())
                      {mousePosted_=PostMessageW(host_,MouseActivityMessage,0,0)!=FALSE;if(!mousePosted_)stopFault_=true;}},
                  [this]{return !stopping_&&!revoked_&&!stopFault_&&Admitted();}) {
        registered_=!externalSession_&&WTSRegisterSessionNotification(host_,NOTIFY_FOR_THIS_SESSION)!=FALSE;
        if(indicatorEnabled_ && !foregroundOwner_) {
            foregroundOwner_=this;
            foregroundHook_=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,
                Foreground,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
            if(!foregroundHook_){foregroundOwner_=nullptr;if(externalSession_)stopFault_=true;}
        }
    }
    ~StageEdgeSession(){Stop();}
    bool Stop()noexcept{
        if(!stopping_){
            stopping_=true;
            StopForeground();
            try{Clear();}catch(...){stopFault_=true;}
            if(registered_){if(!WTSUnRegisterSessionNotification(host_))stopFault_=true;registered_=false;}
            mousePosted_=false;
            dispatch_={};indicatorDispatch_={};recoverShell_={};admission_={};host_=nullptr;
        }
        return desktop_.ReleaseConfirmed()&&!stopFault_&&timers_.Confirmed()&&windows_.StopConfirmed()&&!foregroundHook_&&foregroundOwner_!=this&&!registered_&&!visible_&&!mousePosted_&&!taps_.Pending()&&!taps_.Pressed()&&router_.Idle()&&bars_.empty();
    }
    StageEdgeSession(const StageEdgeSession&)=delete;
    StageEdgeSession& operator=(const StageEdgeSession&)=delete;
    bool Rebuild() {
        if(stopping_||revoked_||!Admitted())return false;
        Clear();
        if(stopFault_||(!registered_&&!externalSession_)||suspended_||FindWindowW(L"TouchAssistant.Edge",nullptr))return false;
        if(std::all_of(bindings_.actions.begin(),bindings_.actions.end(),[](auto a){return a==EdgeAction::None;})&&!showIndicator_)return false;
        if(!windows_.AcquireInput())return false;
        if(recoverShell_&&!recoverShell_()){Clear();return false;}
        if(!EnumDisplayMonitors(nullptr,nullptr,Monitor,reinterpret_cast<LPARAM>(this))){Clear();return false;}
        Show();return !stopFault_&&windows_.OwnsInput()&&(!showIndicator_||suppressed_||visible_);
    }
    // Permanent revocation for the standalone path. Do not destroy target
    // windows while an owner callback may be on the stack; terminal Stop does it.
    void Revoke(){if(revoked_||stopping_)return;revoked_=true;suspended_=true;StopForeground();Hide();windows_.Suspend();if(windows_.OwnsInput()&&recoverShell_&&!recoverShell_())stopFault_=true;}
    bool Revoked()const noexcept{return revoked_;}
    bool Configure(EdgeBindings all,IndicatorBindings indicators,bool show,TopEdgeConfig top) {
        if(stopping_||revoked_)return false;
        EdgeBindings next{};
        if(stageEnabled_) for(int i:{0,3}) if(all.For(i)==EdgeAction::Stage) next.actions[i]=EdgeAction::Stage;
        if(centerEnabled_ && all.For(2)==EdgeAction::ControlCenter) next.actions[2]=EdgeAction::ControlCenter;
        if(overviewEnabled_ && all.For(2)==EdgeAction::Overview) next.actions[2]=EdgeAction::Overview;
        if(topEnabled_) for(int i:{1,4})
            if(all.For(i)==EdgeAction::Stage || all.For(i)==EdgeAction::ControlCenter) next.actions[i]=all.For(i);
        if(customEnabled_) for(int i=0;i<5;++i) if(all.For(i)==EdgeAction::Discrete && all.custom[i].Valid()) {
            next.actions[i]=EdgeAction::Discrete; next.custom[i]=all.custom[i];
        }
        if(!customEnabled_) for(size_t i=0;i<indicators.actions.size();++i)
            if(indicators.actions[i]==IndicatorCommand::Custom) {
                indicators.actions[i]=IndicatorCommand::None; indicators.custom[i]={};
            }
        const bool showNext=indicatorEnabled_ && show &&
            std::any_of(indicators.actions.begin(),indicators.actions.end(),[](auto a){return a!=IndicatorCommand::None;});
        if(configured_ && next==bindings_ && indicators==indicatorBindings_ && showNext==showIndicator_ && top==topEdges_) return windows_.OwnsInput();
        Clear(); bindings_=next; indicatorBindings_=indicators; showIndicator_=showNext; topEdges_=top; configured_=true;
        router_.Configure(next,[this](auto a,auto p){return Dispatch(a,p);});
        return Rebuild();
    }
    bool OwnsInput() const noexcept { return windows_.OwnsInput(); }
    void RevealIndicator() {
        if(!visible_ && windows_.Active()) {
            // Do not move a capture target mid-gesture; display current bar geometry only.
            if(stopping_||revoked_||stopFault_||!Admitted()||suspended_ || suppressed_ || bars_.empty() || !desktop_.CanInteract()) return;
            for(auto& bar:bars_) if(!bar.visual->Show(instance_,bar.bounds)) { Hide(); return; }
            visible_=true; windows_.ShowIndicators(true);
            if(!timers_.Arm(host_,HideTimer,3000) || !timers_.Arm(host_,RefreshTimer,250)) Hide();
        } else if(!windows_.Active()) Show();
    }
    void Suppress(bool value) {
        if(suppressed_==value) return;
        suppressed_=value;
        if(value) Hide();
        else if(!windows_.Active() && (!lastMouse_ || GetTickCount64()-lastMouse_>=500)) Show();
    }
    bool Timer(UINT_PTR id) {
        const auto logical=timers_.Resolve(host_,id);
        if(!logical)return timers_.WasOurId(id);
        if(stopping_||revoked_)return true;
        id=logical;
        if(id==RefreshTimer) { if(visible_ && (!desktop_.CanInteract() || !Refresh())) Hide(); return true; }
        if(id==HideTimer) { if(!windows_.Active()) Hide(); return true; }
        if(id==TapTimer) {
            if(!taps_.Pressed()) {
                taps_.Flush(GetTickCount64(),[this](auto a,auto p){Emit(a,p);});
                if(!taps_.Pending()) timers_.Stop(TapTimer);
            }
            return true;
        }
        return false;
    }
    void MouseActivity() { mousePosted_=false; if(!windows_.Active()) Hide(); }
    void ForegroundChanged() {
        if(!windows_.Active() && (!lastMouse_ || GetTickCount64()-lastMouse_>=500)) Show();
    }
    void Session(WPARAM event) {
        if(revoked_||stopping_)return;
        if(event==WTS_SESSION_LOCK || event==WTS_CONSOLE_DISCONNECT || event==WTS_REMOTE_DISCONNECT ||
            event==WTS_SESSION_LOGOFF) {
            if(externalSession_){Revoke();return;}
            suspended_=true; Hide(); windows_.Suspend();
        } else if(event==WTS_SESSION_UNLOCK || event==WTS_CONSOLE_CONNECT || event==WTS_REMOTE_CONNECT) {
            suspended_=false; Rebuild();
        }
    }
};
}
