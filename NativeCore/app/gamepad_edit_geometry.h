#pragma once
#include <windows.h>
namespace touchtoys::app {
// Compare logical geometry, not only pixels: DPI/clamping can hide a real
// size edit on screen. No-op taps or bound-to-edge drags are not writes.
struct GamepadEditGeometry {
    POINT position{};
    double width{},height{};
};
inline bool GamepadGeometryChanged(const GamepadEditGeometry& before,const GamepadEditGeometry& after) noexcept {
    return before.position.x!=after.position.x||before.position.y!=after.position.y||
        before.width!=after.width||before.height!=after.height;
}
}