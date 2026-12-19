#pragma once
#include "gesture_protocol.h"
#include <algorithm>
#include <cstdint>
namespace touchtoys::input {
// Pure decision layer for the legacy bottom Overview gesture.
struct BottomDecision {
    bool indicator{},taskbar{},openCards{},updateCards{},finishCards{},commitCards{},openStart{};
    double progress{};
};
class BottomGesture {
    bool active_{},taskbar_{},cards_{},startOpened_{};
    int token_{};
    std::uint64_t started_{};
    double threshold_{},half_{},originOffset_{};
    void Reset() noexcept { active_=taskbar_=cards_=startOpened_=false; }
public:
    bool Begin(const GesturePacket& p,RECT monitor,double dpi,std::uint64_t now) noexcept {
        if(p.phase!=0 || p.edge!=2 || p.token<=0 || !std::isfinite(dpi) || dpi<=0 ||
            monitor.bottom<=monitor.top) return false;
        Reset(); active_=true; token_=p.token; started_=now;
        half_=(double(monitor.bottom)-monitor.top)/(std::max)(1.0,dpi)/2;
        threshold_=(std::min)(140.,half_*.65);
        originOffset_=(double(monitor.bottom)-p.y)/dpi;
        return true;
    }
    BottomDecision Sample(const GesturePacket& p,std::uint64_t now) noexcept {
        BottomDecision out{};
        if(!active_ || p.token!=token_ || p.edge!=2 || p.phase<1 || p.phase>3 ||
           !std::isfinite(p.distance) || !std::isfinite(p.velocity)) return out;
        if(p.phase==3) { out.finishCards=cards_; Reset(); return out; }
        const bool end=p.phase==2;
        if(startOpened_) { if(end) Reset(); return out; }
        const auto elapsed=now>=started_?now-started_:0;
        const double average=p.distance/double((std::max)(std::uint64_t{1},elapsed));
        const bool quick=end && elapsed>0 && elapsed<=300 && p.distance>=48 &&
            (std::max)(p.velocity,average)>=.5;
        out.indicator=p.distance>=12;
        if(p.distance>=48 && !taskbar_) { taskbar_=true; out.taskbar=true; }
        if(p.distance+originOffset_>=half_) {
            out.openStart=true; out.finishCards=cards_;
            cards_=taskbar_=false; startOpened_=true;
            if(end) Reset();
            return out;
        }
        if(!cards_ && (quick || p.distance>=threshold_)) { cards_=true; out.openCards=true; }
        if(cards_) {
            out.updateCards=true;
            out.progress=std::clamp((p.distance-threshold_)/(std::max)(24.,threshold_),0.,1.);
        }
        if(end) {
            out.finishCards=cards_;
            out.commitCards=cards_ && (quick || p.distance>=threshold_);
            Reset();
        }
        return out;
    }
};
}
