#pragma once
#include "glass_renderer.h"
#include <algorithm>
#include <cmath>

namespace touchtoys::render {
enum class GlassMaterial { Liquid, Frosted, Custom };

// DIP lengths; optical weights are normalized except dispersion (relative spread).
// Transparency is simulated by sampling the backdrop, not by window alpha.
struct GlassStyle {
    bool operator==(const GlassStyle&) const = default;
    float blurLod = 3.0f, blurMix = 0.35f;
    float refractionDip = 18.0f, dispersion = 0.10f;
    float transparency = 0.90f;
    float tintR = 1.0f, tintG = 1.0f, tintB = 1.0f;
    float highlight = 0.35f, shadow = 0.20f;
    float radiusDip = 18.0f, rimDip = 16.0f, insetDip = 10.0f;
    float opacity=1.0f;
};

inline GlassStyle ResolveGlassStyle(GlassMaterial material, const GlassStyle& custom = {}) {
    if (material == GlassMaterial::Custom) return custom;
    GlassStyle style{};
    if (material == GlassMaterial::Frosted) {
        style.blurLod = 5.0f;
        style.blurMix = 1.0f;
        style.refractionDip = 2.0f;
        style.dispersion = 0.0f;
        style.transparency = 0.72f;
        style.highlight = 0.12f;
    }
    return style;
}

inline float SafeRange(float value, float lo, float hi, float fallback) noexcept {
    return std::clamp(std::isfinite(value) ? value : fallback, lo, hi);
}

inline atrium::GlassParams MakeGlassParams(const GlassStyle& s, int width, int height, float dpi) noexcept {
    atrium::GlassParams p{};
    const float scale = SafeRange(dpi, 48.0f, 768.0f, 96.0f) / 96.0f;
    const float half = std::max(0.0f, float(std::min(width, height)) * 0.5f - 1.0f);
    p.inset = std::min(half, SafeRange(s.insetDip, 0, 32, 10) * scale);
    p.radius = std::min(half - p.inset, SafeRange(s.radiusDip, 0, 256, 18) * scale);
    p.edge = std::max(1.0f, SafeRange(s.rimDip, 1, 48, 16) * scale);
    p.dispersion = SafeRange(s.dispersion, 0, 0.5f, 0.1f);
    p.refract = std::min(SafeRange(s.refractionDip, 0, 48, 18) * scale,
                         48.0f / (1.0f + p.dispersion));
    p.blurLod = SafeRange(s.blurLod, 0, 5, 3);
    p.blurMix = SafeRange(s.blurMix, 0, 1, 0.35f);
    p.tintMix = 1.0f - SafeRange(s.transparency, 0, 1, 0.9f);
    p.tintR = SafeRange(s.tintR, 0, 1, 1);
    p.tintG = SafeRange(s.tintG, 0, 1, 1);
    p.tintB = SafeRange(s.tintB, 0, 1, 1);
    p.tintA = 1.0f;
    p.highlight = SafeRange(s.highlight, 0, 1, 0.35f);
    p.shadow = SafeRange(s.shadow, 0, 1, 0.2f);
    p.fade=1.0f-SafeRange(s.opacity,0,1,1);
    p.lightX = -0.70710678f;
    p.lightY = -0.70710678f;
    return p;
}
} // namespace touchtoys::render
