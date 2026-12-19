#pragma once
#include <cstddef>
#include <cstdint>
namespace touchtoys::input {
inline constexpr uint32_t RelayActiveHeartbeatMs=25,RelayIdleHeartbeatMs=250;
// Keep the former cadence whenever an input sequence, delayed gesture,
// indicator or shell restoration requires the original timing.
constexpr uint32_t RelayHeartbeatInterval(size_t physical,size_t injected,bool recognitionPending,bool indicatorPending,bool shellPending)noexcept{
    return physical||injected||recognitionPending||indicatorPending||shellPending?RelayActiveHeartbeatMs:RelayIdleHeartbeatMs;
}
}