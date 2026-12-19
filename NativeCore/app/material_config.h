#pragma once
#include "../render/glass_material.h"
#include <optional>
#include <cstdint>
#include <string_view>

namespace touchtoys::app {
// Stable legacy numeric values; never reinterpret existing configuration ordinals.
enum class MaterialKind : std::uint32_t {
    Acrylic = 0, Mica = 1, Solid = 5,
    LiquidGlass = 7, FrostedGlass = 8, CustomGlass = 9
};
constexpr MaterialKind MigrateMaterial(std::uint32_t value) noexcept {
    switch (value) {
    case 0: return MaterialKind::Acrylic;
    case 1: return MaterialKind::Mica;
    case 5: return MaterialKind::Solid;
    case 2: case 3: case 4: case 8: return MaterialKind::FrostedGlass;
    case 6: case 7: return MaterialKind::LiquidGlass;
    case 9: return MaterialKind::CustomGlass;
    default: return MaterialKind::Acrylic;
    }
}
constexpr bool SupportsAtrium(std::wstring_view group)noexcept{return group==L"ControlCenter"||group==L"Stage";}
constexpr bool IsAtrium(MaterialKind kind)noexcept{
    return kind==MaterialKind::LiquidGlass||kind==MaterialKind::FrostedGlass||kind==MaterialKind::CustomGlass;
}
inline std::optional<render::GlassStyle> ResolveMaterial(
    MaterialKind kind, const render::GlassStyle& custom = {}) {
    using enum MaterialKind;
    switch (kind) {
    case LiquidGlass: return render::ResolveGlassStyle(render::GlassMaterial::Liquid);
    case FrostedGlass: return render::ResolveGlassStyle(render::GlassMaterial::Frosted);
    case CustomGlass: return render::ResolveGlassStyle(render::GlassMaterial::Custom, custom);
    default: return std::nullopt;
    }
}
 // Old native-only explicit diagnostic harness may still test overlay glass.
 // Ordinary/hybrid application paths must never start these captures.
inline std::optional<render::GlassStyle> ResolveDiagnosticOverlayMaterial(bool nativeOnlyDiagnostic,MaterialKind kind,const render::GlassStyle& custom={}){
    return nativeOnlyDiagnostic?ResolveMaterial(kind,custom):std::nullopt;
}
 // Limit optional per-button composition surfaces: shields/edit mode never sample
// the desktop, and a large layout uses its existing lightweight solid rendering.
constexpr bool GamepadGlassAllowed(size_t controls,bool selector,bool shield,bool editing) noexcept {
    return !shield&&!editing&&controls<=8-(selector?1u:0u);
}
static_assert(GamepadGlassAllowed(8,false,false,false)&&!GamepadGlassAllowed(8,true,false,false));
static_assert(MigrateMaterial(4) == MaterialKind::FrostedGlass);
static_assert(MigrateMaterial(6) == MaterialKind::LiquidGlass);
static_assert(MigrateMaterial(5) == MaterialKind::Solid);
} // namespace touchtoys::app
