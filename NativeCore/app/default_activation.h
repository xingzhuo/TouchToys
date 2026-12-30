#pragma once
#include "core_config_watch.h"
#include "core_control.h"
#include <span>
namespace touchtoys::app {
enum class DefaultActivation{None,Interactive,Startup,Invalid};
inline DefaultActivation ParseDefaultActivation(std::span<const std::wstring_view> args,bool approved)noexcept{
    if(args.empty())return approved?DefaultActivation::Interactive:DefaultActivation::None;
    bool reserved=false;
    for(auto arg:args)reserved|=arg==L"--native-default"||arg==L"--native-startup";
    if(!reserved)return DefaultActivation::None;
    if(!approved||args.size()!=1)return DefaultActivation::Invalid;
    return args.front()==L"--native-startup"?DefaultActivation::Startup:DefaultActivation::Interactive;
}
enum class DefaultRoute{Reject,Resident,TabletCore};
// Cold routing does not authorize input. Historical records are handled at feature admission.
// Stable ABI shared with the original WinUI bootstrap. LaunchRequested is not Ready.
// FallbackResidentApproved permits the current trusted Host to run in full mode after
// Core failure; the ordinary Host instance mutex still serializes all input ownership.
enum class OriginalActivationResult:int { Legacy=0,LaunchRequested=1,ExistingResident=2,Dormant=3,Starting=4,Active=5,Stopping=6,Blocked=7,Rejected=8,ResidentApproved=9,RecoveryOnly=10,FallbackResidentApproved=11,StartupWait=12,OrdinaryResidentOnSettingsClose=13,RecoveryResidentApproved=14 };
// Recovery is performed only by the feature Host under its ordinary exclusive
// admission. Avoid starting Core just to turn back into Host on a dirty cold start.
constexpr OriginalActivationResult SelectColdRecoveryRoute(bool guardsAbsent,bool processesAbsent)noexcept{
    using R=OriginalActivationResult;
    return guardsAbsent&&processesAbsent?R::RecoveryResidentApproved:R::RecoveryOnly;
}
// A formal boot may stay in the regular Host without granting Core admission.
// Existing owners and uncertain coordination cannot become a second resident.
constexpr OriginalActivationResult ResolveFormalStartupHost(OriginalActivationResult route,bool ownersAbsent)noexcept{
    using R=OriginalActivationResult;
    if(route==R::Legacy||route==R::FallbackResidentApproved)
        return ownersAbsent?R::OrdinaryResidentOnSettingsClose:R::Starting;
    return route;
}
enum class BootAdmission { Ordinary,WaitForDesktop };
constexpr BootAdmission SelectFormalBootAdmission(bool tabletOnly,bool trustedPinAndPath,bool desktopReady,
    bool canWait,bool guardsAbsent)noexcept{
    if(!tabletOnly||!trustedPinAndPath||!guardsAbsent)return BootAdmission::Ordinary;
    if(!desktopReady)return canWait?BootAdmission::WaitForDesktop:BootAdmission::Ordinary;
    return BootAdmission::Ordinary;
}
// Wake 1 is a plain interactive launch: open Settings only if the Core
// already existed. A newly-created observer keeps its selected background role.
constexpr bool ShouldWakeDormantCore(int wake,bool alreadyRunning)noexcept{return wake==2||wake==4||(wake==1&&alreadyRunning);}
static_assert(!ShouldWakeDormantCore(0,true)&&!ShouldWakeDormantCore(0,false)&&ShouldWakeDormantCore(1,true)&&!ShouldWakeDormantCore(1,false)&&ShouldWakeDormantCore(2,true)&&ShouldWakeDormantCore(2,false));
constexpr bool CoreStartupReady(CoreControlStatus status)noexcept{
    return status==CoreControlStatus::Dormant||status==CoreControlStatus::Active;
}
constexpr bool CoreStartupTerminal(CoreControlStatus status)noexcept{
    return status==CoreControlStatus::Blocked||status==CoreControlStatus::Stopping||
        status==CoreControlStatus::ExitRequested;
}
constexpr OriginalActivationResult ResolveTabletCoreLaunchResult(bool ready)noexcept{
    return ready?OriginalActivationResult::LaunchRequested:OriginalActivationResult::FallbackResidentApproved;
}
enum class ActivationGuardPresence { Absent, Present, Unknown };
constexpr OriginalActivationResult ResolveUntrustedStartupRoute(
    ActivationGuardPresence detached,ActivationGuardPresence supervisor,ActivationGuardPresence resident)noexcept{
    if(detached==ActivationGuardPresence::Present)return OriginalActivationResult::Starting;
    if(detached==ActivationGuardPresence::Unknown||supervisor==ActivationGuardPresence::Unknown||
       resident==ActivationGuardPresence::Unknown||supervisor==ActivationGuardPresence::Present)
        return OriginalActivationResult::RecoveryOnly;
    return resident==ActivationGuardPresence::Present?OriginalActivationResult::ExistingResident:OriginalActivationResult::Legacy;
}
constexpr OriginalActivationResult ExistingCoreRoute(CoreControlStatus status)noexcept{
    switch(status){
    case CoreControlStatus::Dormant:return OriginalActivationResult::Dormant;
    case CoreControlStatus::Active:return OriginalActivationResult::Active;
    case CoreControlStatus::Starting:
    case CoreControlStatus::Stopping:
    case CoreControlStatus::Blocked:
    case CoreControlStatus::ExitRequested:
    case CoreControlStatus::Unavailable:
    default:return OriginalActivationResult::FallbackResidentApproved;
    }
}
constexpr bool CanCompleteModeHandoff(int exitCode,bool clean)noexcept{return exitCode==0&&clean;}
constexpr DefaultRoute SelectDefaultRoute(CoreTabletSetting setting,bool missing,bool approved,bool trusted)noexcept{
    if(!approved||!trusted)return DefaultRoute::Reject;
    if(setting==CoreTabletSetting::Enabled)return DefaultRoute::TabletCore;
    if(setting==CoreTabletSetting::Disabled||(missing&&setting==CoreTabletSetting::Unavailable))return DefaultRoute::Resident;
    return DefaultRoute::Reject;
}
// Missing on first launch is different from an unreadable/corrupt existing file.
// Never create or repair settings from the bootstrap. Deny obvious redirects.
inline DefaultRoute ReadDefaultRoute(const std::filesystem::path& file,bool approved,bool trusted)noexcept{
    if(!approved||!trusted)return DefaultRoute::Reject;
    try{
        const auto dir=file.parent_path();
        const auto attrs=GetFileAttributesW(dir.c_str());
        if(attrs==INVALID_FILE_ATTRIBUTES){
            if(GetLastError()!=ERROR_FILE_NOT_FOUND&&GetLastError()!=ERROR_PATH_NOT_FOUND)return DefaultRoute::Reject;
        }else if(!(attrs&FILE_ATTRIBUTE_DIRECTORY)||(attrs&FILE_ATTRIBUTE_REPARSE_POINT))return DefaultRoute::Reject;
        const auto fileAttrs=GetFileAttributesW(file.c_str());
        if(fileAttrs==INVALID_FILE_ATTRIBUTES){
            const auto error=GetLastError();
            return SelectDefaultRoute(CoreTabletSetting::Unavailable,error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND,approved,trusted);
        }
        if(fileAttrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))return DefaultRoute::Reject;
        return SelectDefaultRoute(ReadCoreTabletSetting(file),false,approved,trusted);
    }catch(...){return DefaultRoute::Reject;}
}
}
