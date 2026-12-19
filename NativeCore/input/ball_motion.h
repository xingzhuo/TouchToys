#pragma once
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace touchtoys::input {
class BallShake {
    double ax_{},ay_{},lastX_{},lastY_{};
    int axis_=-1,direction_{},reversals_{};
    uint64_t started_{},turn_{};
public:
    void Reset(double x,double y,uint64_t now) noexcept {
        ax_=lastX_=x;ay_=lastY_=y;axis_=-1;direction_=reversals_=0;started_=turn_=now;
    }
    bool Add(double x,double y,uint64_t now) noexcept {
        if(now<started_ || now<turn_ || now-started_>1000 || now-turn_>450) {Reset(x,y,now);return false;}
        if(axis_<0) {
            const double dx=x-ax_,dy=y-ay_;
            if(std::max(std::abs(dx),std::abs(dy))<24) return false;
            axis_=std::abs(dx)>std::abs(dy)?0:1;direction_=(axis_==0?dx:dy)>0?1:-1;
            lastX_=x;lastY_=y;turn_=now;return false;
        }
        const double delta=axis_==0?x-lastX_:y-lastY_;
        if((direction_>0 && delta>0)||(direction_<0 && delta<0)) {lastX_=x;lastY_=y;return false;}
        if(std::abs(delta)<24) return false;
        direction_=-direction_;lastX_=x;lastY_=y;turn_=now;
        if(++reversals_<3) return false;
        Reset(x,y,now);return true;
    }
};
class BallMomentum {
    POINT last_{};
    uint64_t at_{},tick_{};
    double vx_{},vy_{},carryX_{},carryY_{};
    bool moving_{};
public:
    void Reset(POINT p,uint64_t now) noexcept {
        last_=p;at_=tick_=now;vx_=vy_=carryX_=carryY_=0;moving_=false;
    }
    void Sample(POINT p,uint64_t now) noexcept {
        if(now<at_) {Reset(p,now);return;}
        if(p.x==last_.x && p.y==last_.y) return;
        double dt=std::max(.008,double(now-at_)/1000);
        vx_=.45*vx_+.55*(double(p.x)-last_.x)/dt;
        vy_=.45*vy_+.55*(double(p.y)-last_.y)/dt;
        at_=now;last_=p;
    }
    void Release(uint64_t now,double scale) noexcept {
        if(now<at_ || now-at_>100) {vx_=vy_=0;}
        const double limit=1500*scale;
        vx_=std::clamp(vx_,-limit,limit);vy_=std::clamp(vy_,-limit,limit);
        tick_=now;moving_=std::abs(vx_)+std::abs(vy_)>15;
    }
    bool Active() const noexcept {return moving_;}
    POINT Step(uint64_t now) noexcept {
        if(!moving_ || now<=tick_) return {};
        double dt=std::min(.05,double(now-tick_)/1000);tick_=now;
        carryX_+=vx_*dt;carryY_+=vy_*dt;
        const LONG x=LONG(std::lround(carryX_)),y=LONG(std::lround(carryY_));
        carryX_-=x;carryY_-=y;
        const double decay=std::pow(.72,dt/.016);vx_*=decay;vy_*=decay;
        if(std::abs(vx_)+std::abs(vy_)<=15) moving_=false;
        return {x,y};
    }
};
}
