#pragma once
#include "edge_tracker.h"
namespace touchtoys::input {
enum class IndicatorAction { None, Left, Right, Up, Down, Tap, DoubleTap };
class IndicatorTaps {
    bool pending_{}, pressed_{};
    std::uint64_t deadline_{};
    double x_{},y_{};
    POINT origin_{};
public:
    bool Pending() const noexcept { return pending_; }
    bool Pressed() const noexcept { return pressed_; }
    void Reset() noexcept { pending_=pressed_=false; }
    void Press() noexcept { pressed_=true; }
    void Motion(double travel) noexcept {
        if(travel>10) pending_=false;
    }
    template<class Emit> void Flush(std::uint64_t now,Emit emit) {
        if(!pending_ || pressed_ || now<deadline_) return;
        pending_=false; emit(IndicatorAction::Tap,origin_);
    }
    template<class Emit> void Release(Indicator result,POINT origin,double scale,std::uint64_t now,
                                     std::uint32_t interval,Emit emit) {
        pressed_=false;
        if(result!=Indicator::TapCandidate || !std::isfinite(scale) || scale<=0) {
            pending_=false;
            switch(result) {
            case Indicator::Left: emit(IndicatorAction::Left,origin); break;
            case Indicator::Right: emit(IndicatorAction::Right,origin); break;
            case Indicator::Up: emit(IndicatorAction::Up,origin); break;
            case Indicator::Down: emit(IndicatorAction::Down,origin); break;
            default: break;
            }
            return;
        }
        const double x=origin.x/scale,y=origin.y/scale;
        if(pending_) {
            const bool combine=now<=deadline_ && std::abs(x-x_)<=24 && std::abs(y-y_)<=24;
            pending_=false;
            if(combine) { emit(IndicatorAction::DoubleTap,origin); return; }
            emit(IndicatorAction::Tap,origin_);
        }
        pending_=true; deadline_=now+interval; x_=x; y_=y; origin_=origin;
    }
};
}
