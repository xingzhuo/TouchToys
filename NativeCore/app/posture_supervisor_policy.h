#pragma once
#include "device_posture.h"
namespace touchtoys::app {
// Governs feature-process availability ONLY; no input-authorization semantics.
enum class FeaturePhase { Dormant, Starting, Active, Stopping, Blocked };
enum class FeatureCommand { None, Start, Stop };
class PostureSupervisorPolicy {
    FeaturePhase phase_=FeaturePhase::Dormant;
    bool armed_{},sessionSafe_{},verified_{};
    DevicePosture posture_=DevicePosture::Unknown;
public:
    FeaturePhase Phase()const noexcept{return phase_;}
    bool Armed()const noexcept{return armed_;}
    // Explicit opt-in and verified hardware, never merely a reported metric.
    bool Arm(bool verified,bool safe)noexcept{
        if(phase_!=FeaturePhase::Dormant||!verified||!safe)return false;
        verified_=verified;sessionSafe_=safe;armed_=true;return true;
    }
    void Posture(DevicePosture p)noexcept{posture_=p;}
    void Session(bool safe)noexcept{sessionSafe_=safe;if(!safe)armed_=false;}
    void Disarm()noexcept{armed_=false;}
    FeatureCommand Reconcile()noexcept{
        if(phase_==FeaturePhase::Dormant&&armed_&&verified_&&sessionSafe_&&posture_==DevicePosture::Slate){
            phase_=FeaturePhase::Starting;return FeatureCommand::Start;
        }
        if((phase_==FeaturePhase::Active||phase_==FeaturePhase::Starting)&&
            (!armed_||!sessionSafe_||posture_==DevicePosture::Laptop)){
            phase_=FeaturePhase::Stopping;return FeatureCommand::Stop;
        }
        return FeatureCommand::None;
    }
    bool CancelStart()noexcept{if(phase_!=FeaturePhase::Starting)return false;phase_=FeaturePhase::Dormant;return true;}
    bool Ready()noexcept{
        if(phase_!=FeaturePhase::Starting)return false;
        phase_=FeaturePhase::Active;return true;
    }
    bool Exited(bool clean)noexcept{
        if(phase_==FeaturePhase::Stopping&&clean){phase_=FeaturePhase::Dormant;return true;}
        Fault();return false;
    }
    void Fault()noexcept{armed_=false;phase_=FeaturePhase::Blocked;}
    // Blocked is deliberately terminal for this supervisor instance.
};
}