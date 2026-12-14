#include "PhoenixScene.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace mica {
namespace {

SceneColor ToSceneColor(PaletteEntry style)
{
    auto const red = ((style.rgb >> 16) & 255) / 255.0f;
    auto const green = ((style.rgb >> 8) & 255) / 255.0f;
    auto const blue = (style.rgb & 255) / 255.0f;
    auto const max = std::max({red, green, blue});
    auto const min = std::min({red, green, blue});
    auto const delta = max - min;
    auto const lightness = (max + min) / 2.0f;
    SceneColor color{0, 0, lightness, std::min(style.opacity, 100u) / 100.0f};
    if (delta == 0) return color;
    color.saturation = delta / (1.0f - std::abs(2.0f * lightness - 1.0f));
    if (max == red) color.hue = (green - blue) / delta;
    else if (max == green) color.hue = (blue - red) / delta + 2.0f;
    else color.hue = (red - green) / delta + 4.0f;
    color.hue /= 6.0f;
    if (color.hue < 0) color.hue += 1.0f;
    return color;
}

bool Dark(SceneQuad const& quad)
{
    return quad.tag == 0 && quad.color.alpha > 0.02f && quad.color.alpha <= 1.0f &&
           quad.color.saturation >= 0.0f && quad.color.saturation <= 0.28f &&
           quad.color.lightness >= 0.0f && quad.color.lightness < 0.23f;
}

bool Root(SceneQuad const& quad, SceneRect const& window)
{
    auto const& shape = quad.bounds;
    return std::abs(shape.x) < 1 && std::abs(shape.y) < 1 &&
           std::abs(shape.width - window.width) < 1 && std::abs(shape.height - window.height) < 1 &&
           std::abs(quad.clip.width - shape.width) < 1 && std::abs(quad.clip.height - shape.height) < 1 &&
           quad.color.alpha == 1;
}

bool SameBounds(SceneRect const& a, SceneRect const& b)
{
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

constexpr size_t RoundedPanelQuads = 5;

std::optional<size_t> FindProfilePanel(std::span<SceneQuad const> quads, float width, float scale, uint32_t minimumOrder)
{
    // GPUI draws rounded panels as one inner clip and four edge clips over the same bounds.
    for (size_t i = 1; i + RoundedPanelQuads <= quads.size(); ++i) {
        auto const& panel = quads[i];
        auto const& bounds = panel.bounds;
        auto const& clip = panel.clip;
        if (panel.order < minimumOrder || std::abs(bounds.width - width * scale) > 1.5f * scale ||
            bounds.height < 155 * scale || !Dark(panel) || panel.color.alpha != 1 ||
            clip.x <= bounds.x || clip.y <= bounds.y || clip.width < bounds.width * .9f ||
            clip.height < bounds.height * .9f || clip.width >= bounds.width || clip.height >= bounds.height) continue;

        auto const edges = quads.subspan(i + 1, RoundedPanelQuads - 1);
        auto const matches = std::ranges::all_of(edges, [&](SceneQuad const& edge) {
            return edge.order == panel.order && SameBounds(edge.bounds, bounds) && Dark(edge) && edge.color.alpha == 1;
        });
        if (matches && edges[0].clip.width == bounds.width && edges[1].clip.width == bounds.width &&
            edges[2].clip.width < 18 * scale && edges[3].clip.width < 18 * scale) return i;
    }
    return std::nullopt;
}

std::optional<size_t> FindFullProfile(std::span<SceneQuad const> quads, std::optional<size_t> details,
                                      SceneRect const& window, float scale)
{
    if (!details) return std::nullopt;
    auto const& panel = quads[*details];
    for (size_t i = 2; i < *details; ++i) {
        auto const& dimmer = quads[i - 1];
        auto const& surface = quads[i];
        auto const& area = surface.bounds;
        if (dimmer.order != surface.order || !SameBounds(dimmer.bounds, window) ||
            dimmer.color.lightness != 0 || !Dark(dimmer) || dimmer.color.alpha >= 1 ||
            panel.order != surface.order + 1 || !Dark(surface) || surface.color.alpha != 1) continue;
        if (std::abs(area.width - 962 * scale) < 2 * scale && SameBounds(area, surface.clip) &&
            panel.bounds.x >= area.x && panel.bounds.x + panel.bounds.width <= area.x + area.width) return i;
    }
    return std::nullopt;
}

SceneColor LegibleChat(SceneColor color, bool addScrim)
{
    color.lightness = std::min(color.lightness, .30f);
    if (addScrim) {
        auto const scrim = .54f * (1 - color.alpha);
        color.lightness = (color.lightness * color.alpha + .08f * scrim) / (color.alpha + scrim);
        color.alpha += scrim;
    }
    return color;
}

Area Classify(SceneRect const& bounds, SceneRect const& window, float railWidth,
              float navigationRight, float titleHeight, float scale)
{
    auto const right = bounds.x + bounds.width;
    auto const bottom = bounds.y + bounds.height;
    auto const tall = bounds.height > window.height * 0.40f;
    if (bounds.width <= 8 * scale || bounds.height <= 5 * scale) return AreaCount;
    if (bounds.y < titleHeight && right > window.width * 0.85f &&
        bounds.width > window.width * 0.65f && bounds.height <= titleHeight * 1.15f) return TitleBar;
    if (bottom >= window.height - 18 * scale && !tall) {
        if (bounds.x >= navigationRight - 4 * scale && bounds.width >= 160 * scale && bounds.height >= 28 * scale) return Composer;
        if (bounds.x < railWidth && bounds.width >= 150 * scale && bounds.height >= 35 * scale) return Account;
    }
    if (tall) {
        if (right <= railWidth + 3 * scale) return Servers;
        if (bounds.x < railWidth + 4 * scale && right <= navigationRight + 3 * scale) return Channels;
        if (bounds.x > navigationRight + 8 * scale && right >= window.width - 4 * scale && bounds.width <= 360 * scale) return Members;
        if (bounds.x >= navigationRight - 5 * scale) return Chat;
    }
    if (bounds.x >= navigationRight - 5 * scale && bounds.width > 145 * scale &&
        bounds.y <= titleHeight + 58 * scale && bounds.height <= 58 * scale) return TitleBar;
    if (bounds.width >= 32 * scale && bounds.height >= 20 * scale) return Controls;
    return AreaCount;
}

}

bool TintScene(std::span<SceneQuad> quads, Profile const& profile, float scale, bool opaque)
{
    if (quads.empty()) return false;
    auto const size = quads.front().bounds;
    if (size.width < 320 * scale || size.height < 210 * scale ||
        size.width > 32768 || size.height > 32768 || !Dark(quads.front()) || !Root(quads.front(), size)) return false;

    std::array<SceneColor, AreaCount> colors;
    std::transform(profile.palette.begin(), profile.palette.end(), colors.begin(), ToSceneColor);
    auto base = colors[WindowBase];
    if (opaque) base.alpha = 1.0f;
    auto duplicate = base;
    duplicate.alpha = 0;

    float rail = 72 * scale;
    float navigation = rail + 220 * scale;
    float title = 32 * scale;
    for (auto const& quad : quads.subspan(1)) {
        auto const& bounds = quad.bounds;
        if (Dark(quad) && bounds.x >= 40 * scale && bounds.x <= 112 * scale && bounds.y <= 55 * scale &&
            bounds.width >= 135 * scale && bounds.width <= 440 * scale && bounds.height >= size.height * 0.57f) {
            rail = bounds.x;
            navigation = bounds.x + bounds.width;
            title = std::clamp(bounds.y, 26 * scale, 42 * scale);
            break;
        }
    }

    auto const split = quads.size() >= 3 && Root(quads[1], size) && Root(quads[2], size) &&
                       Dark(quads[1]) && Dark(quads[2]) && quads[1].order == quads[0].order && quads[2].order == quads[0].order;
    auto const popout = FindProfilePanel(quads, 300, scale, quads[0].order + 1);
    auto const details = FindProfilePanel(quads, 400, scale, quads[0].order + 1);
    auto const fullProfile = FindFullProfile(quads, details, size, scale);
    bool chatScrim{};
    unsigned roots = 0;
    for (size_t i = 0; i < quads.size(); ++i) {
        auto& quad = quads[i];
        if (!Dark(quad)) continue;
        if (i == fullProfile || (popout && i >= *popout && i < *popout + RoundedPanelQuads)) {
            quad.color = colors[ProfileCard];
            continue;
        }
        if (fullProfile && details && i >= *details && i < *details + RoundedPanelQuads) {
            quad.color.alpha = 0; // The outer profile already supplies the selected background.
            continue;
        }
        if (!Root(quad, size)) {
            if (SameBounds(quad.bounds, size)) continue; // Keep full-window overlays at their native opacity.
            auto const area = Classify(quad.bounds, size, rail, navigation, title, scale);
            if (area == AreaCount) continue;
            auto color = colors[area];
            auto const& bounds = quad.bounds;
            if (area == Chat && profile.protectChatText && quad.order == quads[0].order &&
                std::abs(bounds.x - navigation) <= 5 * scale && bounds.y <= title + 58 * scale &&
                bounds.height >= size.height * .55f) {
                color = LegibleChat(color, !opaque && !chatScrim);
                chatScrim = true;
            }
            quad.color = color;
        } else if (split && i == 1) {
            quad.bounds = quad.clip = {0, 0, size.width, title};
            quad.color = colors[TitleBar];
        } else if (split && i == 2) {
            quad.bounds = quad.clip = {0, title, rail, size.height - title};
            quad.color = colors[Servers];
        } else {
            quad.color = roots++ == 0 ? base : duplicate;
        }
    }
    return true;
}

}
