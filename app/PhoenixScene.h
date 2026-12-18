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

// GPUI polychrome artwork. Texture contents never enter the theme engine.
struct SceneBitmap {
    uint32_t order, padding;
    uint32_t texture, kind, tile, inset;
    int32_t x, y, width, height;
    uint32_t grayscale;
    float opacity;
    SceneRect bounds, clip;
    std::array<float, 4> corners;
};
static_assert(sizeof(SceneBitmap) == 96 && offsetof(SceneBitmap, bounds) == 48);

struct SceneSymbol {
    uint32_t order, animation;
    uint32_t texture, kind, tile, inset;
    int32_t x, y, width, height;
    SceneRect bounds, clip;
    SceneColor color;
    std::array<float, 6> transform;
};
static_assert(sizeof(SceneSymbol) == 112 && offsetof(SceneSymbol, color) == 72);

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

struct SceneOverlays {
    bool visible{}, settingsShadow{}, transient{};
    std::vector<SceneRect> tooltipBodies;
    // A settings sheet can stay open while editing. Menus and tooltips
    // above it still need protection against cached tile invalidation.
    bool BlocksPreview() const { return transient || (visible && !settingsShadow); }
};

bool TintScene(std::span<SceneQuad> quads, Profile const& profile, float scale, bool opaque,
               SceneOverlays* overlays = nullptr, std::vector<BlurRegion>* regions = nullptr,
               bool tintTooltips = true);
// The growable scene also supports radial fills. A fixed-size span retains
// the center color for those surfaces because it cannot add clipped quads.
inline constexpr size_t MaxGradientQuads = 4096;
bool TintScene(std::vector<SceneQuad>& quads, Profile const& profile, float scale, bool opaque,
               SceneOverlays* overlays = nullptr, std::vector<BlurRegion>* regions = nullptr,
               bool tintTooltips = true);
bool TintTooltipLayer(std::span<SceneQuad> quads, Profile const& profile);
bool TintTooltipArrows(std::span<SceneSymbol> symbols, std::span<SceneRect const> bodies, Profile const& profile);

// Atlas locations of the two verified Home sprites for this window. No
// texture data or screen coordinates are retained between frames.
struct HomeArtworkKey {
    struct Part {
        uint32_t texture, tile;
        int32_t x, y, side;
        bool operator==(Part const&) const = default;
    };
    std::array<Part, 2> parts{};
    bool operator==(HomeArtworkKey const&) const = default;
};

std::optional<SceneRect> PaintNativeHome(std::vector<SceneQuad>& scene, std::span<SceneBitmap> artwork,
                                        Profile const& profile,
                                        std::span<uint32_t const> pixels, HomeArtworkKey* known = nullptr);
struct FrostGrid;
std::vector<SceneQuad> ProfileGlass(FrostGrid const& grid, BlurRegion const& card, uint32_t order);

}
