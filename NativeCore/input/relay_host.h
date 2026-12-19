#pragma once
#include "foreground_monitor.h"
#include "relay_heartbeat_clock.h"
#include "relay_session.h"
#include "global_edge.h"
#include "global_indicator.h"
#include "outside_watch.h"
#include "contact_release.h"
#include "taskbar_reveal.h"
#include "desktop_gate.h"
#include "input_owner.h"
#include "relay_admission.h"
#include <shellscalingapi.h>
#include <atomic>
#include <functional>
#include <memory>
#include <thread>
#include <wtsapi32.h>
#include <dbt.h>
namespace touchtoys::input {
inline bool RelayStartAllowed(bool requested,bool access,bool desktop,bool released,bool owner) noexcept {
    return requested && access && desktop && released && owner;
}
inline bool HasRelayAccess() noexcept {
    HANDLE token{};
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token)) return false;
    DWORD access{},size{};
    const bool result=GetTokenInformation(token,TokenUIAccess,&access,sizeof(access),&size)!=FALSE && access!=0;
    CloseHandle(token);return result;
}
// All window, registration, session and injection operations run on the owner thread.
// A waitable timer shares the relay owner message loop; heartbeat messages remain coalesced.
class RelayHost {
    static constexpr wchar_t ClassName[]=L"TouchToys.Native.TouchRelay";
    static constexpr UINT TickMessage=WM_APP+71;
    HWND window_{};
    DWORD thread_{};
    RelayHeartbeatClock heartbeat_;
    bool tickQueued_{};
    bool registered_{},stopping_{},sessionRegistered_{},emergencyRegistered_{},faulted_{},starting_{};
    RelayAdmission admission_;
    bool dispatching_{};
    bool StartingAllowed()const noexcept{return admission_.Open()&&!faulted_&&!stopping_;}
    static constexpr int EmergencyStopId=1;
    HWND sessionWindow_{};
    InputOwner owner_;
    DesktopGate desktop_;
    RelaySession session_;
    MultiOptions globalOptions_;
    std::vector<MultiProfile> profiles_;
    std::shared_ptr<const std::atomic_bool> profileAvailability_;
    int profileIndex_=-1;
    HWND profileWindow_{};
    DWORD profilePid_{};
    bool lastProfilesAvailable_{};
    bool foregroundEventDriven_{},foregroundDirty_=true;
    std::shared_ptr<const ForegroundSnapshot> foreground_;
    GlobalEdgeSequence edge_;
    GlobalIndicator indicator_;
    std::shared_ptr<OutsideWatch> outside_;
    HHOOK mouseHook_{};
    inline static RelayHost* mouseOwner_{};
    uint64_t lastMouseActivity_{};
    bool mousePending_{};
    static LRESULT CALLBACK MouseProc(int code,WPARAM wp,LPARAM lp) noexcept {
        if(code==HC_ACTION && mouseOwner_ && !mouseOwner_->faulted_ && mouseOwner_->admission_.Open() && lp) {
            const auto& sample=*reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
            if(RealMouseActivity(sample.dwExtraInfo,sample.flags)) {
                mouseOwner_->lastMouseActivity_=GetTickCount64();
                if(!mouseOwner_->mousePending_){
                    mouseOwner_->mousePending_=true;
                    if(mouseOwner_->indicator_.NeedsTick())mouseOwner_->QueueTick();
                }
                if(mouseOwner_->outside_ && (wp==WM_LBUTTONDOWN || wp==WM_RBUTTONDOWN || wp==WM_MBUTTONDOWN))
                    mouseOwner_->outside_->Mouse(sample.pt);
            }
        }
        return CallNextHookEx(nullptr,code,wp,lp);
    }
    bool InstallMouseHook(HINSTANCE instance) noexcept {
        if(!indicator_.Enabled() && !outside_) return true;
        if(mouseOwner_) return false;
        mouseOwner_=this;mouseHook_=SetWindowsHookExW(WH_MOUSE_LL,MouseProc,instance,0);
        if(!mouseHook_) mouseOwner_=nullptr;
        return mouseHook_!=nullptr;
    }
    void RemoveMouseHook() noexcept {
        if(mouseOwner_==this) mouseOwner_=nullptr;
        if(mouseHook_) {if(!UnhookWindowsHookEx(mouseHook_))faulted_=true;mouseHook_=nullptr;}
        mousePending_=false;
    }
    ContactRelease release_;
    std::optional<TaskbarReveal> taskbar_;
    uint64_t taskbarDeadline_{};
    std::optional<UINT32> lastFrame_;
    std::function<void(GesturePacket)> edgeDispatch_;
    std::array<POINTER_TOUCH_INFO,256> frame_{};
    std::function<void(const MultiAction&,MultiMatch)> dispatch_;
    ULONGLONG lastSend_{};
    DWORD error_{};
    bool OnThread() const noexcept {return !thread_ || GetCurrentThreadId()==thread_;}
    bool Send(std::span<const POINTER_TOUCH_INFO> touches) noexcept {
        if(touches.empty()) return true;
        if(!desktop_.CanInteract()) {error_=ERROR_ACCESS_DENIED;return false;}
        for(int i=0;i<4;++i) {
            if(!stopping_&&(faulted_||!admission_.Open())){error_=ERROR_OPERATION_ABORTED;return false;}
            if(InjectTouchInput(static_cast<UINT32>(touches.size()),touches.data())) {
                lastSend_=GetTickCount64();error_=0;return true;
            }
            error_=GetLastError();
            if(error_!=ERROR_NOT_READY || i==3) return false;
            Sleep(1);
        }
        return false;
    }
    DWORD HeartbeatCadence()const noexcept{
        return RelayHeartbeatInterval(session_.PhysicalCount(),session_.InjectedCount(),session_.NeedsTick(),
            indicator_.NeedsTick(),taskbarDeadline_!=0);
    }
    void UpdateHeartbeat()noexcept{
        if(registered_&&heartbeat_.Handle()&&!heartbeat_.SetInterval(HeartbeatCadence()))
            Fault(GetLastError());
    }
    void QueueTick()noexcept{
        if(window_&&!tickQueued_&&!faulted_){tickQueued_=PostMessageW(window_,TickMessage,0,0)!=FALSE;if(!tickQueued_)Fault(GetLastError());}
    }
    void StopHeartbeat() noexcept {heartbeat_.Stop();if(!heartbeat_.StopConfirmed())faulted_=true;tickQueued_=false;}
    bool StartHeartbeat()noexcept{
        if(heartbeat_.Start(HeartbeatCadence()))return true;
        error_=GetLastError();return false;
    }
    bool ProfilesAvailable() const noexcept {return profileAvailability_ && profileAvailability_->load();}
    void RefreshProfile(bool gestureBoundary=false) {
        const bool profilesAvailable=ProfilesAvailable();
        if(session_.PhysicalCount()) {
            if(profileIndex_>=0&&(!profilesAvailable||(foregroundEventDriven_&&foregroundDirty_&&foreground_&&
                !SameForeground(foreground_->window,foreground_->pid,profileWindow_,profilePid_))))
                session_.SuppressRecognition([this](const auto& a,auto m){Dispatch(a,m);});
            return;
        }
        if(profiles_.empty()) return;
        if(foregroundEventDriven_){
            // Heartbeat consumes only a pending snapshot, never queries foreground.
            // A pointer-down boundary can overtake the UI notification, so revalidate.
            if(gestureBoundary&&(!foreground_||!ForegroundMatches(*foreground_))){
                foreground_=std::make_shared<const ForegroundSnapshot>(ReadForegroundSnapshot());
                foregroundDirty_=true;
            }
            if(!foregroundDirty_&&profilesAvailable==lastProfilesAvailable_)return;
            foregroundDirty_=false;
            if(foreground_){
                profileWindow_=foreground_->window;profilePid_=foreground_->pid;
            }else{profileWindow_=nullptr;profilePid_=0;}
            lastProfilesAvailable_=profilesAvailable;
            const int next=profilesAvailable&&foreground_?SelectProfile(profiles_,foreground_->identities,true):-1;
            if(next!=profileIndex_){profileIndex_=next;session_.Configure(SelectedMulti(globalOptions_,profiles_,next));}
            return;
        }
        HWND hwnd=GetForegroundWindow();DWORD pid{};
        if(hwnd) GetWindowThreadProcessId(hwnd,&pid);
        if(hwnd==profileWindow_ && pid==profilePid_ && profilesAvailable==lastProfilesAvailable_) return;
        profileWindow_=hwnd;profilePid_=pid;lastProfilesAvailable_=profilesAvailable;
        const int next=profilesAvailable?SelectProfile(profiles_,WindowIdentities(hwnd),true):-1;
        if(next==profileIndex_) return;
        profileIndex_=next;
        session_.Configure(SelectedMulti(globalOptions_,profiles_,next));
    }
    void Dispatch(const MultiAction& action,MultiMatch match) {
        if(registered_ && admission_.Open() && !stopping_ && !faulted_ && owner_.Held() && desktop_.CanInteract() && dispatch_) {
            match.x*=session_.Scale();match.y*=session_.Scale();
            auto tagged=action;tagged.requiresProfileAccess=profileIndex_>=0;
            if(match.phase==3){dispatch_(tagged,match);return;}
            if(profileIndex_>=0){
                DWORD pid{};auto current=GetForegroundWindow();
                if(!current||!GetWindowThreadProcessId(current,&pid)||!SameForeground(current,pid,profileWindow_,profilePid_)){
                    if(match.phase>=0){match.phase=3;dispatch_(tagged,match);}
                    return;
                }
            }
            if(AllowedMultiAction(tagged,ProfilesAvailable())) dispatch_(tagged,match);
        }
    }
    void DispatchIndicator(const IndicatorBindings& bindings,IndicatorAction action,POINT origin) {
        if(!registered_ || !admission_.Open() || stopping_ || faulted_ || !owner_.Held() || !desktop_.CanInteract() || !dispatch_) return;
        MultiAction a{};a.builtin=bindings.For(action);
        if(a.builtin==IndicatorCommand::Custom) {
            const int index=int(action)-1;
            if(index<0 || index>=6) return;
            a.custom=bindings.custom[index];a.builtin=IndicatorCommand::None;
        }
        if(a.Valid()) dispatch_(a,MultiMatch{1,MultiGesture::Tap,double(origin.x),double(origin.y)});
    }
    void DispatchEdge(GesturePacket packet) {
        if(registered_ && admission_.Open() && !stopping_ && !faulted_ && owner_.Held() && desktop_.CanInteract() && edgeDispatch_)
            edgeDispatch_(packet);
    }
    void Fault(DWORD error) {
        if(stopping_) return;
        faulted_=true;
        const auto cause=error?error:ERROR_GEN_FAILURE;
        // Owner loop observes Registered()==false and tears down only after
        // the current callback/API stack has unwound. Never mutate session
        // or destroy windows from a reentrant fault notification.
        error_=cause;
        if(admission_.stop&&!SetEvent(admission_.stop))error_=GetLastError();
    }
    static LRESULT CALLBACK SessionProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
        auto* self=reinterpret_cast<RelayHost*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(msg==WM_NCCREATE) {
            self=static_cast<RelayHost*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(self && msg==WM_HOTKEY && wp==EmergencyStopId) {self->Fault(ERROR_OPERATION_ABORTED);return 0;}
        if(self && msg==WM_WTSSESSION_CHANGE &&
            (wp==WTS_SESSION_LOCK || wp==WTS_SESSION_LOGOFF || wp==WTS_CONSOLE_DISCONNECT || wp==WTS_REMOTE_DISCONNECT))
            {self->Fault(ERROR_ACCESS_DENIED);return 0;}
        if(self && (msg==WM_DISPLAYCHANGE || msg==WM_DPICHANGED)) {
            if(self->starting_||self->stopping_||self->dispatching_||self->faulted_){if(!self->stopping_)self->Fault(ERROR_OPERATION_ABORTED);return 0;}
            self->dispatching_=true;struct Scope{bool& active;~Scope(){active=false;}} scope{self->dispatching_};
            // Cancel only recognition; keep forwarding the physical sequence until release.
            try {
                self->indicator_.DisplayChanged();
                self->edge_.Cancel([self](auto packet){self->DispatchEdge(packet);});
                self->session_.GeometryChanged([self](const auto& a,auto m){self->Dispatch(a,m);});
                self->UpdateHeartbeat();
            } catch(...) {self->Fault(ERROR_UNHANDLED_EXCEPTION);}
            return 0;
        }
        if(self && msg==WM_POWERBROADCAST && wp==PBT_APMSUSPEND) {
            self->Fault(ERROR_OPERATION_ABORTED);return TRUE;
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
    bool StartSessionGuard(HINSTANCE instance) {
        WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=SessionProc;
        cls.lpszClassName=L"TouchToys.Native.RelaySessionGuard";
        if(!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
        // Hidden top-level window for broadcast power and WTS notifications.
        sessionWindow_=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,cls.lpszClassName,L"",
            WS_POPUP,0,0,0,0,nullptr,nullptr,instance,this);
        if(!sessionWindow_||!StartingAllowed()) return false;
        sessionRegistered_=WTSRegisterSessionNotification(sessionWindow_,NOTIFY_FOR_THIS_SESSION)!=FALSE;
        if(!sessionRegistered_||!StartingAllowed()) return false;
        emergencyRegistered_=RegisterHotKey(sessionWindow_,EmergencyStopId,MOD_CONTROL|MOD_ALT|MOD_NOREPEAT,VK_F10)!=FALSE;
        return emergencyRegistered_;
    }
    void StopSessionGuard() noexcept {
        if(emergencyRegistered_) {if(!UnregisterHotKey(sessionWindow_,EmergencyStopId))faulted_=true;emergencyRegistered_=false;}
        if(sessionRegistered_) {if(!WTSUnRegisterSessionNotification(sessionWindow_))faulted_=true;sessionRegistered_=false;}
        if(sessionWindow_) {SetWindowLongPtrW(sessionWindow_,GWLP_USERDATA,0);if(!DestroyWindow(sessionWindow_))faulted_=true;sessionWindow_=nullptr;}
    }
    LRESULT Message(UINT msg,WPARAM wp,LPARAM lp) {
        if(stopping_) return DefWindowProcW(window_,msg,wp,lp);
        if(starting_){
            if(msg==WM_POINTERDOWN||msg==WM_POINTERUPDATE||msg==WM_POINTERUP){faulted_=true;error_=ERROR_OPERATION_ABORTED;return 0;}
            return DefWindowProcW(window_,msg,wp,lp);
        }
        if(faulted_)return 0;
        if(registered_&&!admission_.Open()){Fault(ERROR_OPERATION_ABORTED);return 0;}
        if(dispatching_){if(msg==TickMessage||msg==WM_POINTERDOWN||msg==WM_POINTERUPDATE||msg==WM_POINTERUP)Fault(ERROR_OPERATION_ABORTED);return DefWindowProcW(window_,msg,wp,lp);}
        dispatching_=true;struct Scope{bool& active;~Scope(){active=false;}} scope{dispatching_};
        if(msg==TickMessage) {
            tickQueued_=false;
            if(!registered_) return 0;
            if(!desktop_.CanInteract()) {Fault(ERROR_ACCESS_DENIED);return 0;}
            const auto now=GetTickCount64();
            if(taskbarDeadline_ && now>=taskbarDeadline_ && taskbar_)
                taskbarDeadline_=taskbar_->Restore()?0:now+1000;
            if(mousePending_) {mousePending_=false;indicator_.MouseActivity(lastMouseActivity_,session_.PhysicalCount()!=0);}
            indicator_.Tick(now,session_.PhysicalCount()!=0,[this](const auto& b,auto a,auto p){DispatchIndicator(b,a,p);});
            RefreshProfile();
            session_.Tick(now,true,[this](const auto& a,auto m){Dispatch(a,m);});
            if(registered_ && session_.InjectedCount() && now-lastSend_>=30 &&
                !session_.Heartbeat(now,true,[this](auto p){return Send(p);})) Fault(error_);
            if(registered_)UpdateHeartbeat();
            return 0;
        }
        if(registered_ && (msg==WM_POINTERDOWN || msg==WM_POINTERUP || msg==WM_POINTERUPDATE)) {
            if(!desktop_.CanInteract()) {Fault(ERROR_ACCESS_DENIED);return 0;}
            const auto id=GET_POINTERID_WPARAM(wp);
            POINTER_INFO info{};
            if(!GetPointerInfo(id,&info)) {Fault(GetLastError());return 0;}
            if(info.pointerType!=PT_TOUCH || (lastFrame_ && *lastFrame_==info.frameId)) return 0;
            UINT32 count=static_cast<UINT32>(frame_.size());
            if(!GetPointerFrameTouchInfo(id,&count,frame_.data()) || !count || count>frame_.size()) {
                Fault(GetLastError());return 0;
            }
            UINT x=96,y=96;
            POINT origin=info.ptPixelLocation;
            for(UINT32 i=0;i<count;++i) if(frame_[i].pointerInfo.pointerFlags&POINTER_FLAG_DOWN) {
                origin=frame_[i].pointerInfo.ptPixelLocation;break;
            }
            const auto monitor=MonitorFromPoint(origin,MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{sizeof(mi)};
            const bool geometry=GetMonitorInfoW(monitor,&mi) && SUCCEEDED(GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&x,&y));
            const auto frame=std::span<const POINTER_TOUCH_INFO>(frame_.data(),count);
            const auto now=GetTickCount64();
            RefreshProfile(true);
            bool excluded=false;
            for(const auto& t:frame) if(t.pointerInfo.pointerFlags&POINTER_FLAG_DOWN)
                excluded |= GlobalOrigin(t.pointerInfo.ptPixelLocation)!=OriginKind::External;
            const auto originKind=excluded?OriginKind::OwnWindow:OriginKind::External;
            if(mousePending_) {mousePending_=false;indicator_.MouseActivity(lastMouseActivity_,session_.PhysicalCount()!=0);}
            const bool outsideReserved=outside_ && outside_->Touch(frame,session_.PhysicalCount());
            const bool indicatorReserved=!outsideReserved && indicator_.Reserve(frame,session_.PhysicalCount(),now);
            const bool reserve=outsideReserved || indicatorReserved || (geometry && edge_.Reserve(frame,session_.PhysicalCount(),mi.rcMonitor,x/96.,now,originKind));
            if(excluded || edge_.Active() || indicatorReserved || outsideReserved) session_.SuppressRecognition([this](const auto& a,auto m){Dispatch(a,m);});
            if(!session_.Frame(info.frameId,frame,x/96.,now,true,reserve,[this](auto p){return Send(p);},
                [this](const auto& a,auto m){Dispatch(a,m);})) {Fault(error_);return 0;}
            lastFrame_=info.frameId;
            indicator_.Frame(frame,now,[this](const auto& b,auto a,auto p){DispatchIndicator(b,a,p);});
            edge_.Frame(info.frameId,frame,now,[this](auto packet){DispatchEdge(packet);});
            if(registered_)UpdateHeartbeat();
            return 0;
        }
        return DefWindowProcW(window_,msg,wp,lp);
    }
    static LRESULT CALLBACK Proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
        auto* self=reinterpret_cast<RelayHost*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(msg==WM_NCCREATE) {
            self=static_cast<RelayHost*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            self->window_=hwnd;SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(msg==WM_NCDESTROY && self) {
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);self->window_=nullptr;
            return DefWindowProcW(hwnd,msg,wp,lp);
        }
        if(!self) return DefWindowProcW(hwnd,msg,wp,lp);
        try {return self->Message(msg,wp,lp);}
        catch(...) {self->Fault(ERROR_UNHANDLED_EXCEPTION);return 0;}
    }
public:
    RelayHost()=default;
    RelayHost(const RelayHost&)=delete;
    RelayHost& operator=(const RelayHost&)=delete;
    ~RelayHost() {Stop();StopHeartbeat();if(window_ && OnThread()) DestroyWindow(window_);}
    DWORD Error() const noexcept {return error_;}
    bool Registered() const noexcept {return registered_&&!faulted_;}
    HANDLE HeartbeatHandle()const noexcept{return heartbeat_.Handle();}
    void HeartbeatReady()noexcept{if(registered_)QueueTick();}
    void PollHeartbeat()noexcept{
        if(!registered_||!heartbeat_.Handle())return;
        const auto wait=WaitForSingleObject(heartbeat_.Handle(),0);
        if(wait==WAIT_OBJECT_0)HeartbeatReady();
        else if(wait!=WAIT_TIMEOUT)Fault(GetLastError());
    }
    void SetForegroundEventDriven(bool enabled)noexcept{foregroundEventDriven_=enabled;}
    void ApplyForeground(std::shared_ptr<const ForegroundSnapshot> snapshot){
        if(!foregroundEventDriven_||!registered_||!snapshot||!admission_.Open())return;
        if(!desktop_.CanInteract()){Fault(ERROR_ACCESS_DENIED);return;}
        foreground_=std::move(snapshot);foregroundDirty_=true;RefreshProfile();
        if(indicator_.Enabled())QueueTick();
        UpdateHeartbeat();
    }
    bool Faulted() const noexcept {return faulted_;}
    void ShowIndicator() {if(registered_&&admission_.Open()&&desktop_.CanInteract()){indicator_.Show(GetTickCount64());UpdateHeartbeat();}}
    void SuppressIndicator(bool value) {if(admission_.Open()){indicator_.Suppress(value);UpdateHeartbeat();}}
    bool RevealTaskbar() {
        if(!OnThread() || !registered_ || !admission_.Open() || faulted_ || stopping_ || !owner_.Held() || !desktop_.CanInteract() || !taskbar_) return false;
        // Set the deadline before altering the shell, including partial failure paths.
        taskbarDeadline_=GetTickCount64()+4000;
        UpdateHeartbeat();
        return registered_&&admission_.Open()&&taskbar_->Reveal();
    }
    bool KnownContactsReleased() noexcept {return OnThread() && session_.PhysicalTrackingValid() && release_.PollSystem();}
    size_t PendingContacts() const noexcept {return release_.Pending();}
    // Only an explicit opt-in with a fresh release acknowledgement may call Start.
    bool Start(HINSTANCE instance,MultiOptions options,bool requested,ReleasePermit permit,
            std::function<void(const MultiAction&,MultiMatch)> dispatch,
            EdgeBindings edges={},bool wide=false,std::function<void(GesturePacket)> edgeDispatch={},std::filesystem::path journal={},
            std::vector<MultiProfile> profiles={},std::shared_ptr<const std::atomic_bool> profileAvailability={},IndicatorBindings indicators={},bool showIndicator=false,std::shared_ptr<OutsideWatch> outside={},RelayAdmission admission={}) {
        if(!OnThread() || faulted_ || stopping_ || starting_ || dispatching_ || registered_ || window_ || session_.InjectedCount() || session_.PhysicalCount()) return false;
        admission_=admission;
        if(!StartingAllowed())return false;
        if(!RelayStartAllowed(requested&&options.enabled,HasRelayAccess(),desktop_.CanInteract(),permit.Fresh(GetTickCount64()),true)) return false;
        if(!StartingAllowed()||!owner_.Acquire()) return false;
        thread_=GetCurrentThreadId();
        starting_=true;struct StartScope{bool& flag;~StartScope(){flag=false;}} scope{starting_};
        auto abort=[&]{if(!error_)error_=ERROR_OPERATION_ABORTED;Stop();return false;};
        if(!StartingAllowed())return abort();
        if(FindWindowExW(HWND_MESSAGE,nullptr,L"TouchAssistant.GlobalTouchRelay",nullptr)) {owner_.Release();return false;}
        WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=Proc;cls.lpszClassName=ClassName;
        if(!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) {owner_.Release();return false;}
        if(!StartingAllowed())return abort();
        if(!CreateWindowExW(0,ClassName,L"TouchToys native relay",0,0,0,0,0,HWND_MESSAGE,nullptr,instance,this)) {
            owner_.Release();return false;
        }
        if(!StartingAllowed())return abort();
        try {
            globalOptions_=std::move(options);profiles_=std::move(profiles);profileAvailability_=std::move(profileAvailability);
            profileIndex_=-1;profileWindow_=nullptr;profilePid_=0;lastProfilesAvailable_=false;
            session_.Configure(globalOptions_);dispatch_=std::move(dispatch);
            indicator_.Configure(instance,std::move(indicators),showIndicator);outside_=std::move(outside);
            edge_.Configure(edgeDispatch?std::move(edges):EdgeBindings{},wide);
            edgeDispatch_=std::move(edgeDispatch);lastFrame_.reset();
            if(!journal.empty()) {
                taskbar_.emplace(std::move(journal));
                if(!StartingAllowed())return abort();
                if(!taskbar_->Restore()) {error_=ERROR_GEN_FAILURE;Stop();return false;}
            }
            taskbarDeadline_=0;
        }
        catch(...) {Stop();return false;}
        if(!StartingAllowed()||!StartSessionGuard(instance)||!StartingAllowed()||!InstallMouseHook(instance)||
            !StartingAllowed()||!InitializeTouchInjection(256,TOUCH_FEEDBACK_NONE)||!StartingAllowed()||
            !permit.Fresh(GetTickCount64())||!desktop_.CanInteract()||!StartingAllowed())return abort();
        if(!RegisterPointerInputTarget(window_,PT_TOUCH)){error_=GetLastError();return abort();}
        // Record acquisition even if revocation occurred inside the API.
        registered_=true;
        if(!StartingAllowed()||!session_.Resume(desktop_.CanInteract())||!StartingAllowed()||!StartHeartbeat()||!StartingAllowed())return abort();
        return true;
    }
    bool Stop() noexcept {
        if(!OnThread() || stopping_ || dispatching_) return false;
        stopping_=true;
        if(registered_&&!release_.Capture(session_.PhysicalIds()))faulted_=true;
        if(!session_.PhysicalTrackingValid())faulted_=true;
        // Capture a positive release while the original pointer target still
        // exists; a missing lookup after unregister is not proof of UP.
        release_.PollSystem();
        StopHeartbeat();
        RemoveMouseHook();if(!indicator_.Stop())faulted_=true;if(outside_) outside_->Disarm();
        const bool safe=desktop_.CanInteract();
        // Revoke callbacks before cancelling input. If unregister fails, destroy the
        // target on its owning thread; never attempt a fresh registration from this host.
        dispatch_={};edgeDispatch_={};edge_.Cancel([](auto){});lastFrame_.reset();
        bool unregistered=true;
        if(registered_) {
            unregistered=UnregisterPointerInputTarget(window_,PT_TOUCH)!=FALSE;
            if(!unregistered) {error_=GetLastError();faulted_=true;}
            registered_=false;
        }
        const bool contactsClean=session_.Pause(safe,[this](auto p){return Send(p);});
        const bool shellClean=!taskbarDeadline_ || (safe && owner_.Held() && taskbar_ && taskbar_->Restore());
        if(shellClean) taskbarDeadline_=0;
        const bool physicalClean=KnownContactsReleased();
        const bool clean=contactsClean && shellClean && physicalClean;
        bool destroyed=!window_ || DestroyWindow(window_)!=FALSE;
        if(!destroyed&&window_){SetWindowLongPtrW(window_,GWLP_USERDATA,0);window_=nullptr;}
        StopSessionGuard();
        if(!clean || !destroyed || !unregistered) faulted_=true;
        if(clean && destroyed && unregistered && !faulted_){owner_.Release();if(!owner_.Released())faulted_=true;}
        stopping_=false;
        return clean && destroyed && unregistered && !faulted_&&desktop_.ReleaseConfirmed();
    }
};
}
