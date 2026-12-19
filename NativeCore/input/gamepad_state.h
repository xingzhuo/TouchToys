#pragma once
#include "ball_gesture.h"
#include "app_identity.h"
#include "gamepad_wake.h"
#include <map>
#include <vector>
namespace touchtoys::input {
enum class GamepadShape {Circle,Square,Rounded,Stick,DPad};
struct GamepadControl {
    std::wstring name=L"Button";
    GamepadShape shape=GamepadShape::Circle;
    double width=72,height=72,radius=16,opacity=1,idleOpacity=.45;
    unsigned background=0x141414,outline=0xffffff,center=0xffffff;
    std::optional<POINT> position;
    RECT oldWork{};
    BallBinding action,appearance,centerTap,centerDouble;
    std::array<BallBinding,8> directions;
    GamepadControl() {
        const std::array<std::vector<WORD>,8> keys{{{'W'},{'W','D'},{'D'},{'D','S'},{'S'},{'S','A'},{'A'},{'A','W'}}};
        for(size_t i=0;i<8;++i){directions[i].enabled=true;directions[i].custom={CustomKind::Shortcut,{},keys[i]};}
    }
    bool Directional()const noexcept{return shape==GamepadShape::Stick||shape==GamepadShape::DPad;}
};
struct GamepadShieldConfig {bool enabled{};double width=900,height=360;std::optional<POINT> position;};
struct GamepadLayout {std::wstring name=L"Default",target;bool scanCodes{};std::vector<GamepadControl> controls;std::vector<GamepadShieldConfig> shields;};
struct GamepadConfig {
    bool enabled{},autoEnglish=true,slide=true,fastRepeat=true,showSelector{};
    size_t active{};
    GamepadControl selector;
    std::vector<GamepadLayout> layouts;
    GamepadConfig(){
        selector.shape=GamepadShape::Rounded;selector.width=160;selector.height=48;
        GamepadLayout l;GamepadControl stick;stick.shape=GamepadShape::Stick;stick.width=stick.height=180;stick.name=L"Joystick";
        l.controls.push_back(stick);
        for(WORD key:{WORD(VK_SPACE),WORD('E')}){GamepadControl b;b.name=key==VK_SPACE?L"1":L"2";b.action.enabled=true;b.action.custom={CustomKind::Shortcut,{}, {key}};l.controls.push_back(std::move(b));}
        layouts.push_back(std::move(l));
    }
};
inline size_t GamepadLayoutIndex(const GamepadConfig& c,const std::vector<std::wstring>& ids,bool profilesAvailable){
    if(c.layouts.empty())return 0;
    const int match=SelectProfile(c.layouts,ids,profilesAvailable);
    if(match>=0)return size_t(match);
    const size_t active=std::min(c.active,c.layouts.size()-1);
    if(c.layouts[active].target.empty())return active;
    for(size_t i=0;i<c.layouts.size();++i)if(c.layouts[i].target.empty())return i;
    return active;
}
inline double GamepadReflow(double pos,double oldOrigin,double oldLength,double origin,double length,double extent) noexcept{
    const double range=std::max(0.,length-extent);
    if(oldLength<=0)return std::clamp(pos,origin,origin+range);
    return origin+std::clamp((pos-oldOrigin)/std::max(1.,oldLength-extent),0.,1.)*range;
}
inline int GamepadDirection(const GamepadControl& c,double x,double y) noexcept {
    if(c.shape==GamepadShape::DPad){
        if(x<0||y<0||x>=c.width||y>=c.height)return -1;
        const int col=int(x*3/c.width),row=int(y*3/c.height);
        return col==1&&row==0?0:col==2&&row==1?2:col==1&&row==2?4:col==0&&row==1?6:-1;
    }
    if(c.shape==GamepadShape::Stick){
        x-=c.width/2;y-=c.height/2;
        return std::hypot(x,y)<c.width*.12?-1:BallDirection(x,y);
    }
    return x>=0&&y>=0&&x<c.width&&y<c.height?0:-1;
}
inline bool GamepadBound(const BallBinding& b) noexcept{return b.enabled&&(!b.command.empty()||b.custom.Valid());}
enum class GamepadEventKind {Release,Activate,CenterTap,CenterDouble};
struct GamepadEvent {GamepadEventKind kind;size_t slot;int direction=-1;};
class GamepadState {
    struct Contact {size_t initial,slot;int dir=-1;double sx,sy;bool center{},moved{};};
    struct Pending {uint64_t at;};
    const GamepadLayout* layout_{};
    bool slide_=true;
    std::map<UINT32,Contact> contacts_;
    std::map<size_t,Pending> pending_;
    static constexpr size_t None=size_t(-1);
    bool Valid(size_t i)const{return layout_&&i<layout_->controls.size();}
    bool Busy(size_t i,UINT32 except)const{
        for(const auto& [id,c]:contacts_)if(id!=except&&(c.initial==i||c.slot==i))return true;
        return false;
    }
    template<class Emit> void Change(Contact& c,size_t slot,int dir,Emit emit){
        if(c.slot==slot&&c.dir==dir)return;
        if(c.dir>=0&&Valid(c.slot))emit(GamepadEvent{GamepadEventKind::Release,c.slot,c.dir});
        c.slot=slot;c.dir=dir;
        if(dir>=0&&Valid(slot))emit(GamepadEvent{GamepadEventKind::Activate,slot,dir});
    }
public:
    template<class Emit> void Cancel(Emit emit){
        for(auto& [id,c]:contacts_)Change(c,None,-1,emit);
        contacts_.clear();pending_.clear();
    }
    template<class Emit> void Configure(const GamepadLayout& l,bool slide,Emit emit){Cancel(emit);layout_=&l;slide_=slide;}
    std::optional<uint64_t> NextDeadline()const noexcept{
        std::optional<uint64_t> result;
        for(const auto& item:pending_)EarlierWake(result,item.second.at+400);
        return result;
    }
    template<class Emit> void Tick(uint64_t now,Emit emit){
        for(auto it=pending_.begin();it!=pending_.end();){
            if(now>=it->second.at&&now-it->second.at>=400){auto slot=it->first;it=pending_.erase(it);if(Valid(slot)&&GamepadBound(layout_->controls[slot].centerTap))emit(GamepadEvent{GamepadEventKind::CenterTap,slot});}
            else ++it;
        }
    }
    template<class Emit> bool Down(UINT32 id,size_t slot,double x,double y,uint64_t now,Emit emit){
        if(!Valid(slot)||contacts_.contains(id)||Busy(slot,id)||contacts_.size()>=64)return false;
        Tick(now,emit);const auto& control=layout_->controls[slot];
        Contact c{slot,slot,-1,x,y,control.shape==GamepadShape::Stick&&std::hypot(x-control.width/2,y-control.height/2)<=control.width*.18,false};
        auto& contact=contacts_.emplace(id,c).first->second;
        Change(contact,slot,GamepadDirection(control,x,y),emit);return true;
    }
    template<class Emit> void Move(UINT32 id,size_t hit,double x,double y,Emit emit){
        auto it=contacts_.find(id);if(it==contacts_.end())return;
        auto& c=it->second;const auto& initial=layout_->controls[c.initial];
        if(initial.Directional()){
            if(std::abs(x-c.sx)+std::abs(y-c.sy)>8)c.moved=true;
            Change(c,c.initial,GamepadDirection(initial,x,y),emit);
        }else if(slide_){
            if(!Valid(hit)||layout_->controls[hit].Directional()||Busy(hit,id))hit=None;
            Change(c,hit,hit==None?-1:0,emit);
        }
    }
    template<class Emit> void Up(UINT32 id,uint64_t now,Emit emit){
        auto it=contacts_.find(id);if(it==contacts_.end())return;
        auto c=it->second;Change(it->second,None,-1,emit);contacts_.erase(it);
        if(!c.center||c.moved||!Valid(c.initial))return;
        const auto& control=layout_->controls[c.initial];
        Tick(now,emit);
        if(GamepadBound(control.centerDouble)){
            auto prior=pending_.find(c.initial);
            if(prior!=pending_.end()){pending_.erase(prior);emit(GamepadEvent{GamepadEventKind::CenterDouble,c.initial});}
            else pending_[c.initial]={now};
        }else if(GamepadBound(control.centerTap))emit(GamepadEvent{GamepadEventKind::CenterTap,c.initial});
    }
};
namespace XboxBindingTiming {
inline constexpr unsigned DefaultHoldMs=600;
inline constexpr unsigned MaxScheduledHoldMs=5000;
inline constexpr unsigned ChordPrefixSettleMs=140;
inline constexpr unsigned DoubleClickGapMs=350;
inline constexpr unsigned TapMaxHoldMs=600;
}
enum class XboxTrigger {Press,LongPress,DoubleClick};
struct XboxBinding {uint32_t mask{};XboxTrigger trigger{};double holdMs=XboxBindingTiming::DefaultHoldMs;bool cancelOnRelease{};std::optional<bool> confirmWithA;BallBinding action;};
inline uint32_t XboxButtons(WORD buttons,BYTE left,BYTE right) noexcept{return buttons|(left>=30?0x10000u:0)|(right>=30?0x20000u:0);}
inline bool XboxMatches(uint32_t mask,uint32_t current) noexcept{return mask&&(current&mask)==mask;}
enum class XboxEventKind {Invoke,Release};
struct XboxEvent {XboxEventKind kind;size_t binding;};
class XboxState {
    struct Slot {bool down{},fired{},blocked{},held{};uint64_t start{};std::optional<uint64_t> release;};
    std::vector<Slot> slots_;
    bool neutral_{};
public:
    std::optional<uint64_t> NextDeadline(const std::vector<XboxBinding>& bindings)const noexcept{
        std::optional<uint64_t> result;
        if(!neutral_||slots_.size()!=bindings.size())return result;
        for(size_t i=0;i<slots_.size();++i){
            const auto& s=slots_[i];const auto& b=bindings[i];
            if(!s.down||s.fired||s.blocked||!GamepadBound(b.action))continue;
            uint64_t delay{};
            if(b.trigger==XboxTrigger::LongPress)delay=uint64_t(std::ceil(std::clamp(b.holdMs,0.,double(XboxBindingTiming::MaxScheduledHoldMs))));
            else if(b.trigger==XboxTrigger::Press)delay=XboxBindingTiming::ChordPrefixSettleMs;
            else continue;
            const auto due=s.start+delay;if(!result||due<*result)result=due;
        }
        return result;
    }
    template<class Emit> void Reset(Emit emit){
        for(size_t i=0;i<slots_.size();++i)if(slots_[i].held)emit(XboxEvent{XboxEventKind::Release,i});
        slots_.clear();neutral_=false;
    }
    template<class Emit> void Feed(const std::vector<XboxBinding>& bindings,uint32_t buttons,bool sticksNeutral,bool allowed,bool navigation,uint64_t now,Emit emit){
        if(!allowed||navigation){Reset(emit);return;}
        if(slots_.size()!=bindings.size()){Reset(emit);slots_.resize(bindings.size());}
        if(!neutral_){if(!buttons&&sticksNeutral)neutral_=true;return;}
        for(size_t i=0;i<bindings.size();++i){
            const auto& b=bindings[i];auto& s=slots_[i];
            if(!GamepadBound(b.action)||!b.mask)continue;
            const bool down=XboxMatches(b.mask,buttons);
            bool prefix=false,superset=false;
            for(size_t j=0;j<bindings.size();++j)if(j!=i&&GamepadBound(bindings[j].action)&&bindings[j].mask!=b.mask&&XboxMatches(b.mask,bindings[j].mask)){
                prefix=true;superset|=XboxMatches(bindings[j].mask,buttons);
            }
            auto fire=[&]{s.fired=true;s.held=b.trigger==XboxTrigger::LongPress&&b.cancelOnRelease;emit(XboxEvent{XboxEventKind::Invoke,i});};
            if(down&&!s.down){s.down=true;s.fired=s.blocked=false;s.start=now;}
            if(down&&superset&&b.trigger!=XboxTrigger::DoubleClick)s.blocked=true;
            if(down&&!s.fired&&!s.blocked){
                if(b.trigger==XboxTrigger::Press&&(!prefix||now-s.start>=XboxBindingTiming::ChordPrefixSettleMs))fire();
                else if(b.trigger==XboxTrigger::LongPress&&now-s.start>=b.holdMs)fire();
                else if(b.trigger==XboxTrigger::DoubleClick&&s.release&&now>=*s.release&&now-*s.release<=XboxBindingTiming::DoubleClickGapMs){s.release.reset();fire();}
            }
            if(!down&&s.down){
                if(s.held)emit(XboxEvent{XboxEventKind::Release,i});
                if(!s.fired&&!s.blocked&&b.trigger==XboxTrigger::Press)fire();
                if(b.trigger==XboxTrigger::DoubleClick&&!s.fired&&now-s.start<XboxBindingTiming::TapMaxHoldMs)s.release=now;else s.release.reset();
                s.down=s.fired=s.blocked=s.held=false;
            }
        }
    }
};
}
