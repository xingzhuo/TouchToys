#include "manual_test_guard.h"
#include "supervisor_trust.h"
#include "default_activation.h"
#include "restricted_child.h"
#include "core_control_pipe.h"
#include <cstdio>
#include <string>
extern "C" __declspec(dllimport) int WINAPI TT_OriginalHostAuthorizeV2(HANDLE,HANDLE,HANDLE,HANDLE,HANDLE) noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_OriginalHostActivateV1() noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_PrepareResidentHandoffV1() noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_CompleteResidentHandoffV1() noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_ManageDormantCoreV1(int) noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_RecoverResidentExitV1(int) noexcept;
// Fixture processes use only inherited handles and uniquely named test events.
static int HandoffFixture(int argc,wchar_t** argv){
    using namespace touchtoys::app;
    using touchtoys::input::TabletTrustHandle;

    if(argc==2&&std::wstring_view(argv[1])==L"--launch-probe")return 0;
    if(!SupervisorFunctionalTestImageLeaf(L"C:\\Program Files\\TouchToys-SupervisorFunctionalTest\\TouchToys.exe")||
       !SupervisorFunctionalTestImageLeaf(L"C:\\Program Files\\TouchToys-SupervisorFunctionalTest\\TouchToysCore.exe")||
       SupervisorFunctionalTestImageLeaf(L"C:\\Program Files\\TouchToys-SupervisorFunctionalTest\\OriginalHostProtocolTests.exe")||
       SupervisorFunctionalTestImageLeaf(L"C:\\Program Files\\TouchToys-SupervisorFunctionalTest\\TouchToysTest.exe")||
       SupervisorFunctionalTestImageLeaf(GetCurrentProcess()))return 107;
    if(argc!=8)return 20;
    const std::array<std::wstring_view,4> args{argv[2],argv[3],argv[4],argv[5]};
    auto h=ParseLifecycle(args);
    if(!h.Valid()||!SameOwnerUserSession(h.owner))return 21;
    const std::wstring_view mode=argv[6];
    if(std::wstring_view(argv[1])==L"--resident-handoff-peer"){
        TabletTrustHandle done(OpenEventW(EVENT_MODIFY_STATE,FALSE,argv[7]));
        if(!done||WaitForSingleObject(h.clean,0)!=WAIT_TIMEOUT||
            SetEvent(h.clean)||GetLastError()!=ERROR_ACCESS_DENIED||
            ConfirmResidentHandoffExit(h.owner,h.clean)||!SetEvent(h.ready))return 22;
        HANDLE wait[]{h.owner,h.stop};
        auto result=WaitForMultipleObjects(2,wait,FALSE,4000);
        bool ok=mode==L"cancel"?result==WAIT_OBJECT_0+1&&WaitForSingleObject(h.owner,0)==WAIT_TIMEOUT&&WaitForSingleObject(h.clean,0)==WAIT_TIMEOUT:
            result==WAIT_OBJECT_0&&ConfirmResidentHandoffExit(h.owner,h.clean)==(mode==L"normal");
        return ok&&SetEvent(done.h)?0:23;
    }
    if(std::wstring_view(argv[1])!=L"--resident-parent-fixture")return 24;
    wchar_t image[32768]{};
    if(!GetModuleFileNameW(nullptr,image,DWORD(std::size(image))))return 25;
    RestrictedChild child;
    if(!child.Start(image,L"--resident-handoff-peer",std::wstring(mode)+L" "+argv[7],GetCurrentProcess(),nullptr,false,true))return 26;
    HANDLE wait[]{child.Process(),child.ReadyEvent()};
    if(WaitForMultipleObjects(2,wait,FALSE,4000)!=WAIT_OBJECT_0+1)return 27;
    if(mode==L"cancel"){
        if(!child.RequestStop()||WaitForSingleObject(child.Process(),4000)!=WAIT_OBJECT_0)return 28;
        DWORD code{};bool ignored{};
        return child.Reap(ignored,&code)&&code==0?0:29;
    }
    if(mode!=L"missing"&&!child.AcknowledgeParentExit())return 30;
    return mode==L"error"?7:0;
}
int wmain(int argc,wchar_t** argv){
    if(argc!=1)return HandoffFixture(argc,argv);
    using namespace touchtoys::app;
    if(TT_RecoverResidentExitV1(-1)!=4)return 114;
    // Disabled formal provider must never report a real owner or mutate journals.
    if(!OriginalHostRuntimeEnabled()&&(TT_RecoverResidentExitV1(0)!=7||TT_RecoverResidentExitV1(1)!=7))return 115;
    using touchtoys::input::TabletTrustHandle;
    {
        TabletTrustHandle fallback(CreateEventW(nullptr,TRUE,FALSE,nullptr));
        if(!fallback||CoreFallbackSignalSet(fallback.h)||!SetEvent(fallback.h)||!CoreFallbackSignalSet(fallback.h))return 113;
    }
    if(SelectFormalBootAdmission(true,true,false,true,true,true,true)!=BootAdmission::WaitForDesktop||
       SelectFormalBootAdmission(true,true,false,false,true,true,true)!=BootAdmission::WaitForDesktop||
       SelectFormalBootAdmission(true,true,true,false,true,true,true)!=BootAdmission::BrokerHost||
       SelectFormalBootAdmission(true,true,true,true,true,true,true)!=BootAdmission::Ordinary||
       SelectFormalBootAdmission(true,true,true,false,true,false,true)!=BootAdmission::Ordinary||
       SelectFormalBootAdmission(true,true,false,true,false,true,true)!=BootAdmission::Ordinary||
       SelectFormalBootAdmission(false,true,false,true,true,true,true)!=BootAdmission::Ordinary||
       SelectFormalBootAdmission(true,false,true,false,true,true,true)!=BootAdmission::Ordinary||
       SelectFormalBootAdmission(true,true,false,true,true,true,false)!=BootAdmission::Ordinary||
       SelectFormalBootAdmission(true,true,true,false,true,true,false)!=BootAdmission::Ordinary)return 120;
    using Activation=OriginalActivationResult;
    if(ResolveFormalStartupHost(Activation::Legacy,true)!=Activation::OrdinaryResidentOnSettingsClose||
       ResolveFormalStartupHost(Activation::FallbackResidentApproved,true)!=Activation::OrdinaryResidentOnSettingsClose||
       ResolveFormalStartupHost(Activation::Legacy,false)!=Activation::Starting||
       ResolveFormalStartupHost(Activation::FallbackResidentApproved,false)!=Activation::Starting||
       ResolveFormalStartupHost(Activation::RecoveryOnly,false)!=Activation::RecoveryOnly||
       ResolveFormalStartupHost(Activation::ResidentApproved,true)!=Activation::ResidentApproved||
       ResolveFormalStartupHost(Activation::LaunchRequested,true)!=Activation::LaunchRequested||
       ResolveFormalStartupHost(Activation::Dormant,false)!=Activation::Dormant)return 121;
    if(ResolveTabletCoreLaunchResult(true)!=OriginalActivationResult::LaunchRequested||
       ResolveTabletCoreLaunchResult(false)!=OriginalActivationResult::FallbackResidentApproved||
       ResolveTabletCoreLaunchResult(false)==OriginalActivationResult::Legacy)return 108;
    if(!CoreStartupReady(CoreControlStatus::Dormant)||!CoreStartupReady(CoreControlStatus::Active)||
       CoreStartupReady(CoreControlStatus::Unavailable)||CoreStartupReady(CoreControlStatus::Starting)||
       CoreStartupReady(CoreControlStatus::Blocked)||!CoreStartupTerminal(CoreControlStatus::Blocked)||
       !CoreStartupTerminal(CoreControlStatus::Stopping)||!CoreStartupTerminal(CoreControlStatus::ExitRequested))return 112;
    {
        const auto image=SupervisorImagePath(GetCurrentProcess());
        PROCESS_INFORMATION launched{};
        if(image.empty()||!RestrictedChild::StartVerifiedNonUiAccessNoInherit(image,L"--launch-probe",launched))return 109;
        TabletTrustHandle child(launched.hProcess),thread(launched.hThread);
        if(!child||!thread||WaitForSingleObject(child.h,5000)!=WAIT_OBJECT_0)return 110;
        DWORD code{};
        if(!GetExitCodeProcess(child.h,&code)||code!=0)return 111;
    }
    if(!SupervisorFunctionalTestImageLeaf(L"C:\\Program Files\\TouchToys-SupervisorFunctionalTest\\TouchToys.exe")||
       !SupervisorFunctionalTestImageLeaf(L"C:\\Program Files\\TouchToys-SupervisorFunctionalTest\\TouchToysCore.exe")||
       SupervisorFunctionalTestImageLeaf(L"C:\\Program Files\\TouchToys-SupervisorFunctionalTest\\OriginalHostProtocolTests.exe")||
       SupervisorFunctionalTestImageLeaf(L"C:\\Program Files\\TouchToys-SupervisorFunctionalTest\\TouchToysTest.exe")||
       SupervisorFunctionalTestImageLeaf(GetCurrentProcess()))return 107;
    {
        using G=ActivationGuardPresence;
        if(ResolveUntrustedStartupRoute(G::Absent,G::Absent,G::Absent)!=OriginalActivationResult::Legacy)return 97;
        constexpr G states[]{G::Absent,G::Present,G::Unknown};
        for(const auto detached:states)for(const auto supervisor:states)for(const auto resident:states){
            const auto actual=ResolveUntrustedStartupRoute(detached,supervisor,resident);
            const auto expected=detached==G::Present?OriginalActivationResult::Starting:
                (detached==G::Unknown||supervisor==G::Unknown||resident==G::Unknown||supervisor==G::Present)?OriginalActivationResult::RecoveryOnly:
                resident==G::Present?OriginalActivationResult::ExistingResident:OriginalActivationResult::Legacy;
            if(actual!=expected)return 103;
            if(actual==OriginalActivationResult::Legacy&&
                (detached!=G::Absent||supervisor!=G::Absent||resident!=G::Absent))return 104;
            if(actual==OriginalActivationResult::ExistingResident&&
                (detached!=G::Absent||supervisor!=G::Absent||resident!=G::Present))return 105;
        }
        if(ExistingCoreRoute(CoreControlStatus::Dormant)!=OriginalActivationResult::Dormant||
           ExistingCoreRoute(CoreControlStatus::Active)!=OriginalActivationResult::Active||
           ExistingCoreRoute(CoreControlStatus::Blocked)!=OriginalActivationResult::FallbackResidentApproved||
           ExistingCoreRoute(CoreControlStatus::Unavailable)!=OriginalActivationResult::FallbackResidentApproved||
           ExistingCoreRoute(CoreControlStatus::Stopping)!=OriginalActivationResult::FallbackResidentApproved||
           ExistingCoreRoute(CoreControlStatus::ExitRequested)!=OriginalActivationResult::FallbackResidentApproved||
           ExistingCoreRoute(CoreControlStatus::Starting)!=OriginalActivationResult::FallbackResidentApproved)return 106;
        if(ResolveUntrustedStartupRoute(G::Absent,G::Absent,G::Present)!=OriginalActivationResult::ExistingResident)return 98;
        if(ResolveUntrustedStartupRoute(G::Absent,G::Present,G::Absent)!=OriginalActivationResult::RecoveryOnly)return 99;
        if(ResolveUntrustedStartupRoute(G::Present,G::Absent,G::Absent)!=OriginalActivationResult::Starting)return 100;
        if(ResolveUntrustedStartupRoute(G::Unknown,G::Absent,G::Absent)!=OriginalActivationResult::RecoveryOnly||
           ResolveUntrustedStartupRoute(G::Absent,G::Unknown,G::Absent)!=OriginalActivationResult::RecoveryOnly||
           ResolveUntrustedStartupRoute(G::Absent,G::Absent,G::Unknown)!=OriginalActivationResult::RecoveryOnly)return 101;
        if(ExistingCoreRoute(CoreControlStatus::Blocked)!=OriginalActivationResult::FallbackResidentApproved||
           ExistingCoreRoute(CoreControlStatus::Unavailable)!=OriginalActivationResult::FallbackResidentApproved||
           ExistingCoreRoute(CoreControlStatus::Stopping)!=OriginalActivationResult::FallbackResidentApproved||
           ExistingCoreRoute(CoreControlStatus::Starting)!=OriginalActivationResult::FallbackResidentApproved)return 102;
    }
    {
        // Real OS identity, old bounded query as reference; short paths must
        // not retain the maximum allocation in the long-lived Core string.
        std::wstring reference(32768,L'\0');DWORD length=DWORD(reference.size());
        if(!QueryFullProcessImageNameW(GetCurrentProcess(),0,reference.data(),&length)||!length)return 90;
        reference.resize(length);
        const auto path=SupervisorImagePath(GetCurrentProcess());
        if(path!=reference||!SupervisorImagePath(nullptr).empty())return 91;
        if(length<MAX_PATH&&path.capacity()>=MAX_PATH)return 92;
        std::wprintf(L"Image path length=%zu oldCapacity=%zu newCapacity=%zu\n",path.size(),reference.capacity(),path.capacity());
    }
    if(!SupervisorRoleToken(GetCurrentProcess(),SupervisorRole::Core)||
       SupervisorRoleToken(GetCurrentProcess(),SupervisorRole::Host)||
       SupervisorRoleToken(nullptr,SupervisorRole::Core)||
       !SupervisorRoleContext(GetCurrentProcess(),SupervisorRole::Core,SupervisorRole::Core)||
       SupervisorRoleContext(GetCurrentProcess(),SupervisorRole::Core,SupervisorRole::Host))return 93;
    std::puts("PASS: non-UIAccess role, wrong role and unreadable token refusal.");
    {
        CoreControlPipe pipe;
        const auto name=CoreControlPipeName()+L".test."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64());
        if(!pipe.Open(name)||pipe.Consume(GetCurrentProcessId(),CoreControlCommand::Status))return 94;
        {TabletTrustHandle closed(CreateFileW(name.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr));if(!closed)return 96;}
        pipe.RecoverClosed();
        auto send=[&](DWORD pid,CoreControlCommand sent,CoreControlCommand requested,bool expected){
            TabletTrustHandle client(CreateFileW(name.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr));
            if(!client)return false;
            uint32_t value=static_cast<uint32_t>(sent);DWORD written{};
            return WriteFile(client.h,&value,sizeof(value),&written,nullptr)&&written==sizeof(value)&&pipe.Consume(pid,requested)==expected;
        };
        if(!send(GetCurrentProcessId()+1,CoreControlCommand::Status,CoreControlCommand::Status,false)||
           !send(GetCurrentProcessId(),CoreControlCommand::Stop,CoreControlCommand::Status,false)||
           !send(GetCurrentProcessId(),CoreControlCommand::Status,CoreControlCommand::Status,true)||
           !send(GetCurrentProcessId(),CoreControlCommand::WakeResident,CoreControlCommand::WakeResident,true))return 95;
        std::puts("PASS: kernel pipe client identity, mismatched commands, unauthenticated nudge and rearm.");
    }
    const std::wstring prefix=L"Local\\TouchToys.Test.OriginalGuard."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64());
    const auto ordinary=prefix+L".ordinary",other=prefix+L".other",reservation=prefix+L".reservation";
    const wchar_t* names[]{ordinary.c_str(),other.c_str()};
    TabletTrustHandle reserve(CreateMutexW(nullptr,FALSE,reservation.c_str()));
    if(!reserve||GetLastError()==ERROR_ALREADY_EXISTS)return 1;
    HANDLE inherited{};
    if(!DuplicateHandle(GetCurrentProcess(),reserve.h,GetCurrentProcess(),&inherited,SYNCHRONIZE,TRUE,0))return 2;
    TabletTrustHandle peer(inherited);
    {
        ManualTestGuard preflight;
        if(!preflight.Acquire(names)||!preflight.ReleaseSlot(0)||preflight.ReleaseSlot(0)||preflight.ReleaseSlot(9))return 3;
        TabletTrustHandle child(CreateMutexW(nullptr,TRUE,ordinary.c_str()));
        if(!child||GetLastError()==ERROR_ALREADY_EXISTS)return 4;
        TabletTrustHandle blocked(CreateMutexW(nullptr,FALSE,other.c_str()));
        if(!blocked||GetLastError()!=ERROR_ALREADY_EXISTS)return 5;
        if(!ReleaseMutex(child.h))return 6;
    }
    if(!CloseHandle(reserve.h))return 7;reserve.h=nullptr;
    TabletTrustHandle observer(OpenMutexW(SYNCHRONIZE,FALSE,reservation.c_str()));
    if(!observer)return 8; // inherited reference survives owner close
    if(!CloseHandle(observer.h)||!CloseHandle(peer.h))return 9;observer.h=nullptr;peer.h=nullptr;
    TabletTrustHandle absent(OpenMutexW(SYNCHRONIZE,FALSE,reservation.c_str()));
    if(absent||GetLastError()!=ERROR_FILE_NOT_FOUND)return 10;
    if(TT_OriginalHostAuthorizeV2(nullptr,nullptr,nullptr,nullptr,nullptr)!=0)return 11;
    const auto activation=TT_OriginalHostActivateV1();
    const bool safeActivation=activation==int(OriginalActivationResult::Legacy)||
        activation==int(OriginalActivationResult::ExistingResident)||activation==int(OriginalActivationResult::Starting)||
        activation==int(OriginalActivationResult::RecoveryOnly);
    if(OriginalHostLifecycleApproved||!safeActivation||TT_PrepareResidentHandoffV1()!=0||TT_CompleteResidentHandoffV1()!=0||
       TT_ManageDormantCoreV1(3)!=0||TT_ManageDormantCoreV1(4)!=0||TT_ManageDormantCoreV1(5)!=0)return 12;
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    TabletTrustHandle request(CreateEventW(&sa,TRUE,FALSE,nullptr));
    TabletTrustHandle nonInherited(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    if(!request||!nonInherited||!ValidOriginalExitRequest({},request.h)||ValidOriginalExitRequest({},nonInherited.h))return 13;
    if(ValidOriginalExitRequest({request.h},request.h)||!SetEvent(request.h)||ValidOriginalExitRequest({},request.h))return 14;
    wchar_t image[32768]{};
    if(!GetModuleFileNameW(nullptr,image,DWORD(std::size(image))))return 31;
    for(const auto mode:{L"normal",L"missing",L"error",L"cancel"}){
        auto name=prefix+L".handoff."+mode;
        TabletTrustHandle done(CreateEventW(nullptr,TRUE,FALSE,name.c_str()));
        RestrictedChild parent;
        if(!done||!parent.Start(image,L"--resident-parent-fixture",std::wstring(mode)+L" "+name))return 32;
        if(WaitForSingleObject(done.h,4000)!=WAIT_OBJECT_0||WaitForSingleObject(parent.Process(),4000)!=WAIT_OBJECT_0)return 33;
        DWORD code{};bool ignored{};
        if(!parent.Reap(ignored,&code)||code!=(std::wstring_view(mode)==L"error"?7u:0u))return 34;
    }
    std::puts("PASS: ordinary guard handoff, remaining conflict guard, inherited reservation lifetime, release-gated authorization refusal, inherited exit-request validation, reverse ACK with actual process exit, missing ACK, nonzero exit, cancellation.");
    return 0;
}
