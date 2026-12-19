#pragma once
#include "../input/dial_state.h"
#include "../input/ball_motion.h"
#include "../ipc/ui_runtime.h"
#include <functional>
namespace touchtoys::app {
// Visual-only adapter. All action events are deliberately discarded.
class DialPresentationInput {
    input::DialConfig config_;
    input::DialState state_{config_};
    input::BallMomentum momentum_;
    RECT area_{};
    double scale_=1;
    uint64_t due_{};
    uint32_t sequence_{};
    bool active_{},two_{};
    POINT twoStart_{},twoOrigin_{};
    std::function<std::pair<RECT,double>(POINT)> monitor_;
    static void Ignore(input::DialEvent)noexcept{}
    void ResetMomentum(POINT p,uint64_t now)noexcept{momentum_.Reset(p,now);due_=0;}
    void Bound(){
        auto p=state_.Center();
        if(monitor_){
            auto [area,scale]=monitor_(p);
            if(area.right>area.left&&area.bottom>area.top&&std::isfinite(scale)&&scale>0){area_=area;scale_=scale;}
        }
        const LONG r=LONG(std::ceil(config_.size*scale_*.5));
        p.x=area_.right-area_.left>=2*r?std::clamp(p.x,area_.left+r,area_.right-r):area_.left+(area_.right-area_.left)/2;
        p.y=area_.bottom-area_.top>=2*r?std::clamp(p.y,area_.top+r,area_.bottom-r):area_.top+(area_.bottom-area_.top)/2;
        state_.Geometry(p,scale_);
    }
public:
    struct Visual {POINT center;bool pressed,inner,moving,menu;int tool;double angle;};
    void Start(const input::DialConfig& config,POINT center,RECT area,double scale,int tool,
        std::function<std::pair<RECT,double>(POINT)> monitor={}){
        Stop();config_=config;area_=area;scale_=scale;monitor_=std::move(monitor);
        state_.Geometry(center,scale_);state_.Select(tool);Bound();active_=true;
    }
    void Stop()noexcept{active_=two_=false;state_.Cancel();ResetMomentum(state_.Center(),0);sequence_=0;monitor_={};}
    bool Active()const noexcept{return active_;}
    Visual Snapshot()const noexcept{return {state_.Center(),state_.Pressed(),state_.Pressed()&&state_.Inner(),state_.Moving(),state_.Menu(),state_.Tool(),state_.RotationAngle()};}
    ipc::UiRuntimeReply Reply()const{auto s=Snapshot();return ipc::DialVisualReply(s.center,s.pressed,s.inner,s.moving,s.menu,s.tool,s.angle);}
    std::optional<uint64_t> Deadline(uint64_t now)const noexcept{
        if(!active_)return {};
        auto deadline=state_.NextDeadline(now);
        if(momentum_.Active()&&(!deadline||due_<*deadline))deadline=due_;
        return deadline;
    }
    void Tick(uint64_t now){
        if(!active_)return;
        state_.Tick(now,Ignore);
        if(!momentum_.Active()||now<due_)return;
        if(state_.Pressed()){ResetMomentum(state_.Center(),now);return;}
        auto p=state_.Center(),d=momentum_.Step(now);p.x+=d.x;p.y+=d.y;
        state_.Geometry(p,scale_);Bound();
        auto bounded=state_.Center();
        if(bounded.x!=p.x||bounded.y!=p.y)ResetMomentum(bounded,now);
        due_=momentum_.Active()?now+16:0;
    }
    bool Apply(ipc::BallPointerSample sample,uint64_t now,uint32_t doubleClick){
        if(!active_||!sample.sequence||sample.sequence<=sequence_||sample.phase<1||sample.phase>7||
            sample.x < -1000000||sample.x>1000000||sample.y < -1000000||sample.y>1000000)return false;
        sequence_=sample.sequence;POINT p{sample.x,sample.y};
        using Phase=ipc::BallPointerPhase;auto phase=static_cast<Phase>(sample.phase);
        if(phase==Phase::Cancel){state_.Cancel();two_=false;ResetMomentum(state_.Center(),now);return true;}
        if(phase==Phase::TwoBegin){
            if(two_||!state_.Pressed())return false;
            state_.Cancel();state_.BeginTwo();two_=true;twoStart_=p;twoOrigin_=state_.Center();ResetMomentum(p,now);return true;
        }
        if(two_){
            if(phase!=Phase::TwoMove&&phase!=Phase::TwoEnd)return false;
            state_.Geometry({twoOrigin_.x+p.x-twoStart_.x,twoOrigin_.y+p.y-twoStart_.y},scale_);Bound();
            if(phase==Phase::TwoEnd){two_=false;state_.EndTwo();}
            return true;
        }
        if(phase==Phase::Down){if(state_.Pressed())return false;ResetMomentum(p,now);}
        Tick(now);
        switch(phase){
        case Phase::Down:return state_.Down(p,now,Ignore);
        case Phase::Move:
            if(!state_.Pressed())return false;
            state_.Move(p,Ignore);
            if(state_.Inner()&&state_.Moving()){momentum_.Sample(p,now);Bound();}
            return true;
        case Phase::Up:{
            if(!state_.Pressed())return false;
            const bool dragged=state_.Inner()&&state_.Moving();
            state_.Up(now,doubleClick,Ignore);
            if(dragged){momentum_.Release(now,scale_);due_=momentum_.Active()?now+16:0;}
            return true;
        }
        default:return false;
        }
    }
};
}