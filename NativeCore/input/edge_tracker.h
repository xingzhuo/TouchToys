#pragma once
#include "gesture_protocol.h"
#include <algorithm>
#include <cstdint>
namespace touchtoys::input {
enum class Edge : int { Left, TopRight, Bottom, Right, TopLeft };
enum class Indicator { None, Left, Right, Up, Down, TapCandidate };
// Pure single-contact recognizer; the caller owns capture and tap aggregation.
class EdgeTracker {
    bool active_{}, revealing_{}, horizontal_{}, compat_{}, global_{};
    Edge edge_{};
    int token_{};
    POINT origin_{};
    double scale_{1}, lastDistance_{}, velocity_{}, travel_{};
    std::uint64_t down_{}, last_{};
    GesturePacket Packet(int phase,double distance,double velocity) const noexcept {
        return {token_,phase,static_cast<int>(edge_),origin_.x,origin_.y,distance,velocity};
    }
public:
    bool Active() const noexcept { return active_; }
    // Compatibility top regions should not consume unrelated directional gestures.
    static constexpr bool TopDownwardCandidate(Edge edge,POINT origin,POINT point,double scale) noexcept {
        if(edge!=Edge::TopLeft && edge!=Edge::TopRight) return true;
        if(!std::isfinite(scale)||scale<=0)return false;
        const double dx=(double(point.x)-origin.x)/scale;
        const double dy=(double(point.y)-origin.y)/scale;
        return dy>=0 && (dy>=std::abs(dx) || std::max(std::abs(dx),std::abs(dy))<=3);
    }
    bool Begin(int token,Edge edge,POINT origin,double scale,std::uint64_t now,bool compat,bool global=false) noexcept {
        if(active_ || token<=0 || static_cast<int>(edge)<0 || static_cast<int>(edge)>4 ||
           !std::isfinite(scale) || scale<=0) return false;
        token_=token; edge_=edge; origin_=origin; scale_=scale; compat_=compat; global_=global;
        down_=last_=now; lastDistance_=velocity_=travel_=0;
        active_=true; revealing_=horizontal_=false; return true;
    }
    template<class Emit> void Cancel(Emit emit) {
        const bool notify=active_&&revealing_&&!(compat_&&edge_==Edge::Bottom);
        const auto packet=Packet(3,lastDistance_,0);
        // Close recognition before the owner callback can reenter cancellation.
        active_=revealing_=horizontal_=false;
        if(notify)emit(packet);
    }
    template<class Emit> Indicator Sample(POINT point,std::uint64_t now,bool release,Emit emit) {
        if(!active_) return Indicator::None;
        const auto token=token_;
        now=(std::max)(now,last_);
        const double dx=(double(point.x)-origin_.x)/scale_,dy=(double(point.y)-origin_.y)/scale_;
        travel_=(std::max)(travel_,(std::max)(std::abs(dx),std::abs(dy)));
        const bool bottom=edge_==Edge::Bottom, side=edge_==Edge::Left || edge_==Edge::Right;
        const double distance=edge_==Edge::Left?dx:edge_==Edge::Right?-dx:bottom?-dy:dy;
        // Do not recognize horizontal/upward gestures as compatibility top swipes.
        if(compat_ && !side && !bottom && !revealing_ && !TopDownwardCandidate(edge_,origin_,point,scale_)) {
            if(release){active_=revealing_=horizontal_=false;}
            return Indicator::None;
        }
        if(!global_ && !revealing_ && !horizontal_ && bottom && std::abs(dx)>14 && std::abs(dx)>std::abs(dy)*1.3) horizontal_=true;
        const bool indicatorOnly=bottom && compat_;
        const double threshold=compat_ && !side && !bottom?3:6;
        const bool inward=global_ ? distance>=12 && distance>1.5*std::abs(side?dy:dx) :
            distance>threshold && distance>std::abs(side?dy:dx);
        if(!horizontal_ && !revealing_ && inward) {
            revealing_=true; if(!indicatorOnly) emit(Packet(0,0,0));
            if(!active_||token_!=token)return Indicator::None;
        }
        const auto dt=now-last_;
        if(dt>0 && (!release || std::abs(distance-lastDistance_)>.5 || dt>120))
            velocity_=(distance-lastDistance_)/double(dt);
        last_=now; lastDistance_=distance;
        if(revealing_ && !indicatorOnly) emit(Packet(1,distance,velocity_));
        if(!active_||token_!=token||!release)return Indicator::None;
        Indicator result=Indicator::None;
        if(horizontal_ && std::abs(dx)>=54) result=dx>0?Indicator::Right:Indicator::Left;
        else if(indicatorOnly && revealing_) { if(distance>=12) result=Indicator::Up; }
        else if(revealing_) {
            const auto packet=Packet(2,distance,velocity_);
            active_=revealing_=horizontal_=false;emit(packet);return result;
        }
        else if(bottom && !horizontal_ && dy>=12 && dy>std::abs(dx)*1.3) result=Indicator::Down;
        else if(bottom && travel_<=10 && now-down_<=500) result=Indicator::TapCandidate;
        active_=revealing_=horizontal_=false;
        return result;
    }
};
}
