#pragma once
#include <windows.h>
#include <cstdint>
#include "posture_supervisor_policy.h"
#include <optional>
#include <cstring>
namespace touchtoys::app {
inline constexpr wchar_t CoreControlClass[]=L"TouchToys.Core.Control.v1";
inline constexpr wchar_t CoreFallbackHostEventName[]=L"Local\\TouchToys.Core.FallbackHost.v1";
inline constexpr ULONG_PTR CoreControlCopyId=0x54544331;
enum class CoreControlCommand:uint32_t{Status=1,Stop=2,DisableTabletMode=3,DormantStop=4,WakeResident=5,WakeResidentSettings=6,RequestStandby=7,WakeResidentUrl=8};
enum class CoreControlStatus:LRESULT{Unavailable=0,Dormant=1,Starting=2,Active=3,Stopping=4,Blocked=5,ExitRequested=6};
constexpr bool CoreFallbackSignalSet(HANDLE event)noexcept{return event&&WaitForSingleObject(event,0)==WAIT_OBJECT_0;}
constexpr CoreControlStatus CoreStatus(FeaturePhase phase,bool closing)noexcept{
    if(phase==FeaturePhase::Blocked)return CoreControlStatus::Blocked;
    if(closing)return CoreControlStatus::ExitRequested;
    switch(phase){
    case FeaturePhase::Dormant:return CoreControlStatus::Dormant;
    case FeaturePhase::Starting:return CoreControlStatus::Starting;
    case FeaturePhase::Active:return CoreControlStatus::Active;
    case FeaturePhase::Stopping:return CoreControlStatus::Stopping;
    default:return CoreControlStatus::Unavailable;
    }
}
constexpr bool CanManageDormant(CoreControlStatus status,bool safe,bool laptop,bool pending)noexcept{
    return status==CoreControlStatus::Dormant&&safe&&laptop&&!pending;
}
inline std::optional<CoreControlCommand> DecodeCoreControl(const COPYDATASTRUCT* data)noexcept{
    if(!data||data->dwData!=CoreControlCopyId||data->cbData!=sizeof(uint32_t)||!data->lpData)return {};
    uint32_t value{};std::memcpy(&value,data->lpData,sizeof(value));
    if(value>=1&&value<=8)return static_cast<CoreControlCommand>(value);
    return {};
}
}
