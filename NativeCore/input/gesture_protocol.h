#pragma once
#include <windows.h>
#include <cstring>
#include <cmath>
#include <cstddef>
namespace touchtoys::input {
inline constexpr ULONG_PTR BottomId=0x54544231;
inline constexpr ULONG_PTR StageId=0x54545331;
inline constexpr ULONG_PTR OverviewId=0x54544f31;
struct GesturePacket {
    int token, phase, edge, x, y;
    double distance, velocity;
};
static_assert(sizeof(GesturePacket)==40);
static_assert(offsetof(GesturePacket,distance)==24);
inline bool DecodeGesture(const COPYDATASTRUCT* data, GesturePacket& packet) noexcept {
    if (!data || (data->dwData != StageId && data->dwData != OverviewId) ||
        !data->lpData || data->cbData != sizeof(packet)) return false;
    std::memcpy(&packet,data->lpData,sizeof(packet));
    return packet.token > 0 && packet.phase >= 0 && packet.phase <= 3 &&
        packet.edge >= 0 && packet.edge <= 4 &&
        std::isfinite(packet.distance) && std::isfinite(packet.velocity);
}
inline bool DecodeBottom(const COPYDATASTRUCT* data, POINT& origin) noexcept {
    if (!data || data->dwData != BottomId || !data->lpData ||
        data->cbData != sizeof(origin)) return false;
    std::memcpy(&origin,data->lpData,sizeof(origin));
    return true;
}
}
