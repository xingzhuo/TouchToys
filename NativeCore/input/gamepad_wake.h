#pragma once
#include <cstdint>
#include <optional>
namespace touchtoys::input {
inline void EarlierWake(std::optional<uint64_t>& current,uint64_t due)noexcept{
    if(!current||due<*current)current=due;
}
inline std::optional<uint64_t> GamepadOpacityWake(uint64_t now,uint64_t activity,bool active,double alpha,double normal,double idle)noexcept{
    const bool recent=now<activity||now-activity<2000;
    const double target=active||recent?normal:idle;
    if(alpha!=target)return now+40;
    if(!active&&recent&&normal!=idle)return activity+2000;
    return {};
}
}