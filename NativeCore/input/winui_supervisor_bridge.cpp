#include "../app/supervisor_trust.h"
#include "../app/device_posture.h"
#include "../app/default_activation.h"
#include "../app/core_control_client.h"
#include "../app/supervisor_pending_exit.h"
#include "../app/restricted_child.h"
#include "../app/exclusive_resident_transfer.h"
#include "../app/resident_release_readback.h"
#include "../app/pending_exit_recovery.h"
#include <mutex>
#include "desktop_gate.h"
#include <shlobj.h>
#include <memory>
#include <cwchar>
namespace {
using namespace touchtoys::app;
using touchtoys::app::SupervisorTrustedImage;
// Hold both protected image file handles through process teardown.
struct VerifiedPair {
    SupervisorTrustedImage core,host;
    VerifiedPair(const std::wstring& a,const std::wstring& b):core(a),host(b){}
};
std::unique_ptr<VerifiedPair> verified;
std::unique_ptr<VerifiedPair> detachedVerified;
std::unique_ptr<ExclusiveResidentTransfer> detachedAdmission;
std::mutex handoffGate;
std::unique_ptr<RestrictedChild> residentHandoff;
std::unique_ptr<VerifiedPair> handoffPair;
// Do not create a mutex just to inspect presence. Access failure is not absence.
enum class GuardPresence{Absent,Present,Unknown};
GuardPresence ProbeGuard(const wchar_t* name)noexcept{
    touchtoys::input::TabletTrustHandle guard(OpenMutexW(SYNCHRONIZE,FALSE,name));
    if(guard)return GuardPresence::Present;
    return GetLastError()==ERROR_FILE_NOT_FOUND?GuardPresence::Absent:GuardPresence::Unknown;
}
void SupervisorTestTrace(const wchar_t* stage,DWORD error=0)noexcept{
#if TOUCHTOYS_SUPERVISOR_FUNCTIONAL_TEST || TOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE
    try{
        wchar_t local[32768]{};const DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,_countof(local));if(!n||n>=_countof(local))return;
        std::wstring path(local);path+=L"\\TouchAssistant\\diagnostics\\supervisor-route.log";
        HANDLE file=CreateFileW(path.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE)return;
        std::wstring line=std::to_wstring(GetTickCount64());line+=L" ";line+=stage;line+=L" error=";line+=std::to_wstring(error);line+=L"\r\n";
        DWORD written{};WriteFile(file,line.data(),DWORD(line.size()*sizeof(wchar_t)),&written,nullptr);CloseHandle(file);
    }catch(...){}
#else
    (void)stage;(void)error;
#endif
}
CoreControlStatus WaitForCoreReady(const std::wstring& core,HANDLE process=nullptr)noexcept{
    const auto deadline=GetTickCount64()+SupervisorTiming::CoreStatusReadyMs;
    CoreControlStatus last=CoreControlStatus::Unavailable;
    CoreControlStatus readyCandidate=CoreControlStatus::Unavailable;
    unsigned readySamples{};
    for(;;){
        if(process){
            const auto processState=WaitForSingleObject(process,0);
            if(processState==WAIT_OBJECT_0){
                DWORD code{};
                if(!GetExitCodeProcess(process,&code))SupervisorTestTrace(L"core-exit-code-query-failed",GetLastError());
                else SupervisorTestTrace(L"core-exited-before-ready",code);
                return CoreControlStatus::Unavailable;
            }
            if(processState==WAIT_FAILED){
                SupervisorTestTrace(L"core-process-wait-failed",GetLastError());
                return CoreControlStatus::Unavailable;
            }
        }else if(ProbeGuard(L"Local\\TouchToys.Core.Supervisor.v1")==GuardPresence::Absent){
            SupervisorTestTrace(L"core-existing-exited");
            return CoreControlStatus::Unavailable;
        }
        last=RequestCoreControl(core,CoreControlCommand::Status,SupervisorRole::Host,SupervisorRole::Core);
        if(CoreStartupReady(last)){
            if(last==readyCandidate)++readySamples;
            else{readyCandidate=last;readySamples=1;}
            // Require two stable responses so a just-created message window's
            // initial Dormant value cannot mask a subsequent Starting state.
            if(readySamples>=SupervisorTiming::CoreStatusStableSamples){
                SupervisorTestTrace(L"core-ready",static_cast<DWORD>(last));
                return last;
            }
        }else{
            readyCandidate=CoreControlStatus::Unavailable;
            readySamples=0;
        }
        if(CoreStartupTerminal(last)){
            SupervisorTestTrace(L"core-startup-terminal",static_cast<DWORD>(last));
            return last;
        }
        if(GetTickCount64()>=deadline){
            SupervisorTestTrace(L"core-ready-timeout",static_cast<DWORD>(last));
            return last;
        }
        if(process){
            const auto wait=WaitForSingleObject(process,SupervisorTiming::CoreStatusRetryMs);
            if(wait==WAIT_FAILED){
                SupervisorTestTrace(L"core-process-wait-failed",GetLastError());
                return CoreControlStatus::Unavailable;
            }
        }else Sleep(SupervisorTiming::CoreStatusRetryMs);
    }
}
DefaultRoute ReadStartupSettingsRoute() {
    PWSTR local{};
    if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local))){
        SupervisorTestTrace(L"localappdata");return DefaultRoute::Reject;
    }
    std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> path(local,CoTaskMemFree);
    return ReadDefaultRoute(std::filesystem::path(local)/L"TouchAssistant"/L"settings.json",true,true);
}
OriginalActivationResult RouteOriginalActivation(int wake=0,bool boot=false,bool canPause=false){
    SupervisorTestTrace(L"route.start");
    const auto detached=ProbeGuard(L"Local\\TouchToys.DetachedResidentAdmission.v1");
    const auto supervisor=ProbeGuard(L"Local\\TouchToys.Core.Supervisor.v1");
    const auto resident=ProbeGuard(L"Local\\TouchAssistant.3B00E537");
    const auto untrustedFallback=ResolveUntrustedStartupRoute(
        detached==GuardPresence::Absent?ActivationGuardPresence::Absent:detached==GuardPresence::Present?ActivationGuardPresence::Present:ActivationGuardPresence::Unknown,
        supervisor==GuardPresence::Absent?ActivationGuardPresence::Absent:supervisor==GuardPresence::Present?ActivationGuardPresence::Present:ActivationGuardPresence::Unknown,
        resident==GuardPresence::Absent?ActivationGuardPresence::Absent:resident==GuardPresence::Present?ActivationGuardPresence::Present:ActivationGuardPresence::Unknown);
    if(!OriginalHostRuntimeEnabled()){SupervisorTestTrace(L"runtime-disabled");return wake==3?OriginalActivationResult::Rejected:untrustedFallback;}
    if(wake==3){
        if(detached!=GuardPresence::Absent||supervisor!=GuardPresence::Absent||resident!=GuardPresence::Present)
            return OriginalActivationResult::Rejected;
    }else if(resident==GuardPresence::Present){
        SupervisorTestTrace(L"resident-present");return OriginalActivationResult::ExistingResident;
    }
    const bool coreCoordinationUnknown=wake!=3&&(detached!=GuardPresence::Absent||supervisor==GuardPresence::Unknown||resident==GuardPresence::Unknown);
    const auto process=GetCurrentProcess();
    const auto pin=LoadSupervisorSignerPin();
    const auto host=SupervisorImagePath(process);const auto slash=host.find_last_of(L'\\');
    const bool unlocked=SessionUnlocked(),hostToken=SupervisorRoleToken(process,SupervisorRole::Host);
    std::unique_ptr<touchtoys::input::DesktopGate> desktop;
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE
    if(boot&&wake==0&&pin&&slash!=host.npos&&detached==GuardPresence::Absent&&
       supervisor==GuardPresence::Absent&&resident==GuardPresence::Absent&&ReadStartupSettingsRoute()==DefaultRoute::TabletCore){
        if(unlocked)desktop=std::make_unique<touchtoys::input::DesktopGate>();
        const bool inputDesktopReady=desktop&&desktop->CanInteract();
        const auto bootPlan=SelectFormalBootAdmission(true,true,inputDesktopReady,canPause,true);
        if(bootPlan==BootAdmission::WaitForDesktop){
            SupervisorTestTrace(unlocked?L"boot-wait-input-desktop":L"boot-wait-session");
            return OriginalActivationResult::StartupWait;
        }
    }
#else
    (void)boot;(void)canPause;
#endif
    if(!pin||!hostToken||!unlocked||slash==host.npos){
        const DWORD reason=(!pin?1u:0u)|(!hostToken?2u:0u)|(!unlocked?4u:0u)|(slash==host.npos?8u:0u);
        SupervisorTestTrace(L"host-trust-unavailable",reason);
        if(wake==3||supervisor==GuardPresence::Present)return OriginalActivationResult::RecoveryOnly;
        return untrustedFallback;
    }
    SupervisorTrustedImage hostImage(host);
    if(!hostImage.Verify(host,process,pin)){
        SupervisorTestTrace(L"host-image-untrusted");
        return wake==3?OriginalActivationResult::RecoveryOnly:untrustedFallback;
    }
    const auto core=host.substr(0,slash)+L"\\"+std::wstring(CoreImageName);
    std::unique_ptr<VerifiedPair> pair;
    if(!SupervisorPairPaths(core,host,SupervisorHostKind::OriginalHost)){
        SupervisorTestTrace(L"core-pair-unavailable");
        return wake==3?OriginalActivationResult::RecoveryOnly:OriginalActivationResult::FallbackResidentApproved;
    }
    pair=std::make_unique<VerifiedPair>(core,host);
    if(!pair->core.Verify(core,process,pin)||!pair->host.Verify(host,process,pin)){
        SupervisorTestTrace(L"core-image-untrusted");
        return wake==3?OriginalActivationResult::RecoveryOnly:OriginalActivationResult::FallbackResidentApproved;
    }
    if(!desktop)desktop=std::make_unique<touchtoys::input::DesktopGate>();
    if(!desktop->CanInteract()){
        SupervisorTestTrace(L"core-desktop-unavailable",GetLastError());
        return wake==3?OriginalActivationResult::RecoveryOnly:OriginalActivationResult::FallbackResidentApproved;
    }
    if(coreCoordinationUnknown){SupervisorTestTrace(L"core-coordination-degraded");return OriginalActivationResult::FallbackResidentApproved;}
    if(wake==3){
        if(!SupervisorRoleToken(process,SupervisorRole::Host)||
           ProbeGuard(L"Local\\TouchToys.Core.Supervisor.v1")!=GuardPresence::Absent||
           ProbeGuard(L"Local\\TouchAssistant.3B00E537")!=GuardPresence::Present)return OriginalActivationResult::RecoveryOnly;
        auto tray=FindWindowW(L"TouchAssistant.Tray",L"TouchToys Tray");
        return tray&&RequestCoreControl(host,CoreControlCommand::RequestStandby,SupervisorRole::Host,SupervisorRole::Host,tray)==CoreControlStatus::ExitRequested?
            OriginalActivationResult::LaunchRequested:OriginalActivationResult::RecoveryOnly;
    }
    if(supervisor==GuardPresence::Present){
        SupervisorTestTrace(L"supervisor-present");
        auto status=RequestCoreControl(core,CoreControlCommand::Status,SupervisorRole::Host,SupervisorRole::Core);
        if(status==CoreControlStatus::Starting||status==CoreControlStatus::Unavailable){
            SupervisorTestTrace(L"core-existing-startup-wait",static_cast<DWORD>(status));
            status=WaitForCoreReady(core);
        }
        if(status==CoreControlStatus::Active&&resident!=GuardPresence::Present){
            SupervisorTestTrace(L"core-active-without-host");
            return OriginalActivationResult::FallbackResidentApproved;
        }
        if(ShouldWakeDormantCore(wake,true)&&status==CoreControlStatus::Dormant){
            const auto request=wake==4?CoreControlCommand::WakeResidentUrl:CoreControlCommand::WakeResidentSettings;
            if(RequestCoreControl(core,request,SupervisorRole::Host,SupervisorRole::Core)==CoreControlStatus::ExitRequested)
                return OriginalActivationResult::LaunchRequested;
            SupervisorTestTrace(L"core-wake-request-failed",static_cast<DWORD>(status));
            return OriginalActivationResult::FallbackResidentApproved;
        }
        return ExistingCoreRoute(status);
    }
    const auto route=ReadStartupSettingsRoute();
    if(route==DefaultRoute::Resident)return OriginalActivationResult::ResidentApproved;
    if(route!=DefaultRoute::TabletCore){
        SupervisorTestTrace(L"settings-route-unavailable");return OriginalActivationResult::FallbackResidentApproved;
    }
    if(!SessionUnlocked()||!desktop->CanInteract()){
        SupervisorTestTrace(L"core-desktop-unavailable",GetLastError());
        return ResolveTabletCoreLaunchResult(false);
    }
    if(ProbeGuard(L"Local\\TouchToys.DetachedResidentAdmission.v1")!=GuardPresence::Absent||
       ProbeGuard(L"Local\\TouchToys.Core.Supervisor.v1")!=GuardPresence::Absent||
       ProbeGuard(L"Local\\TouchAssistant.3B00E537")!=GuardPresence::Absent){
        SupervisorTestTrace(L"guard-race");return OriginalActivationResult::FallbackResidentApproved;
    }
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE
    // A stale restore ledger on a cold start must be recovered in this Host,
    // not by spawning the transient Core -> Host chain. This selection occurs
    // only after the signed-role, interactive desktop and anti-race checks.
    PWSTR recoveryLocal{};
    if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&recoveryLocal))){
        std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> recoveryPath(recoveryLocal,CoTaskMemFree);
        if(NeedsFeatureAdmissionRecovery(std::filesystem::path(recoveryLocal))){
            const bool absent=ProbeGuard(L"Local\\TouchToys.DetachedResidentAdmission.v1")==GuardPresence::Absent&&
                ProbeGuard(L"Local\\TouchToys.Core.Supervisor.v1")==GuardPresence::Absent&&
                ProbeGuard(L"Local\\TouchAssistant.3B00E537")==GuardPresence::Absent;
            const auto recovery=SelectColdRecoveryRoute(absent,RecoveryProcessesAbsent());
            SupervisorTestTrace(L"cold-recovery-resident-route",static_cast<DWORD>(recovery));
            return recovery;
        }
    }
#endif
    const std::wstring arguments(TabletSupervisorFlag);
    for(unsigned attempt=0;attempt<SupervisorTiming::CoreColdStartAttempts;++attempt){
        PROCESS_INFORMATION pi{};
        SupervisorTestTrace(attempt?L"core-create-retry":L"core-create-api-createprocess",attempt);
        if(!RestrictedChild::StartVerifiedNonUiAccessNoInherit(core,arguments,pi)){
            const auto error=GetLastError();SupervisorTestTrace(L"core-create-failed",error);
            if(attempt==0&&ProbeGuard(L"Local\\TouchToys.Core.Supervisor.v1")==GuardPresence::Absent){
                Sleep(SupervisorTiming::CoreCreateFailureRetryMs);continue;
            }
            return ResolveTabletCoreLaunchResult(false);
        }
        SupervisorTestTrace(L"core-create-ok",pi.dwProcessId);
        touchtoys::input::TabletTrustHandle child(pi.hProcess),thread(pi.hThread);
        const auto ready=WaitForCoreReady(core,child.h);
        if(CoreStartupReady(ready)){
            if(ready==CoreControlStatus::Dormant&&ShouldWakeDormantCore(wake,false)){
                const auto request=wake==4?CoreControlCommand::WakeResidentUrl:CoreControlCommand::WakeResidentSettings;
                if(RequestCoreControl(core,request,SupervisorRole::Host,SupervisorRole::Core)==CoreControlStatus::ExitRequested){
                    SupervisorTestTrace(L"core-cold-wake-requested",static_cast<DWORD>(ready));
                    return OriginalActivationResult::LaunchRequested;
                }
                SupervisorTestTrace(L"core-cold-wake-failed",static_cast<DWORD>(ready));
                return OriginalActivationResult::FallbackResidentApproved;
            }
            SupervisorTestTrace(L"launch-requested",static_cast<DWORD>(ready));
            return OriginalActivationResult::LaunchRequested;
        }
        const bool exited=WaitForSingleObject(child.h,0)==WAIT_OBJECT_0;
        if(exited&&attempt==0&&ProbeGuard(L"Local\\TouchToys.Core.Supervisor.v1")==GuardPresence::Absent){
            SupervisorTestTrace(L"core-early-exit-retry");
            Sleep(SupervisorTiming::CoreEarlyExitRetryMs);continue;
        }
        SupervisorTestTrace(L"core-startup-fallback",static_cast<DWORD>(ready));
        return ResolveTabletCoreLaunchResult(false);
    }
    return ResolveTabletCoreLaunchResult(false);
}
}
extern "C" __declspec(dllexport) int WINAPI TT_OriginalHostActivateV1() noexcept {
    try{return static_cast<int>(RouteOriginalActivation());}catch(...){return static_cast<int>(OriginalActivationResult::Rejected);}
}
extern "C" __declspec(dllexport) int WINAPI TT_OriginalHostActivateV2(int wake) noexcept{
    try{
        if(wake<0||wake>4)return static_cast<int>(OriginalActivationResult::Rejected);
        return static_cast<int>(RouteOriginalActivation(wake));
    }catch(...){return static_cast<int>(OriginalActivationResult::Rejected);}
}
extern "C" __declspec(dllexport) int WINAPI TT_OriginalHostActivateStartupV1(int canPause,int brokerBootHost) noexcept{
    try{
        if((canPause!=0&&canPause!=1)||(brokerBootHost!=0&&brokerBootHost!=1))
            return static_cast<int>(OriginalActivationResult::Rejected);
        // brokerBootHost is retained for ABI compatibility; no token relaunch is needed.
        auto route=RouteOriginalActivation(0,true,canPause==1);
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE
        if(route==OriginalActivationResult::Legacy||route==OriginalActivationResult::FallbackResidentApproved){
            const bool ownersAbsent=ProbeGuard(L"Local\\TouchToys.DetachedResidentAdmission.v1")==GuardPresence::Absent&&
                ProbeGuard(L"Local\\TouchToys.Core.Supervisor.v1")==GuardPresence::Absent&&
                ProbeGuard(L"Local\\TouchAssistant.3B00E537")==GuardPresence::Absent;
            route=ResolveFormalStartupHost(route,ownersAbsent);
            if(route==OriginalActivationResult::OrdinaryResidentOnSettingsClose)SupervisorTestTrace(L"boot-ordinary-host");
        }
#endif
        return static_cast<int>(route);
    }catch(...){return static_cast<int>(OriginalActivationResult::Rejected);}
}
// A manual Core launcher sends a signed, same-session intent to the real
// resident tray window. Intent is not a release acknowledgement.
extern "C" __declspec(dllexport) int WINAPI TT_ValidateManualCoreRequestV1(HWND sender,const COPYDATASTRUCT* packet) noexcept{
    try{
        const auto command=DecodeCoreControl(packet);
        if(!command||*command!=CoreControlCommand::RequestStandby||!OriginalHostRuntimeEnabled())return 0;
        const auto process=GetCurrentProcess();const auto pin=LoadSupervisorSignerPin();
        touchtoys::input::DesktopGate desktop;
        if(!pin||!SupervisorRoleToken(process,SupervisorRole::Host)||!SessionUnlocked()||!desktop.CanInteract())return 0;
        const auto host=SupervisorImagePath(process);const auto slash=host.find_last_of(L'\\');
        if(slash==host.npos)return 0;
        const auto core=host.substr(0,slash)+L"\\"+std::wstring(CoreImageName);
        if(!SupervisorPairPaths(core,host,SupervisorHostKind::OriginalHost)||!CoreControlPeer(sender,host,SupervisorRole::Host,SupervisorRole::Host))return 0;
        VerifiedPair pair(core,host);
        return pair.core.Verify(core,process,pin)&&pair.host.Verify(host,process,pin)?1:0;
    }catch(...){return 0;}
}
// Explicit management request, never a fallback activation or a raw settings write.
extern "C" __declspec(dllexport) int WINAPI TT_ManageDormantCoreV1(int action) noexcept{
    try{
        if(!OriginalHostRuntimeEnabled()||(action!=3&&action!=4))return 0;
        const auto pin=LoadSupervisorSignerPin();
        const auto process=GetCurrentProcess();touchtoys::input::DesktopGate desktop;
        if(!pin||!SupervisorRoleToken(process,SupervisorRole::Host)||!SessionUnlocked()||!desktop.CanInteract()||ReadDevicePosture()!=DevicePosture::Laptop)return 0;
        const auto host=SupervisorImagePath(process);const auto slash=host.find_last_of(L'\\');
        if(slash==host.npos)return 0;
        const auto core=host.substr(0,slash)+L"\\"+std::wstring(CoreImageName);
        if(!SupervisorPairPaths(core,host,SupervisorHostKind::OriginalHost))return 0;
        VerifiedPair pair(core,host);
        if(!pair.core.Verify(core,process,pin)||!pair.host.Verify(host,process,pin)||
            ProbeGuard(L"Local\\TouchToys.Core.Supervisor.v1")!=GuardPresence::Present)return 0;
        return RequestCoreControl(core,static_cast<CoreControlCommand>(action),SupervisorRole::Host,SupervisorRole::Core)==CoreControlStatus::ExitRequested?1:0;
    }catch(...){return 0;}
}
// Called once, on a demand-scoped managed worker, before any cleanup.
extern "C" __declspec(dllexport) int WINAPI TT_PrepareResidentHandoffV2(int manual) noexcept {
    try{
        std::lock_guard lock(handoffGate);
        if((manual!=0&&manual!=1)||!OriginalHostRuntimeEnabled()||verified||residentHandoff)return 0;
        const auto pin=LoadSupervisorSignerPin();
        const auto process=GetCurrentProcess();
        touchtoys::input::DesktopGate desktop;
        if(!pin||!SupervisorRoleToken(process,SupervisorRole::Host)||!SessionUnlocked()||!desktop.CanInteract())return 0;
        const auto host=SupervisorImagePath(process);const auto slash=host.find_last_of(L'\\');
        if(slash==host.npos)return 0;
        const auto core=host.substr(0,slash)+L"\\"+std::wstring(CoreImageName);
        if(!SupervisorPairPaths(core,host,SupervisorHostKind::OriginalHost))return 0;
        auto pair=std::make_unique<VerifiedPair>(core,host);
        if(!pair->core.Verify(core,process,pin)||!pair->host.Verify(host,process,pin)||
            ProbeGuard(L"Local\\TouchToys.Core.Supervisor.v1")!=GuardPresence::Absent||
            ProbeGuard(L"Local\\TouchAssistant.3B00E537")!=GuardPresence::Present)return 0;
        // Report a pre-existing interlock before starting a successor. The
        // successor still independently checks and owns its own marker.
        PWSTR local{};
        if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))return 0;
        std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> path(local,CoTaskMemFree);
        SupervisorPendingExit pending(std::filesystem::path(local)/L"TouchToys.supervisor-pending-exit.v1");
        if(!pending.ClearForStart()){SupervisorTestTrace(L"handoff-pending-exit");return 2;}
        // The peer independently verifies settings, parent image and journal.
        auto child=std::make_unique<RestrictedChild>();
        if(!child->Start(core,manual?ManualResidentHandoffFlag:ResidentHandoffFlag,{},process,nullptr,false,true)){
            if(child->Process())child->RequestStop();
            return 0;
        }
        HANDLE waits[]{child->Process(),child->ReadyEvent()};
        if(WaitForMultipleObjects(2,waits,FALSE,SupervisorTiming::CoreHandoffReadyMs)!=WAIT_OBJECT_0+1||
            WaitForSingleObject(child->Process(),0)!=WAIT_TIMEOUT||!SameOwnerUserSession(child->Process())||
            !SupervisorRoleContext(child->Process(),SupervisorRole::Host,SupervisorRole::Core)||
            !touchtoys::input::TabletPathEqual(SupervisorImagePath(child->Process()),core)||!child->ReleaseBootstrapHandles()){
            child->RequestStop();return 0;
        }
        handoffPair=std::move(pair);residentHandoff=std::move(child);return 1;
    }catch(...){return 0;}
}
extern "C" __declspec(dllexport) int WINAPI TT_PrepareResidentHandoffV1() noexcept{return TT_PrepareResidentHandoffV2(0)==1?1:0;}
extern "C" __declspec(dllexport) int WINAPI TT_CancelResidentHandoffV1() noexcept {
    try{
        std::lock_guard lock(handoffGate);
        if(!residentHandoff)return 0;
        const bool signaled=residentHandoff->RequestStop();
        const bool exited=signaled&&WaitForSingleObject(residentHandoff->Process(),SupervisorTiming::CoreHandoffCancellationMs)==WAIT_OBJECT_0;
        bool ignored{};DWORD code{};
        const bool clean=exited&&residentHandoff->Reap(ignored,&code)&&code==0&&residentHandoff->TransportHealthy();
        residentHandoff.reset();handoffPair.reset();return clean?1:0;
    }catch(...){return 0;}
}
// No cancellation on DLL teardown after cleanup starts. Incomplete evidence
// leaves the durable marker; the Core observes the actual old process exit.
extern "C" __declspec(dllexport) int WINAPI TT_CompleteResidentHandoffV1() noexcept {
    try{
        std::lock_guard lock(handoffGate);
        return residentHandoff&&residentHandoff->AcknowledgeParentExit()?1:0;
    }catch(...){return 0;}
}
// No diagnostic bypass. The caller must still acquire its ordinary
// single-instance and input-owner guards before any feature initialization.
extern "C" __declspec(dllexport) int WINAPI TT_OriginalHostAuthorizeV2(HANDLE stop,HANDLE ready,HANDLE clean,HANDLE owner,HANDLE exitRequest) noexcept {
    try {
        if(!OriginalHostRuntimeEnabled()||verified)return 0;
        const auto pin=LoadSupervisorSignerPin();
        const LifecycleHandles h{stop,ready,clean,owner};
        if(!pin||!h.Valid()||!ValidOriginalExitRequest(h,exitRequest)||!SameOwnerUserSession(owner)||!SupervisorRoleContext(owner,SupervisorRole::Host,SupervisorRole::Core)||
           !OriginalHostRuntimeEnabled(owner))return 0;
        if(WaitForSingleObject(stop,0)!=WAIT_TIMEOUT||WaitForSingleObject(ready,0)!=WAIT_TIMEOUT||
           WaitForSingleObject(clean,0)!=WAIT_TIMEOUT||ReadDevicePosture()!=DevicePosture::Slate)return 0;
        const auto parent=SupervisorImagePath(owner),child=SupervisorImagePath(GetCurrentProcess());
        if(!SupervisorPairPaths(parent,child,SupervisorHostKind::OriginalHost))return 0;
        auto pair=std::make_unique<VerifiedPair>(parent,child);
        if(!pair->core.Verify(parent,owner,pin)||!pair->host.Verify(child,owner,pin)||
           WaitForSingleObject(owner,0)!=WAIT_TIMEOUT||WaitForSingleObject(stop,0)!=WAIT_TIMEOUT)return 0;
        verified=std::move(pair);return 1;
    }catch(...){return 0;}
}

#if TOUCHTOYS_SUPERVISOR_ISOLATED_ACCEPTANCE
// Separate entry point absent from all production bridge builds.
extern "C" __declspec(dllexport) int WINAPI TT_OriginalHostAuthorizeAcceptanceV1(HANDLE stop,HANDLE ready,HANDLE clean,HANDLE owner,HANDLE exitRequest) noexcept {
    try {
        if(verified||!IsIsolatedSupervisorPackage(GetCurrentProcess())||!IsIsolatedSupervisorPackage(owner))return 0;
        const auto pin=LoadSupervisorSignerPin();
        const LifecycleHandles h{stop,ready,clean,owner};
        if(!pin||!h.Valid()||!ValidOriginalExitRequest(h,exitRequest)||!SameOwnerUserSession(owner)||!SupervisorSameTokenContext(owner)||
           SupervisorUIAccess(owner)||SupervisorUIAccess(GetCurrentProcess()))return 0;
        if(WaitForSingleObject(stop,0)!=WAIT_TIMEOUT||WaitForSingleObject(ready,0)!=WAIT_TIMEOUT||WaitForSingleObject(clean,0)!=WAIT_TIMEOUT)return 0;
        const auto parent=SupervisorImagePath(owner),child=SupervisorImagePath(GetCurrentProcess());
        if(!SupervisorPairPaths(parent,child,SupervisorHostKind::OriginalHost))return 0;
        auto pair=std::make_unique<VerifiedPair>(parent,child);
        if(!pair->core.Verify(parent,owner,pin)||!pair->host.Verify(child,owner,pin)||
           WaitForSingleObject(owner,0)!=WAIT_TIMEOUT||WaitForSingleObject(stop,0)!=WAIT_TIMEOUT)return 0;
        verified=std::move(pair);return 1;
    }catch(...){return 0;}
}
#endif
#if TOUCHTOYS_SUPERVISOR_FUNCTIONAL_TEST
// A test build must not fall back to legacy activation outside its designated
// signed functional-test package. This verifies identity, not input permission.
extern "C" __declspec(dllexport) int WINAPI TT_OriginalHostFunctionalTestIdentityV1() noexcept{
    try{
        const auto process=GetCurrentProcess();
        if(!OriginalHostRuntimeEnabled(process)||!SupervisorRoleToken(process,SupervisorRole::Host))return 0;
        const auto pin=LoadSupervisorSignerPin();
        const auto self=SupervisorImagePath(process);const auto slash=self.find_last_of(L'\\');
        if(!pin||slash==self.npos)return 0;
        const auto core=self.substr(0,slash)+L"\\TouchToysCore.exe";
        if(!SupervisorPairPaths(core,self,SupervisorHostKind::OriginalHost))return 0;
        VerifiedPair pair(core,self);
        return pair.core.Verify(core,process,pin)&&pair.host.Verify(self,process,pin)?1:0;
    }catch(...){return 0;}
}
extern "C" __declspec(dllexport) unsigned WINAPI TT_OriginalHostFunctionalTestDiagnosticsV1() noexcept{
    try{
        unsigned flags{};const auto process=GetCurrentProcess();
        if(OriginalHostRuntimeEnabled(process))flags|=0x0001u;
        if(SupervisorUIAccess(process))flags|=0x0002u;
        if(SessionUnlocked())flags|=0x0004u;
        touchtoys::input::DesktopGate desktop;
        if(desktop.CanInteract())flags|=0x0008u;
        if(desktop.ReleaseConfirmed()&&touchtoys::input::DesktopGate::ProcessReleaseConfirmed())flags|=0x0010u;
        const auto pin=LoadSupervisorSignerPin();
        if(pin)flags|=0x0020u;
        const auto self=SupervisorImagePath(process);const auto slash=self.find_last_of(L'\\');
        if(slash==self.npos)return flags;
        const auto core=self.substr(0,slash)+L"\\TouchToysCore.exe";
        if(SupervisorPairPaths(core,self,SupervisorHostKind::OriginalHost))flags|=0x0040u;
        VerifiedPair pair(core,self);
        if(pin&&pair.core.Verify(core,process,pin))flags|=0x0080u;
        if(pin&&pair.host.Verify(self,process,pin))flags|=0x0100u;
        const auto supervisor=ProbeGuard(L"Local\\TouchToys.Core.Supervisor.v1");
        if(supervisor==GuardPresence::Absent)flags|=0x0200u;else if(supervisor==GuardPresence::Present)flags|=0x0400u;
        const auto resident=ProbeGuard(L"Local\\TouchAssistant.3B00E537");
        if(resident==GuardPresence::Absent)flags|=0x0800u;else if(resident==GuardPresence::Present)flags|=0x1000u;
        PWSTR local{};
        if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local))){
            struct Free{PWSTR p;~Free(){CoTaskMemFree(p);}} free{local};
            const auto route=ReadDefaultRoute(std::filesystem::path(local)/L"TouchAssistant"/L"settings.json",true,true);
            if(route==DefaultRoute::TabletCore)flags|=0x2000u;else if(route==DefaultRoute::Resident)flags|=0x4000u;else flags|=0x8000u;
        }
        flags|=(static_cast<unsigned>(ReadDevicePosture())&0x3u)<<16;
        return flags;
    }catch(...){return 0;}
}
#endif
// Detached bootstrap: the signed dormant Core is a predecessor, not a
// lifetime supervisor. Do not admit settings/input until its actual exit.
extern "C" __declspec(dllexport) int WINAPI TT_AuthorizeDetachedResidentV2(HANDLE stop,HANDLE ready,HANDLE clean,HANDLE owner,int automaticTablet) noexcept{
    try{
        if(!OriginalHostRuntimeEnabled()||verified||detachedVerified||detachedAdmission)return 0;
        const LifecycleHandles h{stop,ready,clean,owner};
        const auto pin=LoadSupervisorSignerPin();
        if(!pin||!h.Valid()||!SameOwnerUserSession(owner)||!SupervisorRoleContext(owner,SupervisorRole::Host,SupervisorRole::Core)||
           !OriginalHostRuntimeEnabled(owner)||
           !SessionUnlocked()||WaitForSingleObject(stop,0)!=WAIT_TIMEOUT||
           WaitForSingleObject(ready,0)!=WAIT_TIMEOUT||WaitForSingleObject(clean,0)!=WAIT_TIMEOUT)return 0;
        const auto core=SupervisorImagePath(owner),host=SupervisorImagePath(GetCurrentProcess());
        if(!SupervisorPairPaths(core,host,SupervisorHostKind::OriginalHost))return 0;
        auto pair=std::make_unique<VerifiedPair>(core,host);
        if(!pair->core.Verify(core,owner,pin)||!pair->host.Verify(host,owner,pin)||
           WaitForSingleObject(owner,0)!=WAIT_TIMEOUT)return 0;
        touchtoys::input::DesktopGate desktop;
        if(automaticTablet){
            PWSTR local{};
            if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))return 0;
            std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> path(local,CoTaskMemFree);
            if(ReadCoreTabletSetting(std::filesystem::path(local)/L"TouchAssistant"/L"settings.json")!=CoreTabletSetting::Enabled||
               DeferTabletHandoff(SessionUnlocked()&&desktop.CanInteract(),ReadDevicePosture()))return 0;
        }
        // This is bootstrap readiness, not input ownership. Core still exits first.
        if(!desktop.CanInteract()||!SetEvent(ready))return 0;
        HANDLE waits[]{owner,stop};
        if(WaitForMultipleObjects(2,waits,FALSE,SupervisorTiming::CorePredecessorExitMs)!=WAIT_OBJECT_0||
           WaitForSingleObject(stop,0)!=WAIT_TIMEOUT)return 0;
        // Unique admission while the ordinary host obtains its existing
        // instance, settings writer and input-owner reservations.
        auto admission=std::make_unique<ExclusiveResidentTransfer>(L"Local\\TouchToys.DetachedResidentAdmission.v1");
        if(admission->AcquireAfterExit(owner,clean,0)!=ResidentTransferResult::Acquired)return 0;
        if(!SessionUnlocked()||!desktop.CanInteract()||
           ProbeGuard(L"Local\\TouchToys.Core.Supervisor.v1")!=GuardPresence::Absent)return 0;
        detachedVerified=std::move(pair);
        detachedAdmission=std::move(admission);
        return 1;
    }catch(...){return 0;}
}

extern "C" __declspec(dllexport) int WINAPI TT_AuthorizeDetachedResidentV1(HANDLE stop,HANDLE ready,HANDLE clean,HANDLE owner) noexcept{
    return TT_AuthorizeDetachedResidentV2(stop,ready,clean,owner,0);
}

// Called on the same UI thread after the ordinary instance guard is acquired.
// The temporary admission mutex must not become an abandoned lifetime mutex.
extern "C" __declspec(dllexport) int WINAPI TT_ReleaseDetachedAdmissionV1() noexcept{
    try{
        if(!detachedVerified||!detachedAdmission||!detachedAdmission->OwnsLease())return 0;
        if(ProbeGuard(L"Local\\TouchAssistant.3B00E537")!=GuardPresence::Present)return 0;
        detachedAdmission.reset();
        return 1;
    }catch(...){return 0;}
}
extern "C" __declspec(dllexport) int WINAPI TT_RecoverResidentExitV1(int complete) noexcept{
    try{
        if(complete!=0&&complete!=1)return int(PendingRecovery::OwnerPresent);
        // Stable managed ABI: distinguish a disabled provider from an owner.
        // Finish is never permitted by this result; the ordinary host may
        // recover only its own independent, verified side-edge ledger.
        constexpr int providerDisabled=7;
        if(!OriginalHostRuntimeEnabled())return providerDisabled;
        if(!SupervisorRoleToken(GetCurrentProcess(),SupervisorRole::Host)||!SessionUnlocked())return int(PendingRecovery::OwnerPresent);
        touchtoys::input::DesktopGate desktop;
        if(!desktop.CanInteract()||!touchtoys::input::DesktopGate::ProcessReleaseConfirmed()||
           ProbeGuard(L"Local\\TouchToys.Core.Supervisor.v1")!=GuardPresence::Absent||
           ProbeGuard(L"Local\\TouchAssistant.3B00E537")!=GuardPresence::Present)return int(PendingRecovery::OwnerPresent);
        touchtoys::input::TabletTrustHandle edge(OpenEventW(SYNCHRONIZE,FALSE,L"Local\\TouchToys.EdgeInput.Owner.v1"));
        if(!edge)return int(PendingRecovery::OwnerPresent);
        PWSTR local{};if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))return int(PendingRecovery::InvalidRecord);
        std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> path(local,CoTaskMemFree);
        const auto result=RecoverAtFeatureAdmission(std::filesystem::path(local),complete!=0);
        SupervisorTestTrace(complete?L"feature-recovery-complete":L"feature-recovery-check",static_cast<DWORD>(result));
        return int(result);
    }catch(...){return int(PendingRecovery::ArchiveFailed);}
}
// Independent, nonmutating pre-exit readback. Per-resource cleanup and
// post-process-exit owner checks remain separately mandatory.
extern "C" __declspec(dllexport) int WINAPI TT_ResidentPreExitReadbackV1() noexcept{
    try{
        if(!OriginalHostRuntimeEnabled()||!SupervisorRoleToken(GetCurrentProcess(),SupervisorRole::Host)||!SessionUnlocked()){SupervisorTestTrace(L"pre-exit-runtime-session");return 0;}
        touchtoys::input::DesktopGate desktop;
        if(!desktop.CanInteract()||!touchtoys::input::DesktopGate::ProcessReleaseConfirmed()){SupervisorTestTrace(L"pre-exit-desktop");return 0;}
        PWSTR local{};if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))return 0;
        std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> path(local,CoTaskMemFree);
        if(!ResidentRestoreJournalsClear(std::filesystem::path(local)/L"TouchAssistant")){SupervisorTestTrace(L"pre-exit-restore-journals");return 0;}
        GUITHREADINFO info{};info.cbSize=sizeof(info);
        if(!GetGUIThreadInfo(GetCurrentThreadId(),&info)||info.hwndCapture||info.hwndMoveSize||info.hwndMenuOwner){SupervisorTestTrace(L"pre-exit-gui-owner");return 0;}
        return 1;
    }catch(...){return 0;}
}