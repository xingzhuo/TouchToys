#pragma once
#include "../input/ark_state.h"
#include "../input/ball_motion.h"
#include "../ipc/ui_runtime.h"
#include <functional>

namespace touchtoys::app {
// Native visual state for the original multi-window Ark. No action worker,
// persisted edits or external key holds are attached to this model.
class ArkPresentationInput {
    input::ArkState state_;
    input::ArkContactOwner owner_;
    input::BallMomentum momentum_;
    RECT area_{};
    double scale_=1;
    uint32_t sequence_{};
    uint64_t due_{};
    bool active_{},two_{};
    POINT twoStart_{},twoOrigin_{};
    std::function<std::pair<RECT,double>(POINT)> monitor_;
    void ResetMotion(POINT p,uint64_t now)noexcept{momentum_.Reset(p,now);due_=0;}
    void Event(input::ArkEvent event){
        // Only internal visual commands are handled; Acquire/Release are
        // state indicators, not permission to inject or hold any key.
        if(event.kind!=input::ArkEventKind::Invoke)return;
        const auto& profile=state_.Profile();
        const input::BallBinding* binding=nullptr;
        if(event.slot==-1&&event.gesture>=0&&event.gesture<5)binding=&profile.gestures[size_t(event.gesture)];
        else if(event.slot>=0&&size_t(event.slot)<profile.bubbles.size())binding=&profile.bubbles[size_t(event.slot)].action;
        if(binding&&binding->enabled){
            if(binding->command==L"ArkMenu")state_.ToggleMenu(scale_);
            else if(binding->command==L"ArkMove")state_.EnterMove();
        }
    }
    auto Emit(){return [this](input::ArkEvent event){Event(event);};}
    void Bound(){
        auto p=state_.Position();
        if(monitor_){
            auto [area,scale]=monitor_(p);
            if(area.right>area.left&&area.bottom>area.top&&std::isfinite(scale)&&scale>=.5&&scale<=8){area_=area;scale_=scale;}
        }
        const int d=std::max(1,int(std::ceil(state_.Profile().size*scale_)));
        state_.SetPosition(input::ArkBound(p,area_,d,d));
    }
    bool ValidSlot(int slot)const noexcept{
        return slot==-1||(slot>=0&&size_t(slot)<state_.Profile().bubbles.size());
    }
public:
    bool Start(const input::ArkProfile& profile,POINT position,RECT area,double scale,
        std::function<std::pair<RECT,double>(POINT)> monitor={}){
        Stop();
        if(!profile.enabled||!profile.target.empty()||profile.bubbles.size()>128||
            !std::isfinite(profile.size)||profile.size<16||profile.size>512||!std::isfinite(scale)||scale<.5||scale>8||
            area.right<=area.left||area.bottom<=area.top)return false;
        for(const auto& b:profile.bubbles)if(!std::isfinite(b.x)||!std::isfinite(b.y)||std::abs(b.x)>1000000||std::abs(b.y)>1000000)return false;
        area_=area;scale_=scale;monitor_=std::move(monitor);
        state_.Configure(profile,position,Emit());state_.InitializeFixed(scale_);Bound();active_=true;return true;
    }
    void Stop()noexcept{
        active_=two_=false;owner_.Reset();state_.Cancel([](input::ArkEvent){});ResetMotion(state_.Position(),0);sequence_=0;monitor_={};
    }
    bool Active()const noexcept{return active_;}
    const input::ArkState& State()const noexcept{return state_;}
    double Scale()const noexcept{return scale_;}
    ipc::UiRuntimeReply Reply()const{
        const auto& profile=state_.Profile();auto p=state_.Position();
        auto r=ipc::ArkPresentationReply(p,profile.bubbles.size(),false,false,false);
        r.state=uint8_t((state_.Expanded()?1:0)|(profile.allPinned?2:0)|((state_.Dragging()||two_)?4:0));
        ipc::ArkAppend(r.title,int16_t(state_.PressedSlot()));ipc::ArkAppend(r.title,int16_t(state_.Held()));
        for(size_t i=0;i<profile.bubbles.size();i++){
            const auto& b=profile.bubbles[i];auto pt=input::ArkBubblePosition(profile,b,p,scale_);
            ipc::ArkAppend(r.title,int32_t(pt.x));ipc::ArkAppend(r.title,int32_t(pt.y));r.title.push_back(char((b.pinned?1:0)|(state_.Visible(i)?2:0)));
        }
        return r;
    }
    std::optional<uint64_t> Deadline()const noexcept{
        if(!active_)return {};
        auto deadline=two_?std::optional<uint64_t>{}:state_.NextDeadline();
        if(momentum_.Active()&&(!deadline||due_<*deadline))deadline=due_;
        return deadline;
    }
    void Tick(uint64_t now){
        if(!active_)return;
        if(!two_)state_.Tick(now,scale_,Emit());
        if(!momentum_.Active()||now<due_)return;
        if(owner_.Busy()){ResetMotion(state_.Position(),now);return;}
        auto p=state_.Position(),delta=momentum_.Step(now);p.x+=delta.x;p.y+=delta.y;
        state_.SetPosition(p);Bound();
        auto bounded=state_.Position();if(bounded.x!=p.x||bounded.y!=p.y)ResetMotion(bounded,now);
        due_=momentum_.Active()?now+16:0;
    }
    bool Apply(int slot,ipc::BallPointerSample sample,uint64_t now,uint32_t doubleClick){
        if(!active_)return false;
        auto fail=[&]{Stop();return false;};
        if(!ValidSlot(slot)||!sample.sequence||sequence_==UINT32_MAX||sample.sequence!=sequence_+1||
            sample.phase<1||sample.phase>7||sample.x< -1000000||sample.x>1000000||sample.y< -1000000||sample.y>1000000)return fail();
        sequence_=sample.sequence;
        POINT p{sample.x,sample.y};
        using Phase=ipc::BallPointerPhase;auto phase=static_cast<Phase>(sample.phase);
        if(phase==Phase::Cancel){if(!owner_.Owns(slot))return fail();Stop();return true;}
        if(phase==Phase::Down){
            if(!owner_.Begin(slot))return fail();
            ResetMotion(p,now);
            if(!state_.Down(slot,p,scale_,now,Emit()))return fail();
            return true;
        }
        if(!owner_.Owns(slot))return fail();
        if(phase==Phase::TwoBegin){
            if(slot!=-1||two_||!state_.Pressed())return fail();
            state_.Cancel(Emit());two_=true;twoStart_=p;twoOrigin_=state_.Position();ResetMotion(p,now);return true;
        }
        if(two_){
            if(phase!=Phase::TwoMove&&phase!=Phase::TwoEnd)return fail();
            state_.SetPosition({twoOrigin_.x+p.x-twoStart_.x,twoOrigin_.y+p.y-twoStart_.y});Bound();
            if(phase==Phase::TwoEnd){two_=false;owner_.End(slot);}
            return true;
        }
        if(!state_.Pressed())return fail();
        if(phase==Phase::Move||phase==Phase::Up){
            state_.Move(p,scale_,Emit());
            if(slot==-1&&state_.Dragging()){momentum_.Sample(p,now);Bound();}
            if(phase==Phase::Up){
                owner_.End(slot);
                if(slot==-1&&state_.Dragging()){momentum_.Release(now,scale_);due_=momentum_.Active()?now+16:0;}
                state_.Up(now,doubleClick,Emit());Bound();
            }
            return true;
        }
        return fail();
    }
};
}
