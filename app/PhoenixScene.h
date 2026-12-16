#pragma once

#include "Profile.h"

#include <span>

namespace mica {

struct SceneColor {
    float hue, saturation, lightness, alpha;
};

struct SceneRect {
    float x, y, width, height;
    bool operator==(SceneRect const&) const = default;
};

struct BlurRegion {
    Area area;
    SceneRect bounds;
    float radius;
    size_t source{}; // First paint of a floating profile, before its content.
    bool operator==(BlurRegion const&) const = default;
};

struct GradientStop {
    SceneColor color;
    float position;
};

struct SceneQuad {
    static constexpr uint32_t LinearGradient = 1;

    uint32_t order, borderStyle;
    SceneRect bounds, clip;
    uint32_t tag, colorSpace;
    SceneColor color;
    float angle;
    std::array<GradientStop, 2> stops;
    uint32_t padding;
    SceneColor borderColor;
    std::array<float, 4> corners;
    std::array<float, 4> widths;
};

static_assert(sizeof(SceneQuad) == 0xA0 && offsetof(SceneQuad, color) == 0x30);
static_assert(offsetof(SceneQuad, stops) == 0x44 && offsetof(SceneQuad, borderColor) == 0x70);
static_assert(offsetof(SceneQuad, corners) == 0x80);

bool TintScene(std::span<SceneQuad> quads, Profile const& profile, float scale, bool opaque,
               bool* popupVisible = nullptr, std::vector<BlurRegion>* regions = nullptr);
struct FrostGrid;
std::vector<SceneQuad> ProfileGlass(FrostGrid const& grid, BlurRegion const& card, uint32_t order);
std::optional<SceneRect> PaintHomeFlame(std::span<SceneQuad> quads, Profile const& profile, float phase);
std::optional<SceneRect> AddHomeFlame(std::vector<SceneQuad>& quads, Profile const& profile, float phase);
std::optional<SceneRect> PaintHomeImage(std::vector<SceneQuad>& quads, Profile const& profile,
                                        std::span<uint32_t const> pixels);

}
