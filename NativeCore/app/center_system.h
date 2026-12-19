#pragma once
#include "center_controls.h"
#include "../input/brightness.h"
#include "../input/desktop_gate.h"
#include <winrt/Windows.Networking.Connectivity.h>
#include <winrt/Windows.Networking.NetworkOperators.h>
#include <winrt/Windows.System.Power.h>
#include "tablet_job_thread.h"
namespace touchtoys::app {
enum class CenterSwitch { Unknown,Off,On,Unavailable,Busy };
inline CenterSwitch RotationState(DWORD flags)noexcept{
    // AR_DISABLED and AR_SUPPRESSED are state bits; hardware/no-sensor,
    // multi-monitor, remote session and docking limitations are unsupported.
    return (flags&0xfc)?CenterSwitch::Unavailable:(flags&1)?CenterSwitch::On:CenterSwitch::Off;
}
inline CenterSwitch ReadRotation()noexcept{
    AR_STATE state{};
    return GetAutoRotationState(&state)?RotationState(DWORD(state)):CenterSwitch::Unknown;
}
inline CenterSwitch ReadEnergySaver()noexcept{
    using namespace winrt::Windows::System::Power;
    try{
        switch(PowerManager::EnergySaverStatus()){
        case EnergySaverStatus::On:return CenterSwitch::On;
        case EnergySaverStatus::Off:return CenterSwitch::Off;
        case EnergySaverStatus::Disabled:return CenterSwitch::Unavailable;
        default:return CenterSwitch::Unknown;
        }
    }catch(...){return CenterSwitch::Unknown;}
}
inline CenterSwitch HotspotState(winrt::Windows::Networking::NetworkOperators::TetheringOperationalState state)noexcept{
    using S=winrt::Windows::Networking::NetworkOperators::TetheringOperationalState;
    switch(state){case S::On:return CenterSwitch::On;case S::Off:return CenterSwitch::Off;case S::InTransition:return CenterSwitch::Busy;default:return CenterSwitch::Unknown;}
}
inline bool SwitchToggleAllowed(CenterSwitch value)noexcept{return value==CenterSwitch::On||value==CenterSwitch::Off;}
inline auto CenterTethering(){
    using namespace winrt::Windows::Networking::Connectivity;
    using M=winrt::Windows::Networking::NetworkOperators::NetworkOperatorTetheringManager;
    auto profile=NetworkInformation::GetInternetConnectionProfile();
    return profile?M::CreateFromConnectionProfile(profile):M{nullptr};
}
struct HotspotRequest:CenterRequest {
    CenterSwitch value{CenterSwitch::Unknown};
    using CenterRequest::CenterRequest;
};
inline winrt::fire_and_forget ReadCenterHotspot(CenterCoroutineFrame<HotspotRequest> work){
    auto& request=work.request;bool ok=false;
    try{
        co_await winrt::resume_background();
        if(request->Live()){auto manager=CenterTethering();request->value=manager?HotspotState(manager.TetheringOperationalState()):CenterSwitch::Unavailable;ok=true;}
    }catch(...){}
    work.Finish(ok);co_return;
}
inline winrt::fire_and_forget ToggleCenterHotspot(CenterCoroutineFrame<CenterRequest> work){
    auto& request=work.request;
    using namespace winrt::Windows::Networking::NetworkOperators;
    bool ok=false;
    try{
        co_await winrt::resume_background();
        input::DesktopGate desktop;
        if(request->Live()&&desktop.CanInteract()){
            auto manager=CenterTethering();
            if(manager){
                auto state=HotspotState(manager.TetheringOperationalState());
                if(SwitchToggleAllowed(state)&&request->Live()&&desktop.CanInteract()){
                    NetworkOperatorTetheringOperationResult result{nullptr};
                    if(state==CenterSwitch::On)result=co_await manager.StopTetheringAsync();
                    else result=co_await manager.StartTetheringAsync();
                    ok=result&&result.Status()==TetheringOperationStatus::Success;
                }
            }
        }
    }catch(...){}
    work.Finish(ok);
}
inline int CenterBrightnessValue(int value)noexcept{return std::clamp(value,0,100);}
template<class Guard> std::optional<int> CenterBrightness(std::optional<int> target,Guard guard)noexcept{
    try{
        input::DisplayBrightness wmi;
        if(!guard()||!wmi.Open()||!guard())return {};
        if(target&&!wmi.Write(CenterBrightnessValue(*target),guard))return {};
        if(!guard())return {};
        return wmi.Read();
    }catch(...){return {};}
}
struct BrightnessRequest:CenterRequest{
    std::optional<int> level;
    using CenterRequest::CenterRequest;
};
// No raw UI owner or panel pointer crosses the worker lifetime; completion uses the detachable shared CenterWake. The worker shares
// the existing WMI adapter used by brightness gestures.
inline void RunCenterBrightness(WaitableJobThread& worker,std::shared_ptr<BrightnessRequest> request,std::optional<int> target)noexcept{
    if(!worker.Start([request,target]() noexcept{
            bool ok=false;
            try{
                input::DesktopGate desktop;
                auto guard=[&]{return request->Live()&&desktop.CanInteract();};
                input::DisplayBrightness wmi;
                if(guard()&&wmi.Open()&&guard()){
                    if(target)ok=wmi.Write(CenterBrightnessValue(*target),guard);
                    if(guard())request->level=wmi.Read();
                    if(!target)ok=request->level.has_value();
                }
            }catch(...){}
            request->Finish(ok);
        }))request->Finish(false);
}
}