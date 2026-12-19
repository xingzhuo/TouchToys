#pragma once
#include "bottom_gesture.h"
namespace touchtoys::input {
// Separates bottom decisions from shell side effects, allowing the exact
// preview lifecycle to be tested without touching the Windows desktop.
class OverviewDispatch {
    BottomGesture gesture_;
    bool preview_{};
    int token_{};
    POINT origin_{};
public:
    template<class Preview> void Cancel(Preview preview) {
        if(preview_) preview(token_,3,origin_,0.);
        preview_=false; token_=0;
    }
    template<class Preview> bool Begin(GesturePacket p,RECT monitor,double dpi,
        std::uint64_t now,Preview preview) {
        Cancel(preview);
        if(!gesture_.Begin(p,monitor,dpi,now)) return false;
        token_=p.token; origin_={p.x,p.y}; return true;
    }
    template<class Preview,class Indicator,class Taskbar,class Start>
    bool Sample(GesturePacket p,std::uint64_t now,Preview preview,Indicator indicator,Taskbar taskbar,Start start) {
        if(token_==0 || p.token!=token_ || p.edge!=2 || p.phase<1 || p.phase>3 ||
            !std::isfinite(p.distance) || !std::isfinite(p.velocity)) return false;
        const auto d=gesture_.Sample(p,now);
        if(d.indicator) indicator();
        if(d.taskbar) taskbar();
        if(d.openCards) preview_=preview(token_,0,origin_,0.);
        if(d.updateCards && preview_) {
            if(!preview(token_,1,origin_,d.progress)) preview_=false;
        }
        if(d.finishCards && preview_) {
            preview(token_,d.commitCards?2:3,origin_,d.progress);
            preview_=false;
        }
        if(d.openStart) start();
        if(p.phase>=2) { preview_=false; token_=0; }
        return true;
    }
};
}
