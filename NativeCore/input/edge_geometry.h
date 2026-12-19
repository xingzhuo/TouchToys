#pragma once
#include "gesture_settings_defaults.h"
#include "edge_tracker.h"
#include <array>
namespace touchtoys::input {
struct TopEdgeConfig {
    double left=100./3,right=100./3,height=gesture_defaults::CompatibilityTopDefaultDip;
    // Canonical order matches persisted CompatibilityRegionOpacity and Edge.
    std::array<double,5> opacity{0.,.2,0.,0.,.2};
    bool operator==(const TopEdgeConfig&) const=default;
    BYTE Alpha(int edge) const noexcept {
        if(edge<0||edge>=static_cast<int>(opacity.size()))return 1;
        const auto a=opacity[edge];
        return static_cast<BYTE>(std::clamp(std::round(255*(std::isfinite(a)?a:.2)),1.,255.));
    }
};
struct EdgeGeometry {
    std::array<RECT,5> edges{};
    RECT indicator{}, indicatorInput{};
};
// Pure geometry in physical pixels. The host selects which targets are enabled.
inline EdgeGeometry BuildEdgeGeometry(RECT screen,double scale,bool compat,bool wideRange,
        double leftPercent,double rightPercent,LONG captionHeight,LONG bottomAnchor) noexcept {
    EdgeGeometry result{};
    const LONG w=screen.right-screen.left,h=screen.bottom-screen.top;
    if(w<=0 || h<=0 || !std::isfinite(scale) || scale<=0) return result;
    const auto size=[](double value,LONG maximum) {
        return static_cast<LONG>(std::clamp(value,1.0,double(maximum)));
    };
    const LONG side=size(std::ceil((std::max)(1.,(std::min)(16*scale,(std::min)(w,h)*.04))),w);
    const LONG depth=size(std::ceil((wideRange?40:8)*scale),h);
    const auto topWidth=[&](double percent) {
        if(!std::isfinite(percent)) percent=100./3;
        return compat?size(std::round(w*std::clamp(percent,0.,100.)/100.),w):(std::max)(1L,w/3);
    };
    const LONG topHeight=compat?std::clamp(captionHeight,1L,h):depth;
    const LONG lw=topWidth(leftPercent),rw=topWidth(rightPercent);
    result.edges[0]={screen.left,screen.top,screen.left+side,screen.bottom};
    result.edges[1]={screen.right-rw,screen.top,screen.right,screen.top+topHeight};
    if(!compat) result.edges[2]={screen.left,screen.bottom-size(std::ceil(8*scale),h),screen.right,screen.bottom};
    result.edges[3]={screen.right-side,screen.top,screen.right,screen.bottom};
    result.edges[4]={screen.left,screen.top,screen.left+lw,screen.top+topHeight};
    const LONG bw=size(144*scale,w),bh=size((std::max)(4.,5*scale),h);
    const LONG x=screen.left+(w-bw)/2;
    const LONG y=std::clamp(bottomAnchor-30-bh,screen.top,screen.bottom-bh);
    result.indicator={x,y,x+bw,y+bh};
    const LONG ih=size(32*scale,h);
    const LONG it=std::clamp(y+bh/2-ih/2,screen.top,screen.bottom-ih);
    result.indicatorInput={(std::max)(screen.left,x-12),it,(std::min)(screen.right,x+bw+12),it+ih};
    return result;
}
}
