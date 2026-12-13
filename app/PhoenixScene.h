#pragma once

#include "Profile.h"

#include <span>

namespace mica {

struct SceneColor {
    float hue, saturation, lightness, alpha;
};

struct SceneRect {
    float x, y, width, height;
};

struct SceneQuad {
    uint32_t order, borderStyle;
    SceneRect bounds, clip;
    uint32_t tag, colorSpace;
    SceneColor color;
    uint8_t other[0x60];
};

static_assert(sizeof(SceneQuad) == 0xA0 && offsetof(SceneQuad, color) == 0x30);

bool TintScene(std::span<SceneQuad> quads, Profile const& profile, float scale, bool opaque);

}
