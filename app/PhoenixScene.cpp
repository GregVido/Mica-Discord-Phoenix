#include "PhoenixScene.h"
#include "Frost.h"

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

bool Dark(SceneQuad const& quad, float minimumAlpha = .02f)
{
    return quad.tag == 0 && quad.color.alpha > minimumAlpha && quad.color.alpha <= 1.0f &&
           quad.color.saturation >= 0.0f && quad.color.saturation <= 0.28f &&
           quad.color.lightness >= 0.0f && quad.color.lightness < 0.23f;
}

bool TintDiscordAccent(SceneQuad& quad, SceneColor accent, bool keepColor)
{
    // Buttons, banners and translucent highlights share a fill. Hover uses
    // a darker blue. Only match the two original paints, before tinting.
    auto& color = quad.color;
    if (quad.tag != 0 || color.alpha <= 0 || color.alpha > 1) return false;
    static const auto blue = ToSceneColor(DefaultDiscordAccent);
    static const auto hover = ToSceneColor({0x4452BB, 100});
    auto const matches = [&](SceneColor const& source) {
        return std::abs(color.hue - source.hue) < .0001f &&
               std::abs(color.saturation - source.saturation) < .0001f &&
               std::abs(color.lightness - source.lightness) < .0001f;
    };
    if (!matches(blue)) {
        if (!matches(hover)) return false;
        accent.lightness *= hover.lightness / blue.lightness;
    }
    if (keepColor) {
        color.alpha *= accent.alpha;
    } else {
        accent.alpha *= color.alpha;
        color = accent;
    }
    return true;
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

bool TooltipFill(SceneQuad const& q)
{
    // Phoenix composites the fade independently. Its first ordinary paint
    // is already opaque, whether the bubble is above, below or beside a button.
    static const auto fill = ToSceneColor({0x242429, 100});
    auto const& c = q.color;
    if (std::abs(c.hue - fill.hue) > .002f ||
        std::abs(c.saturation - fill.saturation) > .002f ||
        std::abs(c.lightness - fill.lightness) > .002f) return false;
    // Rounded bodies can arrive as one quad or a center and four edge clips.
    // A window-wide scissor on a flat button is not a rounded center.
    auto const& b = q.bounds;
    auto const& cull = q.clip;
    return q.corners != std::array<float, 4>{} ||
           (cull.x > b.x && cull.y > b.y && cull.width < b.width && cull.height < b.height);
}

bool Contains(SceneRect const& outer, SceneRect const& inner)
{
    return inner.x >= outer.x && inner.y >= outer.y &&
           inner.x + inner.width <= outer.x + outer.width &&
           inner.y + inner.height <= outer.y + outer.height;
}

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

// Collect the same geometry used for the palette. Keep it even at zero
// strength so a live slider edit needs no redraw from Phoenix.
void AddRegion(std::vector<BlurRegion>* regions, Area area, SceneRect window, SceneRect bounds,
               SceneRect clip, float radius = 0)
{
    if (!regions) return;
    auto const left = std::max({0.f, bounds.x, clip.x});
    auto const top = std::max({0.f, bounds.y, clip.y});
    auto const right = std::min({window.width, bounds.x + bounds.width, clip.x + clip.width});
    auto const bottom = std::min({window.height, bounds.y + bounds.height, clip.y + clip.height});
    if (!(right > left && bottom > top)) return;
    SceneRect const rect{left, top, right - left, bottom - top};
    radius = std::isfinite(radius) ? std::clamp(radius, 0.f, std::min(rect.width, rect.height) * .5f) : 0;
    if (!regions->empty() && regions->back().area == area && regions->back().bounds == rect) {
        regions->back().radius = std::max(regions->back().radius, radius);
        return;
    }
    regions->push_back({area, rect, radius});
}

void TintShadows(std::span<SceneQuad> scene, SceneColor tint, float rail, float navigation, float title, float scale,
                 std::vector<BlurRegion>* regions)
{
    // Phoenix fades scrolling content into the original opaque background.
    // Find the panels before tinting their fills. Their clips can appear on
    // either side of the fade in draw order.
    auto const near = [scale](float a, float b) { return std::abs(a - b) <= 1.5f * scale; };
    auto const& window = scene.front().bounds;
    float const inset = 8 * scale;
    for (auto& quad : scene) {
        if (quad.tag != SceneQuad::LinearGradient || quad.widths != std::array<float, 4>{}) continue;
        auto& b = quad.bounds;
        auto const& clip = quad.clip;
        auto const& source = quad.stops[0].color;
        if (!(source.lightness >= 0 && source.lightness < .23f &&
              source.saturation >= 0 && source.saturation <= .28f)) continue;
        if (quad.angle == 180 && near(b.height, 16 * scale)) {
            bool const onRail = near(b.x, 0) && near(b.width, rail);
            if (!onRail && (!near(b.x, navigation) || b.width < 160 * scale)) continue;
            // Match the outer fill by its width. The composer's inset fill
            // is two pixels narrower and often comes last in draw order.
            auto const panel = std::ranges::find_if(scene, [&](SceneQuad const& candidate) {
                auto const& r = candidate.bounds;
                if (!near(r.x, b.x + inset) || !near(r.y, b.y) || r.height < 28 * scale ||
                    !near(r.y + r.height, window.height - inset) || !Dark(candidate)) return false;
                return onRail ? near(r.x + r.width, navigation - inset) : near(r.width, b.width);
            });
            if (panel == scene.end()) continue;

            // The original strip starts 8 px left of the panel and ends
            // inside it. End the fade at its straight top edge instead.
            auto const& edge = panel->bounds;
            b = {edge.x + inset, edge.y - inset, edge.width - 2 * inset, inset};
            quad.corners = {inset, inset, 0, 0};
        } else {
            // Only the narrow fade at the right edge of the chat title.
            if (quad.angle != 90 || !near(b.width, inset) || !near(b.height, 32 * scale) ||
                !near(b.y, title + inset) || !near(clip.x, navigation + 2 * inset) ||
                !near(clip.y, b.y) || !near(clip.height, b.height) ||
                !near(clip.x + clip.width, b.x + b.width)) continue;
        }
        quad.stops[0] = {{tint.hue, tint.saturation, tint.lightness, 0}, 0};
        quad.stops[1] = {tint, 1};
        AddRegion(regions, Shadows, window, b, clip, quad.corners[0]);
        if (!tint.alpha) quad.clip.height = 0; // Skip even the gradient shader's alpha dithering.
    }
}

struct HomeSlot {
    SceneRect button, visible;
    uint32_t order;
};

// The rail mask stays put as Home, pending DMs and the divider scroll.
std::optional<HomeSlot> HomeTile(std::span<SceneQuad const> scene)
{
    for (auto const& quad : scene) {
        auto const& rect = quad.bounds;
        auto const& rail = quad.clip;
        if (quad.order != scene.front().order || quad.tag != 0 || rail.x != 0 ||
            rail.width < 32 || rail.width > 360 || rail.height < rail.width) continue;
        auto const unit = rail.width / 72;
        auto const near = [unit](float a, float b) { return std::abs(a - b) <= 1.5f * unit; };
        if (rect.height > 0 && rect.height <= 2 * unit && near(rect.width, 32 * unit) &&
            near(rect.x, 20 * unit) && rail.y > 0 && rect.y <= rail.y + rail.height) {
            float top = rect.y - 48 * unit;
            // Unread DMs get their own rows above the first divider. Their
            // short left markers and notification badges move with them.
            // Count them even when the last one occupies Home's usual spot.
            for (size_t rows = 0; rows < scene.size() && top + 40 * unit > rail.y; ++rows) {
                bool const pending = std::ranges::any_of(scene, [&](SceneQuad const& part) {
                    if (part.tag != 0) return false;
                    auto const& b = part.bounds;
                    bool const marker = near(b.x, -12 * unit) && near(b.width, 16 * unit) &&
                        near(b.height, 8 * unit) && near(b.y, top + 16 * unit);
                    bool const badge = near(b.x + b.width, 56 * unit) && b.width >= 15 * unit &&
                        b.width <= 36 * unit && near(b.height, 16 * unit) && near(b.y, top + 24 * unit);
                    return marker || badge;
                });
                if (!pending) break;
                top -= 48 * unit;
            }
            if (top > rail.y + unit || top + 40 * unit <= rail.y) return {};
            SceneRect const button{16 * unit, top, 40 * unit, 40 * unit};
            auto const visibleTop = std::max(top, rail.y);
            auto const below = scene.front().order;
            // Home's glyph is still visible in the layer just above the rail.
            // Start the next layer with our icon, before any popup in it.
            HomeSlot slot{button, {button.x, visibleTop, button.width, top + button.height - visibleTop}, below + 2};
            auto const& tile = slot.visible;
            for (auto const& q : scene) {
                if (q.order <= below || q.tag != 0 || q.color.alpha <= 0) continue;
                auto const& b = q.bounds;
                auto const& c = q.clip;
                auto const left = std::max(b.x, c.x), right = std::min(b.x + b.width, c.x + c.width);
                auto const clippedTop = std::max(b.y, c.y), bottom = std::min(b.y + b.height, c.y + c.height);
                if (right <= tile.x || left >= tile.x + tile.width ||
                    bottom <= tile.y || clippedTop >= tile.y + tile.height) continue;
                bool const covers = left <= tile.x && clippedTop <= tile.y &&
                                    right >= tile.x + tile.width && bottom >= tile.y + tile.height;
                if (covers && q.color.alpha >= 1 && q.corners == std::array<float, 4>{}) return {};
                // A tooltip can cover just a corner. Only lower Home for
                // paints extending outside the button, never its own hover.
                if (covers || !Contains(button, b))
                    slot.order = std::min(slot.order, q.order);
            }
            return slot;
        }
    }
    return {};
}

size_t HomeInsertion(std::span<SceneQuad const> scene, HomeSlot const& slot)
{
    return static_cast<size_t>(std::ranges::find_if(scene, [&](SceneQuad const& q) {
        return q.order >= slot.order;
    }) - scene.begin());
}

// A solid rounded fill is often split into its rectangular center and four
// curved edges. One rounded quad paints the same area if the clips tile it
// exactly. Border strips, partial masks and gradients must stay separate.
bool CompleteFill(std::span<SceneQuad const> parts)
{
    auto const& center = parts.front();
    auto const& edge = parts[1];
    if (center.tag != 0 || center.color.alpha <= 0 ||
        center.widths != std::array<float, 4>{} || center.corners != std::array<float, 4>{}) return false;
    auto const& bounds = center.bounds;
    auto const& inner = center.clip;
    if (inner.x <= bounds.x || inner.y <= bounds.y || inner.width <= 0 || inner.height <= 0 ||
        inner.x + inner.width >= bounds.x + bounds.width || inner.y + inner.height >= bounds.y + bounds.height) return false;
    for (auto const& part : parts.subspan(1)) {
        if (part.tag != 0 || part.order != center.order || !SameBounds(part.bounds, bounds) ||
            part.colorSpace != center.colorSpace || part.color.hue != center.color.hue ||
            part.color.saturation != center.color.saturation || part.color.lightness != center.color.lightness ||
            part.color.alpha != center.color.alpha || part.widths != center.widths || part.corners != edge.corners) return false;
    }
    auto const matches = [](SceneRect r, float l, float t, float right, float bottom) {
        return std::abs(r.x - l) < .01f && std::abs(r.y - t) < .01f &&
               std::abs(r.x + r.width - right) < .01f && std::abs(r.y + r.height - bottom) < .01f;
    };
    float const right = bounds.x + bounds.width;
    float const bottom = bounds.y + bounds.height;
    float const middle = inner.y + inner.height;
    return matches(edge.clip, bounds.x, bounds.y, right, inner.y) &&
           matches(parts[2].clip, bounds.x, middle, right, bottom) &&
           matches(parts[3].clip, bounds.x, inner.y, inner.x, middle) &&
           matches(parts[4].clip, inner.x + inner.width, inner.y, right, middle);
}

constexpr size_t FlameParts = 12;

void DrawFlame(std::span<SceneQuad> parts, HomeSlot const& slot, Profile const& profile, float phase)
{
    // All coordinates are local to the 40-unit Home button.
    auto const& tile = slot.button;
    float const scale = tile.width / 40;
    auto const local = [&](SceneRect r) -> SceneRect {
        return {tile.x + r.x * scale, tile.y + r.y * scale, r.width * scale, r.height * scale};
    };
    size_t index{};
    auto const shape = [&](SceneRect r, float radius, SceneColor color) -> SceneQuad& {
        auto& q = parts[index++];
        q = {};
        q.bounds = q.clip = local(r);
        q.order = slot.order;
        q.corners.fill(radius * scale);
        q.color = color;
        return q;
    };
    auto const disc = [&](float x, float y, float radius, SceneColor color) -> SceneQuad& {
        return shape({x - radius, y - radius, radius * 2, radius * 2}, radius, color);
    };
    auto const base = ToSceneColor({profile.palette[Servers].rgb, 100});
    auto const accent = ToSceneColor({profile.homeIcon.rgb, 100});
    auto const wave = std::sin(phase * 6.2831853f);
    auto const flicker = std::sin(phase * 12.566371f + .8f);
    auto outer = accent;
    outer.lightness = .56f + .035f * flicker;
    auto inner = accent;
    inner.hue = std::fmod(inner.hue + .034f, 1.f);
    inner.lightness = .80f + .035f * wave;
    auto const tip = 5.f + 1.4f * wave;
    auto const sway = wave * 1.45f;
    shape({0, 0, 40, 40}, 10, base);
    disc(20, 23, 12, outer);
    disc(14 + sway, 17 + tip - 5, 12, outer).clip = local({11, tip, 17, 15});
    disc(5 + sway, tip, 13, base).clip = local({7, 2, 14, 15});
    disc(21, 21, 11, outer).clip = local({24, 9, 9, 16});
    disc(21, 10 + flicker, 6, base).clip = local({24, 7, 5, 10});
    disc(21, 26 + wave, 7.5f, inner);
    disc(16 - sway, 23 + wave, 9, inner).clip = local({16, 13, 11, 13});
    if (parts.size() == FlameParts) {
        disc(12 - sway, 14 + wave, 8, outer).clip = local({14, 13, 9, 9});
        disc(22, 23 + wave, 4, outer).clip = local({24, 17, 4, 9});
        for (auto offset : {0.f, .5f}) {
            float const age = std::fmod(phase + offset, 1.f);
            auto ember = inner;
            ember.alpha = std::sin(age * 3.14159265f);
            disc((offset == 0 ? 8.f : 32.f) + wave, 16 - age * 12, .95f, ember);
        }
    }
    for (auto& q : parts) {
        auto& mask = q.clip;
        auto const bottom = mask.y + mask.height;
        mask.y = std::max(mask.y, slot.visible.y);
        mask.height = std::max(0.f, bottom - mask.y);
        if (!mask.height) q.color.alpha = 0;
    }
}

}

bool TintScene(std::span<SceneQuad> quads, Profile const& profile, float scale, bool opaque,
               bool* popupVisible, std::vector<BlurRegion>* regions)
{
    if (regions) regions->clear();
    if (opaque) regions = nullptr;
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
        if (quad.order == quads.front().order && Dark(quad) &&
            bounds.x >= 40 * scale && bounds.x <= 112 * scale && bounds.y <= 55 * scale &&
            bounds.width >= 135 * scale && bounds.width <= 440 * scale && bounds.height >= size.height * 0.57f) {
            rail = bounds.x;
            navigation = bounds.x + bounds.width;
            title = std::clamp(bounds.y, 26 * scale, 42 * scale);
            break;
        }
    }

    AddRegion(regions, WindowBase, size, size, size);
    TintShadows(quads, colors[Shadows], rail, navigation, title, scale, regions);
    auto const split = quads.size() >= 3 && Root(quads[1], size) && Root(quads[2], size) &&
                       Dark(quads[1]) && Dark(quads[2]) && quads[1].order == quads[0].order && quads[2].order == quads[0].order;
    auto const popout = FindProfilePanel(quads, 300, scale, quads[0].order + 1);
    auto const details = FindProfilePanel(quads, 400, scale, quads[0].order + 1);
    auto const fullProfile = FindFullProfile(quads, details, size, scale);
    bool const tintAccent = profile.palette[DiscordAccent] != DefaultDiscordAccent;
    bool const keepAccentColor = profile.palette[DiscordAccent].rgb == DefaultDiscordAccent.rgb;
    bool chatScrim{}, popup{};
    SceneQuad const* tooltip{};
    unsigned roots = 0;
    size_t groupedUntil{};
    auto const collect = [&](size_t i, Area area) {
        if (!regions || i < groupedUntil) return;
        auto const& q = quads[i];
        auto radius = *std::max_element(q.corners.begin(), q.corners.end());
        auto clip = q.clip;
        // Phoenix splits a rounded fill into a center and four narrow strips.
        // Using their separate masks would leave sharp seams inside the card.
        if (i + RoundedPanelQuads <= quads.size()) {
            auto const group = quads.subspan(i, RoundedPanelQuads);
            if (i == popout || CompleteFill(group)) {
                clip = q.bounds;
                for (auto const& part : group)
                    radius = std::max(radius, *std::max_element(part.corners.begin(), part.corners.end()));
                groupedUntil = i + RoundedPanelQuads;
            }
        }
        auto const count = regions->size();
        AddRegion(regions, area, size, q.bounds, clip, radius);
        if (area == ProfileCard && regions->size() != count) regions->back().source = i;
    };
    for (size_t i = 0; i < quads.size(); ++i) {
        auto& quad = quads[i];
        bool const floating = quad.order > quads.front().order;
        if (i == fullProfile || (popout && i >= *popout && i < *popout + RoundedPanelQuads)) {
            collect(i, ProfileCard);
            quad.color = colors[ProfileCard];
            continue;
        }
        if (fullProfile && details && i >= *details && i < *details + RoundedPanelQuads) {
            quad.color.alpha = 0; // The outer profile already supplies the selected background.
            continue;
        }
        // Keep the entire tooltip, including borders and shortcut keys,
        // out of the color and blur passes. Profile panels take precedence.
        if (floating && tooltip && quad.order >= tooltip->order && Contains(tooltip->bounds, quad.bounds)) continue;
        if (tintAccent && TintDiscordAccent(quad, colors[DiscordAccent], keepAccentColor)) continue;
        if (!Dark(quad, floating ? 0.f : .02f)) continue;
        if (floating && TooltipFill(quad)) {
            tooltip = &quad;
            popup = true;
            continue;
        }
        if (floating && SameBounds(quad.bounds, size)) {
            popup = true;
            continue; // Keep modal dimming and its transitions at the native opacity.
        }
        if (!Root(quad, size)) {
            if (SameBounds(quad.bounds, size)) continue;
            auto const& bounds = quad.bounds;
            // A context menu can overlap the rail or be as tall as the sidebar.
            bool const menu = bounds.width >= 120 * scale && bounds.width <= 480 * scale &&
                              bounds.height >= 38 * scale && quad.color.lightness >= .16f &&
                              quad.color.lightness < .18f;
            if (floating && menu) {
                collect(i, Controls);
                popup = true;
                auto const opacity = quad.color.alpha;
                quad.color = colors[Controls];
                quad.color.alpha = opacity;
                continue;
            }
            auto const area = Classify(quad.bounds, size, rail, navigation, title, scale);
            if (area == AreaCount) continue;
            auto color = colors[area];
            if (area == Controls && (floating || (bounds.x + bounds.width <= rail && bounds.height <= 56 * scale)))
                color.alpha *= quad.color.alpha;
            else if (floating && quad.color.alpha <= .02f) continue;
            if (area == Chat && profile.protectChatText && quad.order == quads[0].order &&
                std::abs(bounds.x - navigation) <= 5 * scale && bounds.y <= title + 58 * scale &&
                bounds.height >= size.height * .55f) {
                color = LegibleChat(color, !opaque && !chatScrim);
                chatScrim = true;
            }
            collect(i, area);
            quad.color = color;
        } else if (split && i == 1) {
            quad.bounds = quad.clip = {0, 0, size.width, title};
            quad.color = colors[TitleBar];
            collect(i, TitleBar);
        } else if (split && i == 2) {
            quad.bounds = quad.clip = {0, title, rail, size.height - title};
            quad.color = colors[Servers];
            collect(i, Servers);
        } else {
            quad.color = roots++ == 0 ? base : duplicate;
        }
    }
    if (popupVisible) *popupVisible = popup;
    return true;
}

// The glass is painted immediately below the original profile fill. The
// profile tint, foreground text and avatar stay in their normal paint order.
std::vector<SceneQuad> ProfileGlass(FrostGrid const& grid, BlurRegion const& card, uint32_t order)
{
    if (card.area != ProfileCard || !grid.cols || !grid.rows || grid.cols > 128 || grid.rows > 128 ||
        grid.rgb.size() != (grid.cols + 1) * (grid.rows + 1)) return {};
    std::vector<SceneQuad> glass;
    glass.reserve(grid.cols * grid.rows);
    auto const& b = card.bounds;
    auto const edge = [](float start, float length, uint32_t n, uint32_t total) {
        return n == 0 ? start : n == total ? start + length : std::round(start + length * n / total);
    };
    for (uint32_t row = 0; row < grid.rows; ++row) {
        auto const top = edge(b.y, b.height, row, grid.rows);
        auto const bottom = edge(b.y, b.height, row + 1, grid.rows);
        for (uint32_t col = 0; col < grid.cols; ++col) {
            auto const left = edge(b.x, b.width, col, grid.cols);
            auto const right = edge(b.x, b.width, col + 1, grid.cols);
            if (!(right > left && bottom > top)) continue;
            auto const i = row * (grid.cols + 1) + col;
            auto& cell = glass.emplace_back();
            cell.order = order;
            cell.clip = {left, top, right - left, bottom - top};
            cell.bounds = cell.clip;
            if ((left < b.x + card.radius || right > b.x + b.width - card.radius) &&
                (top < b.y + card.radius || bottom > b.y + b.height - card.radius)) {
                cell.bounds = b;
                cell.corners.fill(card.radius);
            }
            auto const j = i + grid.cols + 1;
            auto const tl = grid.rgb[i], tr = grid.rgb[i + 1], bl = grid.rgb[j], br = grid.rgb[j + 1];
            if (tl == tr && tl == bl && tl == br) {
                cell.color = ToSceneColor({tl, 100});
                continue;
            }

            // Fit a single gradient along the strongest direction of RGB change.
            // This preserves vertical and diagonal ramps with one quad per cell.
            float mean[3], dx[3], dy[3];
            float xx = 0, yy = 0, xy = 0;
            for (int c = 0; c < 3; ++c) {
                auto channel = [c](uint32_t color) { return float((color >> (8 * c)) & 255); };
                auto const a = channel(tl), b0 = channel(tr), d = channel(bl), e = channel(br);
                mean[c] = (a + b0 + d + e) * .25f;
                dx[c] = ((b0 - a) + (e - d)) * .5f / cell.clip.width;
                dy[c] = ((d - a) + (e - b0)) * .5f / cell.clip.height;
                xx += dx[c] * dx[c];
                yy += dy[c] * dy[c];
                xy += dx[c] * dy[c];
            }
            auto const theta = .5f * std::atan2(2 * xy, xx - yy);
            auto const nx = xy == 0 ? float(xx >= yy) : std::cos(theta);
            auto const ny = xy == 0 ? float(xx < yy) : std::sin(theta);
            auto const span = nx * cell.clip.width + std::abs(ny) * cell.clip.height;
            auto const rgb = [&](float distance) {
                uint32_t color = 0;
                for (int c = 0; c < 3; ++c) {
                    auto const value = mean[c] + distance * (dx[c] * nx + dy[c] * ny);
                    color |= static_cast<uint32_t>(std::lround(std::clamp(value, 0.f, 255.f))) << (8 * c);
                }
                return color;
            };
            auto const start = rgb(-span * .5f), end = rgb(span * .5f);
            cell.color = ToSceneColor({start, 100});
            if (start == end) continue;

            // Rounded corners use the full card as bounds, so project the
            // clipped cell onto the same CSS gradient axis as the full card.
            auto const& bounds = cell.bounds;
            auto const length = nx * bounds.width + std::abs(ny) * bounds.height;
            auto const offset = nx * (left - bounds.x) + ny *
                (ny >= 0 ? top - bounds.y : bottom - (bounds.y + bounds.height));
            cell.tag = SceneQuad::LinearGradient;
            cell.angle = xy == 0 ? (xx >= yy ? 90.f : 180.f) : 90.f + theta * (180.f / 3.14159265f);
            cell.stops[0] = {cell.color, std::clamp(offset / length, 0.f, 1.f)};
            cell.stops[1] = {ToSceneColor({end, 100}), std::clamp((offset + span) / length, 0.f, 1.f)};
        }
    }
    return glass;
}

std::optional<SceneRect> PaintHomeFlame(std::span<SceneQuad> quads, Profile const& profile, float phase)
{
    if (profile.homeIcon.mode != HomeIconMode::Flame || quads.size() < 5) return {};
    auto const slot = HomeTile(quads);
    if (!slot) return {};
    auto const& tile = slot->visible;

    // Use only existing paint slots. Leave the frame unchanged unless we can
    // represent both the complete original fills and the entire button.
    std::array<size_t, FlameParts / 4> fills{};
    size_t count{};
    for (size_t i = 1; i < quads.size(); ++i) {
        // A popup may be painted in a different batch from its edges.
        // Leave those clips alone even in the compact fallback.
        if (quads[i].order == quads.front().order &&
            count < fills.size() && i + RoundedPanelQuads <= quads.size() &&
            CompleteFill(quads.subspan(i, RoundedPanelQuads))) {
            fills[count++] = i;
            i += RoundedPanelQuads - 1;
        }
    }
    if (count < 2) return {};
    size_t target{};
    size_t nextFill{};
    for (size_t i = 0; i < quads.size(); ++i) {
        if (nextFill < count && i == fills[nextFill]) {
            auto fill = quads[i + 1];
            fill.clip = fill.bounds;
            quads[target++] = fill;
            ++nextFill;
            i += RoundedPanelQuads - 1;
        } else {
            quads[target++] = quads[i];
        }
    }
    auto const kept = quads.first(target);
    auto const insertion = HomeInsertion(kept, *slot);
    DrawFlame(quads.subspan(target), *slot, profile, phase);
    std::rotate(quads.begin() + insertion, quads.begin() + target, quads.end());
    return tile;
}

std::optional<SceneRect> AddHomeFlame(std::vector<SceneQuad>& quads, Profile const& profile, float phase)
{
    if (profile.homeIcon.mode != HomeIconMode::Flame) return {};
    auto const slot = HomeTile(quads);
    if (!slot) return {};
    std::array<SceneQuad, FlameParts> flame{};
    DrawFlame(flame, *slot, profile, phase);
    quads.insert(quads.begin() + HomeInsertion(quads, *slot), flame.begin(), flame.end());
    return slot->visible;
}

std::optional<SceneRect> PaintHomeImage(std::vector<SceneQuad>& quads, Profile const& profile,
                                        std::span<uint32_t const> pixels)
{
    if (profile.homeIcon.mode != HomeIconMode::Image || pixels.size() != HomeImageSide * HomeImageSide) return {};
    auto const slot = HomeTile(quads);
    if (!slot) return {};
    auto const order = slot->order;
    auto const position = HomeInsertion(quads, *slot);
    auto const previousSize = quads.size();
    auto const& tile = slot->button;
    float const scale = tile.width / 40;
    auto const background = profile.palette[Servers].rgb;
    auto const inset = (40.f - HomeImageSide) * .5f * scale;
    quads.reserve(quads.size() + pixels.size() + 1);
    auto& base = quads.emplace_back();
    base.bounds = tile;
    base.clip = slot->visible;
    base.corners.fill(10 * scale);
    base.order = order;
    base.color = ToSceneColor({background, 100});

    // The image is premultiplied. Flatten translucent edges on the opaque
    // Home tile so that transparent pixels never reveal the old logo.
    auto const composite = [background](uint32_t pixel) {
        auto const remaining = 255 - (pixel >> 24);
        auto const channel = [&](unsigned shift) {
            return ((pixel >> shift) & 255) + (((background >> shift) & 255) * remaining + 127) / 255;
        };
        return (channel(16) << 16) | (channel(8) << 8) | channel(0);
    };
    // Merge flat horizontal runs and share rounded pixel boundaries at
    // fractional DPI. All coordinates remain relative to this frame's rail.
    auto const x = [&](size_t col) { return std::round(tile.x + inset + col * scale); };
    auto const y = [&](size_t row) { return std::round(tile.y + inset + row * scale); };
    for (size_t row = 0; row < HomeImageSide; ++row) {
        auto const top = std::max(y(row), slot->visible.y);
        auto const bottom = y(row + 1);
        if (bottom <= top) continue;
        auto const line = pixels.subspan(row * HomeImageSide, HomeImageSide);
        for (size_t col = 0; col < line.size();) {
            auto const start = col;
            auto const pixel = line[col++];
            while (col < line.size() && line[col] == pixel) ++col;
            if (!(pixel >> 24)) continue;
            auto& run = quads.emplace_back();
            run.order = order;
            run.bounds = run.clip = {x(start), top, x(col) - x(start), bottom - top};
            run.color = ToSceneColor({composite(pixel), 100});
        }
    }
    std::rotate(quads.begin() + position, quads.begin() + previousSize, quads.end());
    return slot->visible;
}

}
