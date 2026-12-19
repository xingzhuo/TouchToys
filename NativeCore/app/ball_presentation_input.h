#pragma once
#include "../input/ball_gesture.h"
#include "../input/ball_motion.h"
#include <functional>
#include "../ipc/ui_runtime.h"
namespace touchtoys::app {
// The original C++ gesture state machine; this acceptance adapter permits
// ONLY visual Move/Wheel actions. No dispatch, input injection or persistence.
class BallPresentationInput {
    input::BallGesture gesture_;
    input::BallMomentum momentum_;
    uint64_t momentumDue_{};
    void ResetMomentum(POINT p,uint64_t now)noexcept{momentum_.Reset(p,now);momentumDue_=0;}
    input::BallConfig config_;
    RECT area_{};
    double scale_=1;
    uint32_t sequence_{};
    bool active_{},two_{};
    POINT twoStart_{},twoOrigin_{};
    // Optional production monitor resolver; tests can supply deterministic geometry.
    std::function<std::pair<RECT,double>(POINT)> monitor_;
    void Emit(int slot){
        if(slot<0||slot>=int(config_.actions.size()))return;
        const auto& action=config_.actions[slot];
        if(!action.enabled)return;
        if(action.command==L"Move")gesture_.EnterMove();
        else if(action.command==L"Wheel")gesture_.OpenWheel(area_);
    }
    void Constrain(){
        auto center=gesture_.Center();
        if(monitor_){
            auto [area,scale]=monitor_(center);
            if(area.right>area.left&&area.bottom>area.top&&std::isfinite(scale)&&scale>0){area_=area;scale_=scale;}
        }
        gesture_.Position(input::BallConstrain(center,area_,scale_),scale_);
    }
public:
    void Start(const input::BallConfig& config,POINT center,RECT area,double scale,std::function<std::pair<RECT,double>(POINT)> monitor={}){
        config_=config;area_=area;scale_=scale;monitor_=std::move(monitor);sequence_=0;two_=false;gesture_.Configure(config_);gesture_.Position(center,scale_);ResetMomentum(center,0);active_=true;
    }
    void Stop()noexcept{active_=false;two_=false;gesture_.Cancel();ResetMomentum(gesture_.Center(),0);sequence_=0;monitor_={};}
    bool Active()const noexcept{return active_;}
    std::optional<uint64_t> Deadline()const noexcept{
        if(!active_)return {};
        auto due=gesture_.NextDeadline();
        if(momentum_.Active()&&(!due||momentumDue_<*due))due=momentumDue_;
        return due;
    }
    void Tick(uint64_t now){
        if(!active_)return;
        gesture_.Tick(now,[this](int slot){Emit(slot);});
        if(!momentum_.Active()||now<momentumDue_)return;
        if(two_||!gesture_.Idle()){ResetMomentum(gesture_.Center(),now);return;}
        auto p=gesture_.Center();auto delta=momentum_.Step(now);
        p.x+=delta.x;p.y+=delta.y;
        gesture_.Position(p,scale_);Constrain();
        const auto bounded=gesture_.Center();
        if(bounded.x!=p.x||bounded.y!=p.y)ResetMomentum(bounded,now);
        momentumDue_=momentum_.Active()?now+16:0;
    }
    ipc::UiRuntimeReply Snapshot()const{
        return ipc::BallVisualReply(gesture_.Center(),gesture_.Pressed()||two_,gesture_.Moving()||two_,gesture_.Wheel(),gesture_.Selected());
    }
    bool Apply(ipc::BallPointerSample sample,uint64_t now,uint32_t doubleClick){
        if(!active_||sample.sequence<=sequence_)return false;
        sequence_=sample.sequence;
        POINT p{sample.x,sample.y};
        auto emit=[this](int slot){Emit(slot);};
        // A second contact cancels pending taps/hold/wheel before they can emit.
        if(sample.phase==uint32_t(ipc::BallPointerPhase::TwoBegin)){
            if(two_||!gesture_.Pressed())return false;
            gesture_.Cancel();ResetMomentum(p,now);two_=true;twoStart_=p;twoOrigin_=gesture_.Center();return true;
        }
        if(two_){
            if(sample.phase==uint32_t(ipc::BallPointerPhase::TwoMove)||sample.phase==uint32_t(ipc::BallPointerPhase::TwoEnd)){
                gesture_.Position({twoOrigin_.x+p.x-twoStart_.x,twoOrigin_.y+p.y-twoStart_.y},scale_);
                Constrain();if(sample.phase==uint32_t(ipc::BallPointerPhase::TwoEnd))two_=false;
                return true;
            }
            if(sample.phase==uint32_t(ipc::BallPointerPhase::Cancel)){two_=false;gesture_.Cancel();return true;}
            return false;
        }
        if(sample.phase>=5)return false;
        // A new contact or cancellation supersedes an inertial animation,
        // even if a timer tick is already queued on the owner thread.
        if(sample.phase==uint32_t(ipc::BallPointerPhase::Down))ResetMomentum(p,now);
        if(sample.phase==uint32_t(ipc::BallPointerPhase::Cancel)){
            gesture_.Cancel();ResetMomentum(gesture_.Center(),now);return true;
        }
        Tick(now);
        switch(static_cast<ipc::BallPointerPhase>(sample.phase)){
        case ipc::BallPointerPhase::Down:
            if(gesture_.Pressed())return false;
            return gesture_.Down(p,now,emit);
        case ipc::BallPointerPhase::Move:
            if(!gesture_.Pressed())return false;
            gesture_.Move(p,emit);if(gesture_.Moving()){momentum_.Sample(p,now);Constrain();}return true;
        case ipc::BallPointerPhase::Up:{
            if(!gesture_.Pressed())return false;
            const bool dragged=gesture_.Moving();
            gesture_.Up(p,now,doubleClick,emit);
            if(!gesture_.Wheel())Constrain();
            if(dragged){momentum_.Sample(p,now);momentum_.Release(now,scale_);}
            momentumDue_=momentum_.Active()?now+16:0;
            return true;
        }
        case ipc::BallPointerPhase::Cancel:
            gesture_.Cancel();return true;
        default:return false;
        }
    }
};
}