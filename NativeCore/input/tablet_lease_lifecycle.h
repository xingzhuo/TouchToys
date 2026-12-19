#pragma once
#include <cstdint>
namespace touchtoys::input {
enum class TabletLeaseOutcome { Running,Restored,Failed,RestoreFailed };
class TabletLeaseLifecycle {
    bool attempted_{};
    TabletLeaseOutcome outcome_{TabletLeaseOutcome::Running};
    uint64_t lastPulse_{};
    template<class Device>static bool Enable(Device& device)noexcept{try{return device.Enable();}catch(...){return false;}}
    template<class Device>static bool Disable(Device& device)noexcept{try{return device.Disable();}catch(...){return false;}}
public:
    explicit TabletLeaseLifecycle(uint64_t now):lastPulse_(now){}
    bool Attempted()const noexcept{return attempted_;}
    template<class Device>TabletLeaseOutcome Finish(Device& device,bool failed=false)noexcept{
        if(outcome_!=TabletLeaseOutcome::Running)return outcome_;
        if(attempted_){
            for(unsigned i=0;i<3;++i)if(Enable(device)){attempted_=false;break;}
            if(attempted_)return outcome_=TabletLeaseOutcome::RestoreFailed;
        }
        return outcome_=failed?TabletLeaseOutcome::Failed:TabletLeaseOutcome::Restored;
    }
    template<class Device>TabletLeaseOutcome Step(Device& device,uint64_t now,bool pulse,bool ownerAlive,bool stop,bool wanted,bool safe)noexcept{
        if(outcome_!=TabletLeaseOutcome::Running)return outcome_;
        if(now<lastPulse_||!ownerAlive||stop||!safe||now-lastPulse_>5000)return Finish(device);
        if(pulse)lastPulse_=now;
        if(wanted&&!attempted_){
            attempted_=true;
            if(!Disable(device))return Finish(device,true);
        }else if(!wanted&&attempted_){
            if(!Enable(device))return Finish(device,true);
            attempted_=false;
        }
        return TabletLeaseOutcome::Running;
    }
};
}