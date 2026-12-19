#pragma once
#include "touchpad_state.h"
namespace touchtoys::input {
struct MouseStickConfig {
    bool enabled{},shake=true;
    double size=80,opacity=.75;
    std::optional<POINT> position;
    BallBinding tap;
    explicit MouseStickConfig(bool right=false) {tap.enabled=true;tap.custom={CustomKind::Shortcut,{}, {WORD(right?0x202:0x201)}};}
};
struct StickPoint {double x{},y{};};
class MouseStick {
    std::map<UINT32,StickPoint> contacts_;
    double x_{},y_{},size_=80,dx_{},dy_{},cx_{},cy_{},distance_{};
    bool editing_{},invalid_{},moved_{},centerTap_{};
    uint64_t began_{};
    void Baseline() {
        auto a=contacts_.begin()->second,b=std::next(contacts_.begin())->second;
        cx_=(a.x+b.x)/2;cy_=(a.y+b.y)/2;distance_=std::hypot(a.x-b.x,a.y-b.y);
    }
public:
    double X() const noexcept{return x_;}double Y() const noexcept{return y_;}
    double Size() const noexcept{return size_;}
    double DX() const noexcept{return dx_;}double DY() const noexcept{return dy_;}
    bool Active() const noexcept{return !contacts_.empty();}
    bool Contains(UINT32 id) const{return contacts_.contains(id);}
    bool Moving() const noexcept{return !editing_&&contacts_.size()==1&&(dx_||dy_);}
    void Geometry(double x,double y,double size){x_=x;y_=y;size_=std::clamp(size,32.,160.);}
    void Reset(){contacts_.clear();dx_=dy_=0;editing_=invalid_=moved_=centerTap_=false;}
    // Return a single center-tap event only after the entire sequence is released.
    bool Feed(UINT msg,UINT32 id,double x,double y,uint64_t now) {
        if(!std::isfinite(x)||!std::isfinite(y)){Reset();return false;}
        if(msg==WM_POINTERDOWN) {
            if(Contains(id)) return false;
            if(!Active()) {
                const double len=std::hypot(x-x_,y-y_);
                if(len>size_/2) return false;
                began_=now;editing_=invalid_=moved_=false;centerTap_=len<size_*.25;
            }
            if(contacts_.size()>=256){invalid_=editing_=true;dx_=dy_=0;return false;}
            contacts_[id]={x,y};
            if(contacts_.size()>=2){editing_=true;dx_=dy_=0;if(contacts_.size()==2&&!invalid_) Baseline();else invalid_=true;}
            return false;
        }
        if(!Contains(id)) return false;
        contacts_[id]={x,y};
        if(msg==WM_POINTERUPDATE) {
            if(editing_&&contacts_.size()==2&&!invalid_) {
                auto a=contacts_.begin()->second,b=std::next(contacts_.begin())->second;
                const double cx=(a.x+b.x)/2,cy=(a.y+b.y)/2,d=std::hypot(a.x-b.x,a.y-b.y);
                x_+=cx-cx_;y_+=cy-cy_;
                if(distance_>10) size_=std::clamp(size_*d/distance_,32.,160.);
                Baseline();
            } else if(!editing_) {
                const double dx=x-x_,dy=y-y_,len=std::hypot(dx,dy);
                if(len>6) moved_=true;
                dx_=len<6?0:dx/std::max(size_/2,len);dy_=len<6?0:dy/std::max(size_/2,len);
            }
        } else if(msg==WM_POINTERUP) {
            if(!editing_ && std::hypot(x-x_,y-y_)>6) moved_=true;
            contacts_.erase(id);dx_=dy_=0;
            if(!Active()) {const bool tap=!editing_&&!moved_&&centerTap_&&now>=began_&&now-began_<=600;Reset();return tap;}
        }
        return false;
    }
};
class StickMotion {
    double x_{},y_{};
public:
    void Reset() noexcept{x_=y_=0;}
    POINT Step(double dx,double dy,double scale,uint64_t elapsed) noexcept {
        const double factor=12*scale*std::min(double(elapsed),50.)/16;
        x_+=dx*factor;y_+=dy*factor;
        const LONG x=LONG(x_),y=LONG(y_);x_-=x;y_-=y;return {x,y};
    }
};
}
