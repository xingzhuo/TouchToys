#pragma once
#include "core_config_watch.h"
#include "posture_supervisor_policy.h"
namespace touchtoys::app {
// Configuration grants availability only, within a separately verified
// supervisor session. No implicit reauthorization after lock/suspend/fault.
class ConfiguredPosturePolicy {
    PostureSupervisorPolicy policy_;
    CoreTabletSetting setting_=CoreTabletSetting::Unavailable;
    bool authorized_{},sessionSafe_{},everAuthorized_{};
    DevicePosture posture_=DevicePosture::Unknown;
public:
    bool Authorize(bool verifiedHardware,bool safeSession)noexcept{
        if(everAuthorized_||!verifiedHardware||!safeSession||policy_.Phase()!=FeaturePhase::Dormant)return false;
        everAuthorized_=authorized_=sessionSafe_=true;policy_.Session(true);return true;
    }
    void Configuration(CoreTabletSetting setting)noexcept{
        setting_=setting;
        if(setting==CoreTabletSetting::Disabled||setting==CoreTabletSetting::Unavailable)policy_.Disarm();
    }
    void Posture(DevicePosture posture)noexcept{posture_=posture;policy_.Posture(posture);}
    void Session(bool safe)noexcept{
        sessionSafe_=safe;
        if(!safe)authorized_=false;
        policy_.Session(safe);
    }
    void Close()noexcept{authorized_=false;policy_.Disarm();}
    FeaturePhase Phase()const noexcept{return policy_.Phase();}
    CoreTabletSetting Setting()const noexcept{return setting_;}
    bool LaunchCandidate()const noexcept{return Phase()==FeaturePhase::Dormant&&authorized_&&sessionSafe_&&setting_==CoreTabletSetting::Enabled&&posture_==DevicePosture::Slate;}
    bool CancelStart()noexcept{return policy_.CancelStart();}
    bool Ready()noexcept{return policy_.Ready();}
    bool Exited(bool clean)noexcept{return policy_.Exited(clean);}
    void Fault()noexcept{authorized_=false;policy_.Fault();}
    FeatureCommand Reconcile()noexcept{
        if(policy_.Phase()==FeaturePhase::Dormant){
            if(!authorized_||!sessionSafe_||setting_!=CoreTabletSetting::Enabled)return FeatureCommand::None;
            if(!policy_.Armed()&&!policy_.Arm(true,true))return FeatureCommand::None;
        }
        // A racing write blocks new launch but does not invalidate an already
        // active generation until its stable setting is actually unavailable/off.
        return policy_.Reconcile();
    }
};
}
