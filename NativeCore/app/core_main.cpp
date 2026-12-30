#include "supervisor_trust.h"
#include "device_posture.h"
#include "core_restart_policy.h"
#include "restricted_child.h"
#include "configured_supervisor.h"
#include "manual_test_guard.h"
#include "core_control.h"
#include "core_control_client.h"
#include "dormant_settings.h"
#include "resident_release_readback.h"
#include "../input/desktop_gate.h"
#include <shlobj.h>
#include <wtsapi32.h>
#include <shellapi.h>
#include <utility>
#include <algorithm>
#include <cstdio>
#include <roapi.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.UI.Notifications.h>
namespace {
using namespace touchtoys::app;
using touchtoys::input::TabletTrustHandle;
bool CoreFallbackHostRequested()noexcept{
    const DWORD previousError=GetLastError();
    HANDLE event=OpenEventW(SYNCHRONIZE,FALSE,CoreFallbackHostEventName);
    if(!event){SetLastError(previousError);return false;}
    const bool requested=CoreFallbackSignalSet(event);
    CloseHandle(event);
    SetLastError(previousError);
    return requested;
}
void CoreSupervisorTrace(const wchar_t* stage,DWORD value=0)noexcept{
    struct LastErrorGuard{DWORD value{GetLastError()};~LastErrorGuard(){SetLastError(value);}} guard;
    try{
        wchar_t local[MAX_PATH+1]{};
        if(FAILED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,SHGFP_TYPE_CURRENT,local)))return;
        std::wstring directory(local);directory+=L"\\TouchAssistant";CreateDirectoryW(directory.c_str(),nullptr);
        directory+=L"\\diagnostics";CreateDirectoryW(directory.c_str(),nullptr);
        directory+=L"\\supervisor-route.log";
        HANDLE file=CreateFileW(directory.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)return;
        wchar_t line[256]{};
        const int chars=swprintf_s(line,_countof(line),L"%llu %s error=%lu\r\n",
            static_cast<unsigned long long>(GetTickCount64()),stage,value);
        if(chars>0){DWORD written{};(void)WriteFile(file,line,static_cast<DWORD>(chars*sizeof(wchar_t)),&written,nullptr);}
        CloseHandle(file);
    }catch(...){}
}
using touchtoys::input::DesktopGate;
// Carry the original Core guard across the detached launch boundary.
TabletTrustHandle detachedCoreGuard;
// A WER-launched process gets at most one recovery generation. It does
// not re-register, even if it later reconstructs its observer in-process.
bool recoveredCoreProcess=false;
class DormantRestartRegistration{
    bool armed_{};
public:
    void Arm(bool manualStandby,bool pendingExitClear,bool suppressed=false)noexcept{
        if(armed_||!CanArmDormantRestart(recoveredCoreProcess,pendingExitClear,suppressed))return;
        const auto hr=RegisterApplicationRestart(DormantRestartCommand(manualStandby),DormantRestartFlags);
        armed_=SUCCEEDED(hr);
        CoreSupervisorTrace(armed_?L"core-wer-restart-registered":L"core-wer-restart-register-failed",static_cast<DWORD>(hr));
    }
    void Disarm()noexcept{
        if(!armed_)return;
        const auto hr=UnregisterApplicationRestart();
        armed_=FAILED(hr);
        CoreSupervisorTrace(armed_?L"core-wer-restart-unregister-failed":L"core-wer-restart-unregistered",static_cast<DWORD>(hr));
    }
    ~DormantRestartRegistration(){Disarm();}
};
enum class ProbeResult:int { Clean=0, Rejected=2, LaunchFailed=3, Unconfirmed=4, SwitchToResident=5, SwitchToResidentSettings=6, SwitchToTabletResident=7, SwitchToManualResident=8, SwitchToManualResidentSettings=9, ResumeTabletObserver=10, ResumeTabletObserverAfterFailure=11, SwitchToColdTabletResident=12, SwitchToUrlResident=13 };
struct Observation {
    unsigned postureMessages{},sessionMessages{};
    DevicePosture posture=DevicePosture::Unknown;
    bool close{},unsafe{},explicitStop{},disableRequested{},manualStandby{},sessionPaused{};
    int wakeRequested{};
    NOTIFYICONDATAW tray{};
    UINT taskbarCreated{};
    HICON trayIcon{};
    bool trayAdded{},trayV4{};
    static constexpr UINT TrayMessage=WM_APP+1;
    static constexpr UINT SessionRevalidateTimer=WM_APP+0x31;
    bool RefreshTrayIcon(){
        const auto self=SupervisorImagePath(GetCurrentProcess());
        const auto path=std::filesystem::path(self).parent_path()/L"Assets"/L"TouchToys.ico";
        const auto dpi=GetDpiForSystem();
        const int width=std::max(16,GetSystemMetricsForDpi(SM_CXSMICON,dpi));
        const int height=std::max(16,GetSystemMetricsForDpi(SM_CYSMICON,dpi));
        if(trayIcon&&width==trayWidth&&height==trayHeight)return true;
        auto next=static_cast<HICON>(LoadImageW(nullptr,path.c_str(),IMAGE_ICON,width,height,LR_LOADFROMFILE));
        if(!next)return trayIcon!=nullptr;
        const auto old=trayIcon;
        if(trayAdded){
            auto updated=tray;updated.uFlags=NIF_ICON;updated.hIcon=next;
            if(!Shell_NotifyIconW(NIM_MODIFY,&updated)){DestroyIcon(next);return old!=nullptr;}
        }
        trayIcon=next;tray.hIcon=next;trayWidth=width;trayHeight=height;
        if(old)DestroyIcon(old);
        return true;
    }
    int trayWidth{},trayHeight{};
    bool AddTray(HWND hwnd){
        if(!RefreshTrayIcon())return false;
        taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
        tray={};tray.cbSize=sizeof(tray);tray.hWnd=hwnd;tray.uID=1;
        tray.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP|NIF_SHOWTIP;tray.uCallbackMessage=TrayMessage;tray.hIcon=trayIcon;
        wcscpy_s(tray.szTip,L"TouchToys");
        trayAdded=Shell_NotifyIconW(NIM_ADD,&tray)!=FALSE;
        if(trayAdded){tray.uVersion=NOTIFYICON_VERSION_4;trayV4=Shell_NotifyIconW(NIM_SETVERSION,&tray)!=FALSE;}
        return trayAdded;
    }
    void NotifyMinimalCoreMode() noexcept{
        if(!SessionUnlocked()){CoreSupervisorTrace(L"mode-notification-session-locked");return;}
        DesktopGate desktop;if(!desktop.CanInteract()){CoreSupervisorTrace(L"mode-notification-desktop-unavailable");return;}
        const auto initialized=RoInitialize(RO_INIT_MULTITHREADED);
        if(FAILED(initialized)&&initialized!=RPC_E_CHANGED_MODE){
            CoreSupervisorTrace(L"mode-notification-apartment-failed",static_cast<DWORD>(initialized));return;
        }
        struct ApartmentScope{bool owned;~ApartmentScope(){if(owned)RoUninitialize();}} apartment{SUCCEEDED(initialized)};
        try{
            using namespace winrt::Windows::UI::Notifications;
            // Attribute the notification to the visible TouchToys App entry,
            // not the hidden Core App entry. Derive the registered package family.
            #if TOUCHTOYS_ORIGINAL_HOST_FORMAL_DESKTOP
            const auto notifier=ToastNotificationManager::CreateToastNotifier(L"TouchToys.Desktop");
#else
            const auto family=winrt::Windows::ApplicationModel::Package::Current().Id().FamilyName();
            const auto notifier=ToastNotificationManager::CreateToastNotifier(
                winrt::hstring(std::wstring(family)+L"!App"));
#endif
            const auto setting=notifier.Setting();
            if(setting!=NotificationSetting::Enabled){
                CoreSupervisorTrace(L"mode-notification-os-disabled",static_cast<DWORD>(setting));return;
            }
            winrt::Windows::Data::Xml::Dom::XmlDocument xml;
            xml.LoadXml(L"<toast><visual><binding template='ToastGeneric'><text/></binding></visual></toast>");
            const bool chinese=PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_CHINESE;
            xml.GetElementsByTagName(L"text").Item(0).AppendChild(xml.CreateTextNode(
                chinese?L"\u5DF2\u8FDB\u5165\u6781\u7B80\u6838\u5FC3\u6A21\u5F0F":L"Minimal Core mode activated"));
            ToastNotification toast(xml);
            toast.Tag(L"mode-minimal");
            toast.Group(L"TouchToys");
            notifier.Show(toast);
            CoreSupervisorTrace(L"mode-notification-sent");
        }catch(const winrt::hresult_error& error){
            CoreSupervisorTrace(L"mode-notification-failed",static_cast<DWORD>(error.code().value));
        }catch(...){CoreSupervisorTrace(L"mode-notification-unknown-failure");}
    }
    bool RemoveTray() noexcept{
        if(!trayAdded)return true;
        if(!Shell_NotifyIconW(NIM_DELETE,&tray))return false;
        trayAdded=false;return true;
    }
    ~Observation(){RemoveTray();if(trayIcon)DestroyIcon(trayIcon);}
    bool RevalidateSession()noexcept{
        if(close||unsafe||!SessionUnlocked())return false;
        DesktopGate desktop;
        if(!desktop.CanInteract()||!DesktopGate::ProcessReleaseConfirmed())return false;
        sessionPaused=false;posture=ReadDevicePosture();++postureMessages;CoreSupervisorTrace(L"session-revalidated",static_cast<DWORD>(posture));return true;
    }
    void PauseSession(HWND hwnd,DWORD interval=1000)noexcept{
        sessionPaused=true;CoreSupervisorTrace(L"session-paused",interval);
        (void)SetTimer(hwnd,SessionRevalidateTimer,interval,nullptr);
    }
    void ResumeSession(HWND hwnd)noexcept{
        sessionPaused=true;CoreSupervisorTrace(L"session-resume-event");
        if(RevalidateSession())KillTimer(hwnd,SessionRevalidateTimer);
        else (void)SetTimer(hwnd,SessionRevalidateTimer,150,nullptr);
    }
    bool RequestWake(int intent){
        DesktopGate desktop;
        if(controlStatus!=CoreControlStatus::Dormant||close||unsafe||sessionPaused||disableRequested||wakeRequested||
            !SessionUnlocked()||!desktop.CanInteract()||!DesktopGate::ProcessReleaseConfirmed())return false;
        wakeRequested=intent;return true;
    }
    CoreControlPipe controlPipe;
    std::wstring controlPeer;
    CoreControlStatus controlStatus=CoreControlStatus::Unavailable;
    static LRESULT CALLBACK Proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
        auto* self=reinterpret_cast<Observation*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(msg==WM_NCCREATE){
            self=static_cast<Observation*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(self&&self->taskbarCreated&&msg==self->taskbarCreated){
            self->trayAdded=false;self->trayWidth=0;self->trayHeight=0;self->AddTray(hwnd);return 0;
        }
        if(self&&self->trayAdded&&(msg==WM_SETTINGCHANGE||msg==WM_DPICHANGED||msg==WM_DISPLAYCHANGE))self->RefreshTrayIcon();
        if(self&&self->trayAdded&&msg==TrayMessage){
            const auto action=LOWORD(lp);
            if(action==NIN_SELECT||action==NIN_KEYSELECT||action==WM_LBUTTONUP)self->RequestWake(2);
            if((self->trayV4&&action==WM_CONTEXTMENU)||(!self->trayV4&&action==WM_RBUTTONUP)){
                if(self->controlStatus!=CoreControlStatus::Dormant||self->close||self->unsafe||self->sessionPaused||self->wakeRequested)return 0;
                HMENU menu=CreatePopupMenu();
                if(menu){
                    const bool chinese=PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_CHINESE;
                    AppendMenuW(menu,MF_STRING,1,chinese?L"\u8bbe\u7f6e":L"Settings");
                    AppendMenuW(menu,MF_STRING,2,chinese?L"\u9000\u51fa":L"Exit");
                    POINT pt{};GetCursorPos(&pt);SetForegroundWindow(hwnd);
                    const auto cmd=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,pt.x,pt.y,0,hwnd,nullptr);
                    DestroyMenu(menu);PostMessageW(hwnd,WM_NULL,0,0);
                    if(cmd==1)self->RequestWake(2);
                    if(cmd==2&&self->controlStatus==CoreControlStatus::Dormant&&!self->wakeRequested)self->close=self->explicitStop=true;
                }
            }
            return 0;
        }
        if(self&&msg==WM_COPYDATA&&!self->controlPeer.empty()){
            try{
                const auto command=DecodeCoreControl(reinterpret_cast<const COPYDATASTRUCT*>(lp));
                if(!command)return 0;
                self->controlPipe.RecoverClosed();
                DWORD senderPid{};const auto sender=reinterpret_cast<HWND>(wp);
                if(!GetWindowThreadProcessId(sender,&senderPid)||
                   !CoreControlPeer(sender,self->controlPeer,SupervisorRole::Core,SupervisorRole::Host)||
                   !self->controlPipe.Consume(senderPid,*command))return 0;
                if(*command==CoreControlCommand::WakeResident||*command==CoreControlCommand::WakeResidentSettings||*command==CoreControlCommand::WakeResidentUrl){
                    if(!self->RequestWake(*command==CoreControlCommand::WakeResidentUrl?3:*command==CoreControlCommand::WakeResidentSettings?2:1))return 0;
                    return static_cast<LRESULT>(CoreControlStatus::ExitRequested);
                }
                if(*command==CoreControlCommand::RequestStandby)return 0;
                if(*command==CoreControlCommand::DisableTabletMode||*command==CoreControlCommand::DormantStop){
                    if(self->wakeRequested||(self->manualStandby&&*command==CoreControlCommand::DisableTabletMode))return 0;
                    touchtoys::input::DesktopGate desktop;
                    if(!CanManageDormant(self->controlStatus,!self->close&&!self->unsafe&&!self->sessionPaused&&SessionUnlocked()&&desktop.CanInteract()&&DesktopGate::ProcessReleaseConfirmed(),
                        ReadDevicePosture()==DevicePosture::Laptop,self->disableRequested))return 0;
                    if(*command==CoreControlCommand::DormantStop)self->close=self->explicitStop=true;
                    else self->disableRequested=true;
                    return static_cast<LRESULT>(CoreControlStatus::ExitRequested); // intent only
                }
                if(*command==CoreControlCommand::Stop)self->close=self->explicitStop=true;
                return static_cast<LRESULT>(self->controlStatus==CoreControlStatus::Blocked?CoreControlStatus::Blocked:self->close?CoreControlStatus::ExitRequested:self->controlStatus);
            }catch(...){return 0;}
        }
        if(self&&((msg==WM_SETTINGCHANGE&&lp&&IsPostureNotification(reinterpret_cast<const wchar_t*>(lp)))||msg==WM_DEVICECHANGE)){
            ++self->postureMessages;self->posture=ReadDevicePosture();return 0;
        }
        if(self&&msg==WM_TIMER&&wp==Observation::SessionRevalidateTimer){
            if(self->RevalidateSession())KillTimer(hwnd,Observation::SessionRevalidateTimer);
            return 0;
        }
        if(self&&msg==WM_WTSSESSION_CHANGE){
            ++self->sessionMessages;
            if(PausesPostureSession(msg,wp))self->PauseSession(hwnd);
            else if(ResumesPostureSession(msg,wp))self->ResumeSession(hwnd);
            else if(RevokesPostureSession(msg,wp))self->unsafe=true;
            return 0;
        }
        if(self&&msg==WM_POWERBROADCAST){
            if(PausesPostureSession(msg,wp))self->PauseSession(hwnd,1000);
            else if(ResumesPostureSession(msg,wp))self->ResumeSession(hwnd);
            return TRUE;
        }
        if(self&&(msg==WM_CLOSE||msg==WM_QUERYENDSESSION)){self->close=self->explicitStop=true;return msg==WM_QUERYENDSESSION?TRUE:0;}
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
};
struct ObserverWindow{
    Observation observation;HWND hwnd{};bool registered{},classRegistered{};const wchar_t* className{};
    explicit ObserverWindow(const wchar_t* cls=L"TouchToys.Core.Diagnostic"):className(cls){
        observation.posture=ReadDevicePosture();
        WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=cls;wc.lpfnWndProc=Observation::Proc;
        if(!RegisterClassW(&wc))return;classRegistered=true;
        hwnd=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,L"",WS_POPUP,0,0,0,0,nullptr,nullptr,wc.hInstance,&observation);
        if(hwnd)registered=WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_THIS_SESSION)!=FALSE;
    }
    ~ObserverWindow(){observation.RemoveTray();if(hwnd)KillTimer(hwnd,Observation::SessionRevalidateTimer);if(registered)WTSUnRegisterSessionNotification(hwnd);if(hwnd)DestroyWindow(hwnd);if(classRegistered)UnregisterClassW(className,GetModuleHandleW(nullptr));}
    bool Safe()const noexcept{return registered&&!observation.close&&!observation.unsafe;}
    void Pump(){
        MSG msg{};
        for(unsigned i=0;i<64&&PeekMessageW(&msg,nullptr,0,0,PM_REMOVE);++i){
            if(msg.message==WM_QUIT){observation.close=observation.explicitStop=true;break;}
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
    }
};
bool WaitForInteractiveSession(ObserverWindow& window)noexcept{
    const auto started=GetTickCount64();
    bool waited=false;
    while(window.Safe()&&!CoreFallbackHostRequested()){
        if(!window.observation.sessionPaused&&SessionUnlocked()){
            DesktopGate desktop;
            if(desktop.CanInteract()&&DesktopGate::ProcessReleaseConfirmed()){
                if(waited)CoreSupervisorTrace(L"session-wait-ready",static_cast<DWORD>(GetTickCount64()-started));
                return true;
            }
        }
        waited=true;
        const auto result=MsgWaitForMultipleObjectsEx(0,nullptr,500,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if(result==WAIT_FAILED)return false;
        window.Pump();
    }
    return false;
}
int Observe(unsigned seconds,bool config=false){
    ObserverWindow window;if(!window.registered)return 3;
    std::unique_ptr<CoreConfigWatch> watch;
    if(config){
        PWSTR local{};if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))return 3;
        std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> path(local,CoTaskMemFree);
        watch=std::make_unique<CoreConfigWatch>(std::filesystem::path(local)/L"TouchAssistant"/L"settings.json");
        if(!watch->Start())return 3;
        (void)watch->Refresh(); // diagnostic only: never arm or launch
    }
    TabletTrustHandle timer(CreateWaitableTimerW(nullptr,FALSE,nullptr));
    LARGE_INTEGER due{};due.QuadPart=-static_cast<LONGLONG>(seconds)*10000000;
    if(!timer||!SetWaitableTimer(timer.h,&due,0,nullptr,nullptr,FALSE))return 3;
    while(!window.observation.close){
        HANDLE handles[]{timer.h,watch?watch->Event():nullptr,watch?watch->ParentEvent():nullptr};
        if(watch&&(!handles[1]||!handles[2]))return 4;
        const DWORD count=watch?3:1;
        const auto result=MsgWaitForMultipleObjectsEx(count,handles,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if(result==WAIT_OBJECT_0)return 0;
        if(watch&&(result==WAIT_OBJECT_0+1||result==WAIT_OBJECT_0+2)){(void)watch->Refresh();if(!watch->Event())return 4;}
        else if(result!=WAIT_OBJECT_0+count)return 4;
        window.Pump();
    }
    return 0;
}
// Explicit signed diagnostic: one bounded asynchronous handshake. No
// posture-triggered startup, input registration, settings, or retry.
ProbeResult TrustedProbe(){
    const auto pin=LoadSupervisorSignerPin();
    if(!pin)return ProbeResult::Rejected;
    const auto self=SupervisorImagePath(GetCurrentProcess());
    const auto slash=self.find_last_of(L'\\');
    if(slash==self.npos)return ProbeResult::Rejected;
    const auto target=self.substr(0,slash)+L"\\"+std::wstring(FeatureImageName);
    if(!SupervisorPairPaths(self,target))return ProbeResult::Rejected;
    SupervisorTrustedImage own(self),image(target);
    if(!own.Verify(self,GetCurrentProcess(),pin)||!image.Verify(target,GetCurrentProcess(),pin))return ProbeResult::Rejected;
    ObserverWindow window;
    if(!window.Safe()||!SessionUnlocked())return ProbeResult::Rejected;
    window.Pump();if(!window.Safe())return ProbeResult::Rejected;
    RestrictedChild child;
    if(!child.Start(target,TrustedSupervisorProbeFlag))return ProbeResult::LaunchFailed;
    bool stopping=false,valid=false;
    auto deadline=GetTickCount64()+5000;
    auto requestStop=[&]{
        if(stopping)return true;
        stopping=true;deadline=GetTickCount64()+5000;return child.RequestStop();
    };
    for(;;){
        const auto now=GetTickCount64();
        if(now>=deadline){
            if(stopping)return ProbeResult::Unconfirmed;
            if(!requestStop())return ProbeResult::Unconfirmed;
            continue;
        }
        HANDLE handles[]{child.Process(),child.ReadyEvent()};
        const DWORD count=stopping?1:2;
        const auto result=MsgWaitForMultipleObjectsEx(count,handles,DWORD(deadline-now),QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if(result==WAIT_FAILED)return ProbeResult::Unconfirmed;
        window.Pump();
        if(!window.Safe()&& !requestStop())return ProbeResult::Unconfirmed;
        if(result==WAIT_OBJECT_0){
            bool clean{};if(!child.Reap(clean))return ProbeResult::Unconfirmed;
            return stopping&&valid&&clean&&GetTickCount64()<deadline&&window.Safe()&&SessionUnlocked()?ProbeResult::Clean:ProbeResult::Unconfirmed;
        }
        if(!stopping&&result==WAIT_OBJECT_0+1){
            valid=GetTickCount64()<deadline&&WaitForSingleObject(child.Process(),0)==WAIT_TIMEOUT&&
                touchtoys::input::TabletPathEqual(SupervisorImagePath(child.Process()),target)&&
                SameOwnerUserSession(child.Process())&&SupervisorSameTokenContext(child.Process())&&SessionUnlocked();
            if(!requestStop())return ProbeResult::Unconfirmed;
        }
    }
}
// Explicit production entry. Never use a diagnostic or Debug trust bypass.
// Approval is OFF in ordinary builds until physical and cleanup acceptance.
ProbeResult SuperviseTablet(const LifecycleHandles* handoff=nullptr,bool manualStandby=false,bool resumeObserver=false,bool suppressAutomaticStart=false){
    if(!OriginalHostRuntimeEnabled())return ProbeResult::Rejected;
    const auto pin=LoadSupervisorSignerPin();
    if(!OriginalHostRuntimeEnabled()||!pin||!SupervisorRoleToken(GetCurrentProcess(),SupervisorRole::Core))return ProbeResult::Rejected;
    const auto self=SupervisorImagePath(GetCurrentProcess());
    const auto slash=self.find_last_of(L'\\');
    if(slash==self.npos)return ProbeResult::Rejected;
    const auto target=self.substr(0,slash)+L"\\"+std::wstring(SupervisorHostImage(SupervisorHostKind::OriginalHost));
    if(!SupervisorPairPaths(self,target,SupervisorHostKind::OriginalHost))return ProbeResult::Rejected;
    SupervisorTrustedImage own(self),image(target);
    if(!own.Verify(self,GetCurrentProcess(),pin)||!image.Verify(target,GetCurrentProcess(),pin))return ProbeResult::Rejected;
    if(handoff&&(!handoff->Valid()||!OriginalHostRuntimeEnabled(handoff->owner)||!SameOwnerUserSession(handoff->owner)||!SupervisorRoleContext(handoff->owner,SupervisorRole::Core,SupervisorRole::Host)||
        !touchtoys::input::TabletPathEqual(SupervisorImagePath(handoff->owner),target)||
        WaitForSingleObject(handoff->stop,0)!=WAIT_TIMEOUT||WaitForSingleObject(handoff->ready,0)!=WAIT_TIMEOUT||
        WaitForSingleObject(handoff->clean,0)!=WAIT_TIMEOUT))return ProbeResult::Rejected;
    // One supervisor per Windows session. Hold until its tracked child exits.
    // This is not an input authorization token or a hostile-user security boundary.
    TabletTrustHandle exclusive(resumeObserver?std::exchange(detachedCoreGuard.h,nullptr):CreateMutexW(nullptr,FALSE,L"Local\\TouchToys.Core.Supervisor.v1"));
    const auto creation=GetLastError();
    if(!exclusive||(!resumeObserver&&creation==ERROR_ALREADY_EXISTS))return ProbeResult::Rejected;
    auto retainGuard=[&](ProbeResult result){detachedCoreGuard.h=std::exchange(exclusive.h,nullptr);return result;};
    // Keep a non-signaled manual-reset event in the existing message wait.
    // The fallback Host can signal it even when no config or posture changes.
    TabletTrustHandle fallbackWake(CreateEventW(nullptr,TRUE,FALSE,CoreFallbackHostEventName));
    if(!fallbackWake)CoreSupervisorTrace(L"fallback-wake-unavailable",GetLastError());
    if(CoreFallbackHostRequested())return ProbeResult::Clean;
    // Core guard is created first; the legacy launcher checks its presence
    // after acquiring its own instance mutex. Either side may reject a race.
    // Child inherits the Core guard even if its parent exits unexpectedly.
    ManualTestGuard legacyGuard;
    auto reserveLegacy=[&]{
        return legacyGuard.Acquire(std::span<const wchar_t* const>(ManualConflicts).first(4))&&legacyGuard.ReleaseSlot(0);
    };
    // Cold startup claims all conflicts now. A live handoff must wait
    // until the actual ordinary parent exits, while retaining Core guard.
    if(!handoff&&!reserveLegacy())return ProbeResult::Rejected;
    ObserverWindow window(CoreControlClass);window.Pump();
    DormantRestartRegistration restart;
    auto switchTo=[&](ProbeResult result){
        restart.Disarm();
        return window.observation.RemoveTray()?retainGuard(result):ProbeResult::Unconfirmed;
    };
    auto posture=ReadDevicePosture();
    if(!DormantCoreReleaseGate(OriginalHostRuntimeEnabled(),bool(pin),
        window.Safe()&&(resumeObserver||SessionUnlocked())))return ProbeResult::Rejected;
    PWSTR local{};
    if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))return ProbeResult::Rejected;
    std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> path(local,CoTaskMemFree);
    const auto directory=std::filesystem::path(local)/L"TouchAssistant";
    SupervisorPendingExit recoveryInterlock(directory.parent_path()/L"TouchToys.supervisor-pending-exit.v1");
    // The recovery argument is not admission. Existing signed-image, token,
    // conflict, session and config checks still apply; never clear a marker.
    if(recoveredCoreProcess&&!recoveryInterlock.ClearForStart()){
        CoreSupervisorTrace(L"core-wer-restart-pending-exit");
        return ProbeResult::Unconfirmed;
    }
    bool livePredecessorExited=false;
    if(handoff){
        SupervisorPendingExit journal(directory.parent_path()/L"TouchToys.supervisor-pending-exit.v1");
        if(!journal.ClearForStart())return ProbeResult::Unconfirmed;
        // Journal is durable before the parent can see Ready. No feature
        // generation may start during this bounded one-shot wait.
        const auto initialSetting=ReadCoreTabletSetting(directory/L"settings.json");
        if((initialSetting!=CoreTabletSetting::Enabled&&(!manualStandby||initialSetting!=CoreTabletSetting::Disabled))||
            !window.Safe()||WaitForSingleObject(handoff->owner,0)!=WAIT_TIMEOUT)return ProbeResult::Rejected;
        if(!WaitForInteractiveSession(window))return ProbeResult::Clean;
        if(!journal.Begin(handoff->owner))return ProbeResult::Unconfirmed;
        if(!SetEvent(handoff->ready))return ProbeResult::Unconfirmed;
        const auto deadline=GetTickCount64()+SupervisorTiming::HostPredecessorExitMs;
        for(;;){
            const auto now=GetTickCount64();if(now>=deadline)return ProbeResult::Unconfirmed;
            HANDLE waits[]{handoff->owner,handoff->stop};
            const auto result=MsgWaitForMultipleObjectsEx(2,waits,DWORD(deadline-now),QS_ALLINPUT,MWMO_INPUTAVAILABLE);
            window.Pump();
            if(GetTickCount64()>=deadline||result==WAIT_FAILED)return ProbeResult::Unconfirmed;
            const auto ownerState=WaitForSingleObject(handoff->owner,0);
            if(ownerState!=WAIT_TIMEOUT&&ownerState!=WAIT_OBJECT_0)return ProbeResult::Unconfirmed;
            if(result==WAIT_OBJECT_0||ownerState==WAIT_OBJECT_0){
                const bool clean=ConfirmResidentHandoffExit(handoff->owner,handoff->clean)&&ConfirmResidentExternalReadback(directory);
                bool closed=true;
                for(HANDLE h:{handoff->owner,handoff->stop,handoff->ready,handoff->clean})if(!CloseHandle(h))closed=false;
                if(!closed)return ProbeResult::Unconfirmed;
                // A dead but unconfirmed feature host leaves evidence for the next
                // exclusive feature admission; Core itself can observe posture.
                if(clean&&!journal.CompleteAcceptedExit())return ProbeResult::Unconfirmed;
                // A live authenticated predecessor has exited. This is
                // not feature-cleanup proof: the admitted dormant observer
                // can exist while unconfirmed cleanup stays journaled.
                livePredecessorExited=true;
                CoreSupervisorTrace(L"mode-notification-predecessor-exited",clean?1u:0u);
                break;
            }
            // Only the trusted parent may explicitly cancel BEFORE cleanup;
            // a lost parent, late ACK, timeout or failed release retains marker.
            if(result==WAIT_OBJECT_0+1){
                if(WaitForSingleObject(handoff->owner,0)!=WAIT_TIMEOUT||WaitForSingleObject(handoff->clean,0)!=WAIT_TIMEOUT||
                    !journal.CancelUnstartedAttempt())return ProbeResult::Unconfirmed;
                return ProbeResult::Clean;
            }
            if(result!=WAIT_OBJECT_0+2)return ProbeResult::Unconfirmed;
        }
        if(!window.Safe())return ProbeResult::Clean;
        if(!reserveLegacy())return ProbeResult::Rejected;
        // Parent may have disabled the option during a clean handoff.
        const auto setting=ReadCoreTabletSetting(directory/L"settings.json");
        if(!manualStandby&&setting==CoreTabletSetting::Disabled)return switchTo(ProbeResult::SwitchToResident);
        if(setting!=CoreTabletSetting::Enabled&&(!manualStandby||setting!=CoreTabletSetting::Disabled))return ProbeResult::Rejected;
    }
    CoreConfigWatch watch(directory/L"settings.json");
    if(!watch.Start())return ProbeResult::Rejected;
    auto validSetting=[](CoreTabletSetting s){return s==CoreTabletSetting::Enabled||s==CoreTabletSetting::Disabled;};
    auto wakeResult=[&]{
        const auto setting=watch.Refresh();
        DesktopGate desktop;
        if(!validSetting(setting)||watch.Changed()||!window.Safe()||window.observation.sessionPaused||!SessionUnlocked()||
            !desktop.CanInteract()||!DesktopGate::ProcessReleaseConfirmed())return ProbeResult::Unconfirmed;
        return switchTo(window.observation.wakeRequested==3?ProbeResult::SwitchToUrlResident:window.observation.wakeRequested==2?ProbeResult::SwitchToManualResidentSettings:ProbeResult::SwitchToManualResident);
    };
    if(!window.observation.controlPipe.Open(CoreControlPipeName()))return ProbeResult::Rejected;
    // Explorer may not be ready yet; TaskbarCreated re-registers the icon.
    window.observation.AddTray(window.hwnd);
    auto notifyMinimalCore=[&]{
        // Announce only actual dormant admission after a live trusted
        // transfer. Cold boot/retry stays silent. Do not require cleanup
        // proof, which continues to govern feature admission independently.
        if(!livePredecessorExited)return;
        if(!ConsumeDormantModeNotice(livePredecessorExited,ReadModeSwitchNotifications(directory/L"settings.json"))){
            CoreSupervisorTrace(L"mode-notification-preference-off-or-unavailable");return;
        }
        CoreSupervisorTrace(L"mode-notification-dormant-admitted",static_cast<DWORD>(posture));
        window.observation.NotifyMinimalCoreMode();
    };
    if(manualStandby){
        window.observation.manualStandby=true;
        // A manual standby request never rewrites the tablet-only setting.
        // The dormant Core uses the same event-driven config/session/posture
        // notifications. A real posture or config transition restores policy.
        const auto initial=watch.Refresh();
        if(!validSetting(initial)||watch.Changed()||!window.Safe())return ProbeResult::Rejected;
        if(!WaitForInteractiveSession(window))return ProbeResult::Clean;
        posture=ReadDevicePosture();const auto initialPosture=posture;
        window.observation.posture=posture;
        window.observation.controlPeer=target;
        window.observation.controlStatus=CoreControlStatus::Dormant;
        restart.Arm(true,recoveryInterlock.ClearForStart());
        notifyMinimalCore();
        for(;;){
            if(CoreFallbackHostRequested())return ProbeResult::Clean;
            HANDLE waits[]{watch.Event(),watch.ParentEvent(),fallbackWake.h};
            if(!waits[0]||!waits[1])return ProbeResult::Unconfirmed;
            const DWORD count=fallbackWake?3u:2u;
            const auto result=MsgWaitForMultipleObjectsEx(count,waits,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
            if(result==WAIT_FAILED||result>WAIT_OBJECT_0+count)return ProbeResult::Unconfirmed;
            if(CoreFallbackSignalSet(fallbackWake.h)||CoreFallbackHostRequested())return ProbeResult::Clean;
            window.Pump();
            if(!window.Safe())return ProbeResult::Clean;
            if(window.observation.sessionPaused||!SessionUnlocked())continue;
            if(window.observation.wakeRequested)return wakeResult();
            const auto setting=watch.Refresh();
            if(!validSetting(setting)||!watch.Event())return ProbeResult::Unconfirmed;
            if(watch.Changed())continue;
            posture=ReadDevicePosture();
            const bool transitioned=setting!=initial||(posture!=DevicePosture::Unknown&&posture!=initialPosture);
            if(!transitioned)continue;
            if(setting==CoreTabletSetting::Disabled)return switchTo(ProbeResult::SwitchToResident);
            if(setting!=initial||posture!=DevicePosture::Unknown){
                restart.Disarm();window.observation.manualStandby=false;break;
            }
        }
    }
    if(resumeObserver){
        if(!WaitForInteractiveSession(window))return ProbeResult::Clean;
        if(watch.Refresh()==CoreTabletSetting::Disabled&&!watch.Changed())
            return switchTo(ProbeResult::SwitchToResident);
    }
    if(watch.Refresh()!=CoreTabletSetting::Enabled||watch.Changed()||!window.Safe())return ProbeResult::Rejected;
    if(!WaitForInteractiveSession(window))return ProbeResult::Clean;
    if(watch.Refresh()!=CoreTabletSetting::Enabled||watch.Changed())return ProbeResult::Rejected;
    // Real Surface trace showed a 625 ms reversal. Delay only new starts;
    // existing stop/revocation paths remain immediate.
    // Original host drains HID/helper (up to 17s), queued input, capture and UI in order.
    // Bounded deadline is not permission to force-kill or accept uncertain cleanup.
    ConfiguredSupervisor supervisor(watch,SupervisorTiming::ActiveHostReadyMs,SupervisorTiming::ActiveHostCleanupMs,
        nullptr,SupervisorTiming::SlateSettleMs,true,true);
    if(!supervisor.Authorize(true,true))return ProbeResult::Rejected;
    if(CoreFallbackHostRequested()){supervisor.Close();return ProbeResult::Clean;}
    window.observation.controlPeer=target;
    window.observation.controlStatus=CoreControlStatus::Dormant;
    window.observation.posture=posture;
    TabletHandoffRetryGate retryGate(suppressAutomaticStart);
    posture=ReadDevicePosture();window.observation.posture=posture;supervisor.Posture(retryGate.Observe(posture));
    // Register only after successful observer admission, never in a failed
    // automatic retry cycle or during an in-flight parent/child handshake.
    if(posture==DevicePosture::Laptop)restart.Arm(false,recoveryInterlock.ClearForStart(),suppressAutomaticStart);
    if(posture==DevicePosture::Laptop)notifyMinimalCore();
    bool observedLaptop=posture==DevicePosture::Laptop;
    auto postureMessages=window.observation.postureMessages;
    bool dormantModeChanged=false,dormantWriteFault=false;
    bool lastSessionReady=false;
    auto pump=[&]{
        if(fallbackWake?CoreFallbackSignalSet(fallbackWake.h):CoreFallbackHostRequested())window.observation.close=window.observation.explicitStop=true;
        if(supervisor.ExplicitExitRequested())window.observation.close=window.observation.explicitStop=true;
        window.observation.controlStatus=CoreStatus(supervisor.Phase(),window.observation.close);
        window.Pump();
        if(window.observation.posture==DevicePosture::Laptop)observedLaptop=true;
        if(!window.Safe()||window.observation.wakeRequested||window.observation.disableRequested)restart.Disarm();
        if(std::exchange(window.observation.disableRequested,false)){
            auto safe=[&]{touchtoys::input::DesktopGate desktop;return window.Safe()&&!window.observation.sessionPaused&&SessionUnlocked()&&desktop.CanInteract()&&DesktopGate::ProcessReleaseConfirmed()&&ReadDevicePosture()==DevicePosture::Laptop&&
                supervisor.Phase()==FeaturePhase::Dormant&&!supervisor.HasChild();};
            if(safe()&&watch.Refresh()==CoreTabletSetting::Enabled&&!watch.Changed()){
                const auto result=[&](){
                    try{
                        // Explicit setting mutation is the sole demand for the
                        // existing WinRT writer. Never initialize in dormant wait.
                        winrt::init_apartment(winrt::apartment_type::single_threaded);
                        struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
                        return DisableDormantTabletMode(directory/L"settings.json",safe);
                    }catch(...){return DormantModeWriteResult::Unconfirmed;}
                }();
                dormantModeChanged=result==DormantModeWriteResult::Applied;
                dormantWriteFault=result==DormantModeWriteResult::Unconfirmed;
                if(dormantModeChanged||dormantWriteFault){window.observation.close=true;supervisor.Close();}
            }
        }
        if(!DesktopGate::ProcessReleaseConfirmed()){window.observation.unsafe=true;supervisor.Close();}
        if(!window.Safe())supervisor.Session(false);
        if(window.observation.close)supervisor.Close();
        const bool notification=postureMessages!=window.observation.postureMessages;
        postureMessages=window.observation.postureMessages;
        if(notification)CoreSupervisorTrace(L"posture-change",static_cast<DWORD>(window.observation.posture));
        DesktopGate sessionDesktop;
        const bool sessionReady=!window.observation.sessionPaused&&SessionUnlocked()&&sessionDesktop.CanInteract()&&DesktopGate::ProcessReleaseConfirmed();
        if(sessionReady!=lastSessionReady){CoreSupervisorTrace(sessionReady?L"session-ready":L"session-not-ready");lastSessionReady=sessionReady;}
        if(sessionReady)supervisor.Posture(retryGate.Observe(window.observation.posture),notification);
        else if(supervisor.Phase()==FeaturePhase::Dormant)supervisor.Posture(DevicePosture::Unknown,true);
        return HIWORD(GetQueueStatus(QS_ALLINPUT))==0;
    };
    // Production uses detached transfer only. The legacy supervision
    // callbacks must never activate a long-lived child on this route.
    auto launch=[](RestrictedChild&){return false;};
    auto verify=[](const RestrictedChild&){return false;};
    for(;;){
        if(!supervisor.Step(INFINITE,pump,launch,verify,fallbackWake.h))return ProbeResult::Unconfirmed;
        if(window.observation.wakeRequested&&!supervisor.HasChild())return wakeResult();
        if(supervisor.DetachedStartRequested()){
            DesktopGate desktop;
            if(DeferTabletHandoff(!window.observation.sessionPaused&&SessionUnlocked()&&desktop.CanInteract(),ReadDevicePosture())){
                if(!supervisor.CancelDetachedStart())return ProbeResult::Unconfirmed;
                // Re-sample even if the OEM posture notification is delayed.
                const bool interactive=!window.observation.sessionPaused&&SessionUnlocked()&&desktop.CanInteract();
                window.observation.posture=ReadDevicePosture();
                supervisor.Posture(interactive?retryGate.Observe(window.observation.posture):DevicePosture::Unknown,true);
                CoreSupervisorTrace(L"feature-start-deferred",static_cast<DWORD>(window.observation.posture));
                continue;
            }
            if(!DesktopGate::ProcessReleaseConfirmed()||!window.Safe()||
                watch.Refresh()!=CoreTabletSetting::Enabled||watch.Changed())return ProbeResult::Unconfirmed;
            CoreSupervisorTrace(L"feature-start-requested",static_cast<DWORD>(ReadDevicePosture()));
            return switchTo(observedLaptop?ProbeResult::SwitchToTabletResident:ProbeResult::SwitchToColdTabletResident);
        }
        if(supervisor.ExplicitExitRequested())window.observation.close=window.observation.explicitStop=true;
        window.observation.controlStatus=CoreStatus(supervisor.Phase(),window.observation.close);
        // A stable mode-off setting requests a terminal stop, not automatic
        // replacement with the ordinary resident. Require a new activation.
        if(supervisor.ModeExitRequested()){window.observation.close=true;supervisor.Close();}
        // Do not replace or forcibly kill a child with unconfirmed release.
        // On fault keep the single-instance guard until the child really exits.
        if(!supervisor.HasChild()){
            if(dormantWriteFault||!DesktopGate::ProcessReleaseConfirmed())return ProbeResult::Unconfirmed;
            if(supervisor.Phase()==FeaturePhase::Blocked||supervisor.WatchFault())return ProbeResult::Unconfirmed;
            if(!window.Safe()){
                if((supervisor.ModeExitRequested()||dormantModeChanged)&&!window.observation.explicitStop&&!window.observation.unsafe&&SessionUnlocked()&&
                    watch.Refresh()==CoreTabletSetting::Disabled&&!watch.Changed())return switchTo(dormantModeChanged?ProbeResult::SwitchToResidentSettings:ProbeResult::SwitchToResident);
                return ProbeResult::Clean;
            }
        }
    }
}
// The previous supervisor and child, writer, guards and protected-image
// handles have left scope. Verify the fixed pair again before one handoff.
int LaunchResidentAfterModeExit(bool openSettings=false,bool tabletResident=false,bool manualWake=false,bool coldTabletStart=false,bool urlWake=false){
    const auto handoffStarted=GetTickCount64();
    CoreSupervisorTrace(L"resident-handoff-begin",tabletResident?1u:0u);
    if(CoreFallbackHostRequested())return 0;
    const bool automaticTablet=tabletResident&&!manualWake;
    auto tabletDeferred=[&]{
        DesktopGate desktop;
        return automaticTablet&&DeferTabletHandoff(SessionUnlocked()&&desktop.CanInteract(),ReadDevicePosture());
    };
    if(tabletDeferred())return int(ProbeResult::ResumeTabletObserver);
    // No windowless indefinite polling after the old observer was retired.
    // Reconstruct its message-pumping standby on a temporary desktop loss.
    if(!automaticTablet){
        DesktopGate desktop;
        if(!SessionUnlocked()||!desktop.CanInteract())return int(ProbeResult::ResumeTabletObserver);
    }
    if(!OriginalHostRuntimeEnabled()||!DesktopGate::ProcessReleaseConfirmed())return 4;
    const auto pin=LoadSupervisorSignerPin();
    if(!OriginalHostRuntimeEnabled()||!pin||!SupervisorRoleToken(GetCurrentProcess(),SupervisorRole::Core))return 4;
    const auto self=SupervisorImagePath(GetCurrentProcess());const auto slash=self.find_last_of(L'\\');
    if(slash==self.npos)return 4;
    const auto target=self.substr(0,slash)+L"\\"+std::wstring(SupervisorHostImage(SupervisorHostKind::OriginalHost));
    if(!SupervisorPairPaths(self,target,SupervisorHostKind::OriginalHost))return 4;
    SupervisorTrustedImage own(self),image(target);
    if(!own.Verify(self,GetCurrentProcess(),pin)||!image.Verify(target,GetCurrentProcess(),pin))return 4;
    PWSTR local{};if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))return 4;
    std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> path(local,CoTaskMemFree);
    const auto base=std::filesystem::path(local);
    touchtoys::input::DesktopGate desktop;
    // Explicit tray/app requests retain a usable UI if the verified resident
    // cannot start. This route never takes input ownership or wakes Core again.
    auto showSettingsOnly=[&]{
        if(!openSettings||!SessionUnlocked()||!desktop.CanInteract())return;
        PROCESS_INFORMATION pi{};
        if(RestrictedChild::StartVerifiedHostNoInherit(target,L"--settings-only",pi)){
            TabletTrustHandle process(pi.hProcess),thread(pi.hThread);
            CoreSupervisorTrace(L"settings-only-opened",pi.dwProcessId);
        }else CoreSupervisorTrace(L"settings-only-create-failed",GetLastError());
    };
    const auto expectedSetting=ReadCoreTabletSetting(base/L"TouchAssistant"/L"settings.json");
    if(tabletDeferred()||(automaticTablet&&expectedSetting==CoreTabletSetting::Disabled))
        return int(ProbeResult::ResumeTabletObserver);
    if(!SessionUnlocked()||!desktop.CanInteract())return int(ProbeResult::ResumeTabletObserver);
    if(expectedSetting!=CoreTabletSetting::Enabled&&expectedSetting!=CoreTabletSetting::Disabled){
        showSettingsOnly();
        return int(ProbeResult::ResumeTabletObserverAfterFailure);
    }
    if(!manualWake&&expectedSetting!=(tabletResident?CoreTabletSetting::Enabled:CoreTabletSetting::Disabled))
        return int(ProbeResult::ResumeTabletObserver);
    if(automaticTablet&&ReadDevicePosture()!=DevicePosture::Slate)return int(ProbeResult::ResumeTabletObserver);
    std::wstring arguments;
    if(urlWake)arguments=L"--url-wake";else if(manualWake)arguments=L"--manual-wake";
    else if(tabletResident)arguments=coldTabletStart?L"--cold-core-start":L"--entered-tablet-mode";
    if(openSettings){if(!arguments.empty())arguments+=L" ";arguments+=L"--settings";}
    // Reserve the Core guard during bootstrap. The successor obtains no
    // feature ownership until this exact process terminates with a clean ACK.
    TabletTrustHandle guard(std::exchange(detachedCoreGuard.h,nullptr));
    if(!guard)return 4;
    ManualTestGuard conflicts;
    if(!conflicts.Acquire(std::span<const wchar_t* const>(ManualConflicts).first(4)))return 4;
    auto resumeObserver=[&](bool exhausted){
        if(CoreFallbackHostRequested())return 0;
        detachedCoreGuard.h=std::exchange(guard.h,nullptr);
        CoreSupervisorTrace(exhausted?L"resident-handoff-exhausted":L"resident-handoff-deferred");
        return int(exhausted?ProbeResult::ResumeTabletObserverAfterFailure:ProbeResult::ResumeTabletObserver);
    };
    auto deferred=[&]{
        const auto setting=ReadCoreTabletSetting(base/L"TouchAssistant"/L"settings.json");
        if(automaticTablet)return tabletDeferred()||setting==CoreTabletSetting::Disabled;
        // A lock or a valid configuration change cancels this particular
        // explicit request. Restore standby after confirmed child exit.
        return !SessionUnlocked()||!desktop.CanInteract()||
            (setting!=expectedSetting&&(setting==CoreTabletSetting::Enabled||setting==CoreTabletSetting::Disabled));
    };
    const unsigned attempts=ResidentHandoffAttempts(automaticTablet);
    bool accepted=false;
    for(unsigned attempt=0;attempt<attempts;++attempt){
        if(CoreFallbackHostRequested())return 0;
        if(deferred())return resumeObserver(false);
        if(!SessionUnlocked()||!desktop.CanInteract()||!DesktopGate::ProcessReleaseConfirmed()||
            ReadCoreTabletSetting(base/L"TouchAssistant"/L"settings.json")!=expectedSetting)return 4;
        RestrictedChild child;
        auto stopAndWait=[&]{
            return !child.Process()||WaitForSingleObject(child.Process(),0)==WAIT_OBJECT_0||
                (child.RequestStop()&&WaitForSingleObject(child.Process(),SupervisorTiming::HostHandoffCancellationMs)==WAIT_OBJECT_0);
        };
        bool retryable=false;
        if(!child.Start(target,DetachedOriginalHostFlag,arguments,GetCurrentProcess(),nullptr,false,true)){
            CoreSupervisorTrace(L"resident-create-failed",GetLastError());
            if(!stopAndWait())return 4;
            retryable=true;
        }else{
            CoreSupervisorTrace(L"resident-process-created",GetProcessId(child.Process()));
            HANDLE waits[]{child.Process(),child.ReadyEvent()};
            const auto readyWait=WaitForMultipleObjects(2,waits,FALSE,SupervisorTiming::HostHandoffReadyMs);
            if(readyWait==WAIT_OBJECT_0+1)CoreSupervisorTrace(L"resident-ready-signaled",static_cast<DWORD>(GetTickCount64()-handoffStarted));
            if(deferred()||CoreFallbackHostRequested()){
                if(!stopAndWait())return 4;
                return resumeObserver(false);
            }
            if(readyWait!=WAIT_OBJECT_0+1||WaitForSingleObject(child.Process(),0)!=WAIT_TIMEOUT){
                CoreSupervisorTrace(L"resident-ready-failed",readyWait);
                DWORD exitCode{};
                if(readyWait==WAIT_OBJECT_0&&GetExitCodeProcess(child.Process(),&exitCode))
                    CoreSupervisorTrace(L"resident-child-exit-code",exitCode);
                if(!stopAndWait())return 4;
                retryable=true;
            }else{
                // Trust, ownership, configuration and ACK failures are not
                // transient launch failures. Never retry across uncertain admission.
                if(!SameOwnerUserSession(child.Process())||
                    !SupervisorRoleContext(child.Process(),SupervisorRole::Core,SupervisorRole::Host)||
                    !touchtoys::input::TabletPathEqual(SupervisorImagePath(child.Process()),target)||
                    !child.ReleaseBootstrapHandles()||!SessionUnlocked()||!desktop.CanInteract()||
                    !DesktopGate::ProcessReleaseConfirmed()||
                    ReadCoreTabletSetting(base/L"TouchAssistant"/L"settings.json")!=expectedSetting||
                    (automaticTablet&&ReadDevicePosture()!=DevicePosture::Slate)){
                    if(!stopAndWait())return 4;
                    if(deferred())return resumeObserver(false);
                    return 4;
                }
                if(CoreFallbackHostRequested()||deferred()){
                    if(!stopAndWait())return 4;
                    return resumeObserver(false);
                }
                if(!child.AcknowledgeParentExit()){CoreSupervisorTrace(L"resident-parent-ack-failed",GetLastError());return 4;}
                accepted=true;break;
            }
        }
        if(!retryable)return 4;
        // Only explicit requests may retry; automatic attempts are single-shot.
        if(deferred())return resumeObserver(false);
        if(attempt+1<attempts){CoreSupervisorTrace(L"resident-handoff-retry",attempt+1);Sleep(SupervisorTiming::HostHandoffRetryMs);}
    }
    if(!accepted){
        // The detached successor never received ACK and has actually exited.
        // Reuse the existing ordinary signed Host fallback route: retain the
        // Core reservation, release the ordinary instance slot, and wait for
        // the Host's existing fallback signal. No bypass of Host admission.
        if(deferred())return resumeObserver(false);
        if(CoreFallbackHostRequested())return 0;
        if(!SessionUnlocked()||!desktop.CanInteract()||!DesktopGate::ProcessReleaseConfirmed()||
            ReadCoreTabletSetting(base/L"TouchAssistant"/L"settings.json")!=expectedSetting)return 4;
        if(urlWake||!CanUseOrdinaryResidentFallback(automaticTablet,manualWake,expectedSetting==CoreTabletSetting::Enabled)){
            CoreSupervisorTrace(automaticTablet?L"resident-auto-wake-no-fallback":L"resident-manual-wake-exhausted");
            showSettingsOnly();
            return resumeObserver(true);
        }
        TabletTrustHandle fallback(CreateEventW(nullptr,TRUE,FALSE,CoreFallbackHostEventName));
        if(fallback&&conflicts.ReleaseSlot(0)){
            PROCESS_INFORMATION pi{};
            if(RestrictedChild::StartVerifiedHostNoInherit(target,openSettings?L"--settings":L"",pi)){
                TabletTrustHandle process(pi.hProcess),thread(pi.hThread);
                CoreSupervisorTrace(L"resident-ordinary-fallback-created",pi.dwProcessId);
                HANDLE waits[]{fallback.h,process.h};
                const auto result=WaitForMultipleObjects(2,waits,FALSE,SupervisorTiming::HostFallbackApprovalMs);
                if(CoreFallbackSignalSet(fallback.h))return 0;
                CoreSupervisorTrace(L"resident-ordinary-fallback-unconfirmed",result);
                // The verified Host is still opening or already showing its
                // own Settings window. Never create a duplicate alongside it.
                if(WaitForSingleObject(process.h,0)!=WAIT_OBJECT_0)return resumeObserver(true);
            }else CoreSupervisorTrace(L"resident-ordinary-fallback-create-failed",GetLastError());
        }
        // Detach candidate and any ordinary fallback are gone. For an
        // explicit wake only, offer Settings without replacing the Core.
        showSettingsOnly();
        return resumeObserver(true);
    }
    // Keep reservation handle until actual OS teardown, not just function return.
    guard.h=nullptr;
    CoreSupervisorTrace(L"resident-handoff-accepted",static_cast<DWORD>(GetTickCount64()-handoffStarted));
    return 0;
}
int FinishCoreRun(ProbeResult result){
    for(;;){
        bool openSettings=false,tabletResident=false,manualWake=false,coldTabletStart=false,urlWake=false;
        switch(result){
        case ProbeResult::SwitchToResident:break;
        case ProbeResult::SwitchToResidentSettings:openSettings=true;break;
        case ProbeResult::SwitchToTabletResident:tabletResident=true;break;
        case ProbeResult::SwitchToColdTabletResident:tabletResident=coldTabletStart=true;break;
        case ProbeResult::SwitchToManualResident:manualWake=true;break; case ProbeResult::SwitchToUrlResident:manualWake=urlWake=true;break;
        case ProbeResult::SwitchToManualResidentSettings:manualWake=openSettings=true;break;
        default:return int(result);
        }
        const auto handoff=LaunchResidentAfterModeExit(openSettings,tabletResident,manualWake,coldTabletStart,urlWake);
        if(handoff!=int(ProbeResult::ResumeTabletObserver)&&handoff!=int(ProbeResult::ResumeTabletObserverAfterFailure))return handoff;
        const bool exhausted=handoff==int(ProbeResult::ResumeTabletObserverAfterFailure);
        // An explicit request must not immediately reissue itself on observer
        // reconstruction, including when tablet-only mode is disabled.
        // Reuse the existing manual standby loop (tray wake, posture/config
        // changes). Automatic tablet transfers retain the Slate retry gate.
        CoreSupervisorTrace(tabletResident?L"resident-observer-resume":L"resident-manual-standby-resume");
        result=SuperviseTablet(nullptr,!tabletResident,true,tabletResident&&exhausted);
    }
}
int ManualCoreActivation(){
    if(CoreFallbackHostRequested())return 0;
    // This launcher only requests a handoff from the current signed host.
    // The real successor gets a fresh private generation from that host.
    if(!OriginalHostRuntimeEnabled()||!SupervisorRoleToken(GetCurrentProcess(),SupervisorRole::Core)||!SessionUnlocked())return 2;
    DesktopGate desktop;
    const auto pin=LoadSupervisorSignerPin();
    const auto self=SupervisorImagePath(GetCurrentProcess());const auto slash=self.find_last_of(L'\\');
    if(!pin||slash==self.npos||!desktop.CanInteract())return 2;
    const auto host=self.substr(0,slash)+L"\\"+std::wstring(SupervisorHostImage(SupervisorHostKind::OriginalHost));
    if(!SupervisorPairPaths(self,host,SupervisorHostKind::OriginalHost))return 2;
    SupervisorTrustedImage own(self),image(host);
    if(!own.Verify(self,GetCurrentProcess(),pin)||!image.Verify(host,GetCurrentProcess(),pin))return 2;
    if(FindWindowW(L"TouchAssistant.Tray",L"TouchToys Tray")){
        // The signed host relay preserves UIPI: do not open a message filter.
        PROCESS_INFORMATION pi{};
        if(!RestrictedChild::StartVerifiedHostNoInherit(host,L"--manual-core-standby",pi))return 4;
        TabletTrustHandle child(pi.hProcess),thread(pi.hThread);
        DWORD code{};return WaitForSingleObject(child.h,SupervisorTiming::ManualCoreLauncherReplyMs)==WAIT_OBJECT_0&&GetExitCodeProcess(child.h,&code)&&code==0?0:4;
    }
    TabletTrustHandle core(OpenMutexW(SYNCHRONIZE,FALSE,L"Local\\TouchToys.Core.Supervisor.v1"));
    if(core)return RequestCoreControl(self,CoreControlCommand::Status,SupervisorRole::Core,SupervisorRole::Core)==CoreControlStatus::Dormant?0:4;
    if(GetLastError()!=ERROR_FILE_NOT_FOUND)return 4;
    return FinishCoreRun(SuperviseTablet(nullptr,true));
}
#if TOUCHTOYS_SUPERVISOR_ISOLATED_ACCEPTANCE
// Real original-host IPC acceptance, deliberately non-input and non-posture.
int IsolatedOriginalLifecycle(bool ownerLoss=false){
    using namespace touchtoys::input;
    if(!IsIsolatedSupervisorPackage(GetCurrentProcess())||SupervisorUIAccess(GetCurrentProcess()))return 2;
    const auto pin=LoadSupervisorSignerPin();
    const auto self=SupervisorImagePath(GetCurrentProcess());const auto slash=self.find_last_of(L'\\');
    if(!pin||slash==self.npos)return 2;
    const auto target=self.substr(0,slash)+L"\\TouchToys.exe";
    if(!SupervisorPairPaths(self,target,SupervisorHostKind::OriginalHost))return 2;
    SupervisorTrustedImage core(self),host(target);
    if(!core.Verify(self,GetCurrentProcess(),pin)||!host.Verify(target,GetCurrentProcess(),pin))return 2;
    // Independent generations, no force kill and no successor on missing ACK.
    for(unsigned i=0;i<3;++i){
        RestrictedChild child;
        if(!child.Start(target,TrustedOriginalHostFlag,{},GetCurrentProcess(),nullptr,true))return 3;
        // Distinct acceptance-only result codes identify the failing security
        // or lifecycle phase without logging handles or production settings.
        const bool packageOk=IsIsolatedSupervisorPackage(child.Process());
        const bool tokenOk=SameOwnerUserSession(child.Process())&&SupervisorSameTokenContext(child.Process())&&!SupervisorUIAccess(child.Process());
        const bool pathOk=TabletPathEqual(SupervisorImagePath(child.Process()),target);
        HANDLE ready[]{child.Process(),child.ReadyEvent()};
        const auto readiness=WaitForMultipleObjects(2,ready,FALSE,15000);
        HANDLE intent[]{child.Process(),child.ExitRequestEvent()};
        const auto request=readiness==WAIT_OBJECT_0+1?WaitForMultipleObjects(2,intent,FALSE,5000):WAIT_FAILED;
        // Deliberately model owner disappearance only in the isolated test.
        // No forced child termination, no Stop or Clean signal can be issued.
        if(ownerLoss&&packageOk&&tokenOk&&pathOk&&readiness==WAIT_OBJECT_0+1&&request==WAIT_OBJECT_0+1)ExitProcess(0);
        if(!child.RequestStop()||WaitForSingleObject(child.Process(),10000)!=WAIT_OBJECT_0)return 4;
        bool clean{};DWORD code{};
        if(!child.Reap(clean,&code))return 4;
        if(!packageOk)return 10;
        if(!tokenOk)return 11;
        if(!pathOk)return 12;
        if(readiness!=WAIT_OBJECT_0+1)return 13;
        if(request!=WAIT_OBJECT_0+1)return 14;
        if(!clean)return 15;
    }
    return 0;
}
#endif
int Run(){
    // Match the full host tray icon to the physical system DPI before creating any HWND.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // Safe DLL search for runtime loads; never request elevation.
    if(!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_APPLICATION_DIR))return 3;
    int argc{};auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv)return 2;
    struct Free{LPWSTR* p;~Free(){LocalFree(p);}} free{argv};
#if TOUCHTOYS_SUPERVISOR_ISOLATED_ACCEPTANCE
    if(argc==2&&std::wstring_view(argv[1])==L"--acceptance-original-lifecycle")return IsolatedOriginalLifecycle();
    if(argc==2&&std::wstring_view(argv[1])==L"--acceptance-original-owner-loss")return IsolatedOriginalLifecycle(true);
#endif
    if(argc==2&&std::wstring_view(argv[1])==L"--trusted-probe")return int(TrustedProbe());
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE
    if(argc==4&&(std::wstring_view(argv[1])==ResidentHandoffFlag||std::wstring_view(argv[1])==ManualResidentHandoffFlag)&&
        std::wstring_view(argv[2])==FormalBrokerHandoffFlag){
        LifecycleHandles handoff{};
        if(!ReadFormalCoreHandoff(argv[3],handoff))return 2;
        return FinishCoreRun(SuperviseTablet(&handoff,std::wstring_view(argv[1])==ManualResidentHandoffFlag));
    }
#endif
    if(argc==10&&(std::wstring_view(argv[1])==ResidentHandoffFlag||std::wstring_view(argv[1])==ManualResidentHandoffFlag)&&std::wstring_view(argv[2])==ChildHandleTransportFlag){
        const std::array<std::wstring_view,7> args{argv[3],argv[4],argv[5],argv[6],argv[7],argv[8],argv[9]};
        ChildHandleTransport transport;
        if(!DuplicateChildTransport(args,transport))return 2;
        const auto result=SuperviseTablet(&transport.lifecycle,std::wstring_view(argv[1])==ManualResidentHandoffFlag);
        return FinishCoreRun(result);
    }    if(argc==6&&(std::wstring_view(argv[1])==ResidentHandoffFlag||std::wstring_view(argv[1])==ManualResidentHandoffFlag)){
        const std::array<std::wstring_view,4> args{argv[2],argv[3],argv[4],argv[5]};
        const auto handoff=ParseLifecycle(args);
        const auto result=SuperviseTablet(&handoff,std::wstring_view(argv[1])==ManualResidentHandoffFlag);
        return FinishCoreRun(result);
    }
    if(argc==2&&(std::wstring_view(argv[1])==RecoverTabletCoreFlag||std::wstring_view(argv[1])==RecoverManualCoreFlag)){
        recoveredCoreProcess=true;
        CoreSupervisorTrace(L"core-wer-restart-requested");
        return FinishCoreRun(SuperviseTablet(nullptr,std::wstring_view(argv[1])==RecoverManualCoreFlag));
    }
    if(argc==2&&std::wstring_view(argv[1])==TabletSupervisorFlag){
        const auto result=SuperviseTablet();
        return FinishCoreRun(result);
    }
    if(argc==3&&(std::wstring_view(argv[1])==L"--observe"||std::wstring_view(argv[1])==L"--observe-config")){
        std::wstring_view value=argv[2];unsigned seconds{};
        for(auto c:value){if(c<L'0'||c>L'9'||seconds>60)return 2;seconds=seconds*10+unsigned(c-L'0');}
        if(seconds>=1&&seconds<=60)return Observe(seconds,std::wstring_view(argv[1])==L"--observe-config");
    }
    if(argc==1||(argc==2&&std::wstring_view(argv[1])==L"--standby"))return ManualCoreActivation();
    // Unknown and mixed options remain inert.
    return 2;
}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    try{return Run();}catch(...){return 4;}
}