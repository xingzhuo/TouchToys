#pragma once
#include <algorithm>
#include <cstdint>
#include <optional>
namespace touchtoys::ui {
inline constexpr uint64_t OverlaySafetyMs=250,OverlayAnimationMs=25;
constexpr uint64_t OverlayTickDue(uint64_t now,uint64_t previous,bool needed)noexcept{
    return needed?(previous?previous:now+OverlayAnimationMs):0;
}
constexpr uint64_t OverlayExactTickDue(uint64_t previous,std::optional<uint64_t> requested)noexcept{
    if(!requested)return 0;
    const auto due=std::max<uint64_t>(1,*requested);
    return previous?std::min(previous,due):due;
}
inline void OverlayEarlier(std::optional<uint64_t>& result,uint64_t due)noexcept{
    if(!result||due<*result)result=due;
}
inline std::optional<uint64_t> OverlayOpacityDeadline(uint64_t now,uint64_t activity,uint64_t idleMs,bool active,double alpha,double normal,double idle)noexcept{
    const bool recent=now<activity||now-activity<idleMs;
    const auto target=active||recent?normal:idle;
    if(alpha!=target)return now+OverlayAnimationMs;
    if(!active&&recent&&normal!=idle)return activity+idleMs;
    return {};
}
constexpr uint64_t OverlayWakeDue(uint64_t safety,uint64_t tick,uint64_t mouse)noexcept{
    if(tick)safety=std::min(safety,tick);
    if(mouse)safety=std::min(safety,mouse);
    return safety;
}
}