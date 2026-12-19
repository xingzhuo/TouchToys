#pragma once
#include <algorithm>
#include <cmath>
namespace touchtoys::input {
inline bool CenterHorizontal(int edge) noexcept {return edge==0 || edge==3;}
inline int CenterInterpolate(int from,int to,double progress) noexcept {
    return static_cast<int>(std::lround(double(from)+(double(to)-from)*std::clamp(progress,0.,1.)));
}
inline double CenterProgress(int edge,double distance,double dpi,double span) noexcept {
    if(!std::isfinite(distance) || !std::isfinite(dpi) || !std::isfinite(span) || dpi<=0 || span<=0) return 0;
    // Legacy top reveals have a fixed DIP span with an initial dead zone.
    return std::clamp(edge==1 || edge==4 ? (distance-8.)/120. : distance*dpi/span,0.,1.);
}
inline bool CenterCommit(int edge,double distance,double progress,bool cancelled,bool compatibility) noexcept {
    if(cancelled || !std::isfinite(distance) || !std::isfinite(progress)) return false;
    // Legacy ControlCenterWindow::EndGesture intentionally ignores velocity.
    return (compatibility && edge==1 && distance>=18.) || progress>=.25;
}
}
