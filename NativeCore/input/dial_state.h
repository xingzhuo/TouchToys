#pragma once
#include "ball_gesture.h"
#include <vector>
namespace touchtoys::input {
enum class DialPreset {Custom,Volume,Scroll,Zoom,Undo};
struct DialTool {
    std::wstring name;
    DialPreset preset{};
    BallBinding tap,cw,ccw;
};
inline BallBinding DialKeys(std::initializer_list<WORD> keys) {
    BallBinding b;b.enabled=true;b.custom={CustomKind::Shortcut,{},keys};return b;
}
struct DialConfig {
    double sensitivity=1,size=164,opacity=1,idleOpacity=.35,idleMs=3000,holdMs=200;
    bool mouse=true,sound{},moveOutline=true,hint=true,shake=true;
    unsigned outerColor=0,innerColor=0x3a3a3a;
    std::optional<POINT> position;
    std::vector<DialTool> tools;
    DialConfig() {
        for(auto [name,preset]:{std::pair{L"Volume",DialPreset::Volume},{L"Scroll",DialPreset::Scroll},{L"Zoom",DialPreset::Zoom},{L"Undo",DialPreset::Undo}}) {
            DialTool t;t.name=name;t.preset=preset;t.tap=DialKeys({VK_VOLUME_MUTE});t.cw.enabled=t.ccw.enabled=true;tools.push_back(std::move(t));
        }
    }
};
struct DialProfile {std::wstring target;DialConfig options;};
inline double DialUnits(double degrees,double sensitivity) noexcept{return degrees/15*std::clamp(sensitivity,.05,4.);}
inline double DialDelta(double previous,double next) noexcept {return std::fmod(next-previous+540,360.)-180;}
inline int DialIndex(double angle,int count) noexcept {return count<=0?0:std::min(count-1,int(std::fmod(std::fmod(angle+270,360.)+360,360.)/360*count));}
enum class DialEventKind {Rotate,Scroll,Tap,Changed};
struct DialEvent {DialEventKind kind;int tool{},direction{},steps{};LONG wheel{};};
class DialState {
    const DialConfig* config_;
    POINT center_{},origin_{},initial_{};
    bool pressed_{},inner_{},moving_{},held_{},menu_{},outerTap_{};
    uint64_t started_{},deadline_{};
    int tool_{},taps_{};
    double scale_=1,angle_{},remainder_{},pendingAngle_{},scrollRemainder_{};
    double Angle(POINT p) const noexcept{return std::atan2(double(p.y)-center_.y,double(p.x)-center_.x)*180/std::numbers::pi;}
    bool ValidTool() const noexcept{return tool_>=0&&size_t(tool_)<config_->tools.size();}
    template<class Emit> void FlushTap(Emit emit) {
        const int count=taps_;taps_=0;
        if(count>1){menu_=!menu_;emit(DialEvent{DialEventKind::Changed,tool_});}
        else if(count==1&&!outerTap_&&ValidTool()) emit(DialEvent{DialEventKind::Tap,tool_});
    }
public:
    explicit DialState(const DialConfig& c):config_(&c){}
    bool Pressed()const noexcept{return pressed_;}bool Moving()const noexcept{return moving_;}bool Inner()const noexcept{return inner_;}
    bool Menu()const noexcept{return menu_;}int Tool()const noexcept{return tool_;}double RotationAngle()const noexcept{return angle_;}
    POINT Center()const noexcept{return center_;}
    void Geometry(POINT center,double dpi) noexcept{center_=center;scale_=std::max(.1,dpi);}
    void Select(int tool) noexcept{tool_=std::clamp(tool,0,std::max(0,int(config_->tools.size())-1));}
    void Cancel() noexcept{pressed_=inner_=moving_=held_=menu_=false;taps_=0;remainder_=pendingAngle_=scrollRemainder_=0;}
    void BeginTwo() noexcept{pressed_=true;inner_=moving_=held_=true;taps_=0;pendingAngle_=remainder_=0;}
    void EndTwo() noexcept{pressed_=moving_=held_=false;}
    template<class Emit> void FlushRotation(Emit emit) {
        const double delta=pendingAngle_;pendingAngle_=0;
        if(!delta||!ValidTool())return;
        const auto& t=config_->tools[tool_];const int dir=delta>0?1:-1;
        if(!(dir>0?t.cw:t.ccw).enabled)return;
        if(t.preset==DialPreset::Scroll){
            scrollRemainder_-=DialUnits(delta,config_->sensitivity)*120;
            const LONG wheel=LONG(std::clamp(scrollRemainder_,-32767.,32767.));scrollRemainder_-=wheel;
            if(wheel)emit(DialEvent{DialEventKind::Scroll,tool_,dir,0,wheel});
        }else if(t.preset==DialPreset::Volume){
            int steps=std::clamp(int(std::lround(std::abs(DialUnits(delta,config_->sensitivity)))),1,8);
            emit(DialEvent{DialEventKind::Rotate,tool_,dir,steps});
        }
    }
    std::optional<uint64_t> NextDeadline(uint64_t now)const noexcept{
        std::optional<uint64_t> due;
        if(pressed_&&inner_&&!moving_&&!held_)
            due=started_+uint64_t(std::ceil(std::clamp(config_->holdMs,0.,3000.)));
        if(!pressed_&&taps_)due=deadline_;
        if(pendingAngle_){const auto rotation=now+25;if(!due||rotation<*due)due=rotation;}
        return due;
    }
    template<class Emit> void Tick(uint64_t now,Emit emit) {
        if(pressed_&&inner_&&!moving_&&!held_&&now>=started_&&double(now-started_)>=config_->holdMs){
            taps_=0;held_=menu_=true;emit(DialEvent{DialEventKind::Changed,tool_});
        }
        if(!pressed_&&taps_&&now>=deadline_)FlushTap(emit);
        FlushRotation(emit);
    }
    template<class Emit> bool Down(POINT p,uint64_t now,Emit emit) {
        if(pressed_)return false;
        Tick(now,emit);
        const double radius=std::hypot(double(p.x)-center_.x,double(p.y)-center_.y);
        if(radius>config_->size*.5*scale_*(menu_?1.5:1))return false;
        pressed_=true;moving_=held_=false;origin_=p;initial_=center_;started_=now;
        inner_=radius<std::min(70*config_->size/164,32.)*scale_;
        angle_=Angle(p);remainder_=pendingAngle_=scrollRemainder_=0;return true;
    }
    template<class Emit> void Move(POINT p,Emit emit) {
        if(!pressed_)return;
        const double dx=double(p.x)-origin_.x,dy=double(p.y)-origin_.y;
        if(inner_){
            if(!moving_&&std::max(std::abs(dx),std::abs(dy))<8*scale_)return;
            moving_=true;taps_=0;center_={initial_.x+LONG(dx),initial_.y+LONG(dy)};emit(DialEvent{DialEventKind::Changed,tool_});return;
        }
        if(!moving_&&std::max(std::abs(dx),std::abs(dy))<scale_)return;
        const double next=Angle(p),delta=DialDelta(angle_,next);angle_=next;
        if(menu_){if(std::abs(delta)<.2)return;moving_=true;Select(DialIndex(next,int(config_->tools.size())));emit(DialEvent{DialEventKind::Changed,tool_});return;}
        if(!ValidTool())return;
        const auto& t=config_->tools[tool_];
        if(t.preset==DialPreset::Volume||t.preset==DialPreset::Scroll){moving_=true;pendingAngle_+=delta;return;}
        remainder_+=delta*config_->sensitivity;
        if(std::abs(remainder_)<15)return;
        moving_=true;const int steps=std::clamp(int(remainder_/15),-8,8);remainder_-=steps*15;
        const int dir=steps>0?1:-1;if((dir>0?t.cw:t.ccw).enabled)emit(DialEvent{DialEventKind::Rotate,tool_,dir,std::abs(steps)});
    }
    template<class Emit> void Up(uint64_t now,uint32_t interval,Emit emit) {
        if(!pressed_)return;
        FlushRotation(emit);pressed_=false;
        if(!moving_&&!held_){
            if(menu_){taps_=0;menu_=false;emit(DialEvent{DialEventKind::Changed,tool_});}
            else {if(taps_&&outerTap_==inner_)taps_=0;outerTap_=!inner_;++taps_;deadline_=now+interval;if(taps_>1)FlushTap(emit);}
        }
        moving_=held_=false;
    }
};
}
