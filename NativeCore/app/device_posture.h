#pragma once
#include <windows.h>
#include <wtsapi32.h>
#include <powrprof.h>
#pragma comment(lib,"PowrProf.lib")
#include <string_view>
namespace touchtoys::app {
enum class DevicePosture { Unknown, Laptop, Slate };
// A posture reversal or a temporary unavailable desktop is not a failed
// transfer. It is a reason to defer an automatic tablet activation.
constexpr bool DeferTabletHandoff(bool sessionReady,DevicePosture posture)noexcept{
    return !sessionReady||posture!=DevicePosture::Slate;
}
constexpr unsigned ResidentHandoffAttempts(bool automaticTablet)noexcept{
    return automaticTablet?1u:2u;
}
// Ordinary activation cannot reproduce a manual wake with tablet-only
// mode enabled: it may deliberately return to dormant Core on a laptop.
constexpr bool CanUseOrdinaryResidentFallback(bool automaticTablet,bool manualWake,bool tabletOnlyEnabled)noexcept{
    return !automaticTablet&&(!manualWake||!tabletOnlyEnabled);
}
// After both attempts and ordinary Host fallback fail, keep Core available
// without rearming the same failed Slate activation on every system message.
class TabletHandoffRetryGate{
    bool blocked_{};
public:
    explicit constexpr TabletHandoffRetryGate(bool blocked=false)noexcept:blocked_(blocked){}
    constexpr DevicePosture Observe(DevicePosture posture)noexcept{
        if(posture==DevicePosture::Laptop)blocked_=false;
        return blocked_?DevicePosture::Unknown:posture;
    }
};
inline bool SessionUnlocked(){
    LPWSTR buffer{};DWORD bytes{};
    if(!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,WTS_CURRENT_SESSION,WTSSessionInfoEx,&buffer,&bytes))return false;
    struct Free{LPWSTR p;~Free(){WTSFreeMemory(p);}} free{buffer};
    if(bytes<sizeof(WTSINFOEXW))return false;
    const auto* info=reinterpret_cast<const WTSINFOEXW*>(buffer);
    return info->Level==1&&info->Data.WTSInfoExLevel1.SessionState==WTSActive&&info->Data.WTSInfoExLevel1.SessionFlags==WTS_SESSIONSTATE_UNLOCK;
}
// The metric is an OEM-reported posture, not proof of physical keyboard
// attachment or support for dynamic conversion. Only expose a diagnostic
// for an integrated, ready touch digitizer.
constexpr DevicePosture ClassifyPosture(int digitizer,int slate,POWER_PLATFORM_ROLE role=PlatformRoleUnspecified)noexcept{
    if(role==PlatformRoleDesktop||role==PlatformRoleWorkstation)return DevicePosture::Unknown;
    if((digitizer&(NID_INTEGRATED_TOUCH|NID_READY))!=(NID_INTEGRATED_TOUCH|NID_READY))
        return DevicePosture::Unknown;
    return slate==0?DevicePosture::Slate:DevicePosture::Laptop;
}
inline DevicePosture ReadDevicePosture()noexcept{
    static const auto role=PowerDeterminePlatformRoleEx(POWER_PLATFORM_ROLE_V2);
    return ClassifyPosture(GetSystemMetrics(SM_DIGITIZER),GetSystemMetrics(SM_CONVERTIBLESLATEMODE),role);
}
constexpr bool IsPostureNotification(std::wstring_view name)noexcept{
    return name==L"ConvertibleSlateMode";
}
// Lock and suspend are temporary pauses, not terminal revocations. The Core
// keeps its supervisor alive, suppresses new feature starts, and revalidates
// the interactive desktop before resuming. Logoff/disconnect remain terminal.
constexpr bool PausesPostureSession(UINT msg,WPARAM event)noexcept{
    return (msg==WM_WTSSESSION_CHANGE&&event==WTS_SESSION_LOCK)||
        (msg==WM_POWERBROADCAST&&event==PBT_APMSUSPEND);
}
constexpr bool ResumesPostureSession(UINT msg,WPARAM event)noexcept{
    return (msg==WM_WTSSESSION_CHANGE&&event==WTS_SESSION_UNLOCK)||
        (msg==WM_POWERBROADCAST&&(event==PBT_APMRESUMEAUTOMATIC||event==PBT_APMRESUMESUSPEND));
}
constexpr bool RevokesPostureSession(UINT msg,WPARAM event)noexcept{
    return msg==WM_WTSSESSION_CHANGE&&(event==WTS_SESSION_LOGOFF||
        event==WTS_CONSOLE_DISCONNECT||event==WTS_REMOTE_DISCONNECT);
}
class DevicePostureState {
    DevicePosture current_=DevicePosture::Unknown;
public:
    DevicePosture Current()const noexcept{return current_;}
    bool Update(DevicePosture next)noexcept{
        const bool changed=current_!=next;current_=next;return changed;
    }
};
}