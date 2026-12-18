#include "PhoenixScene.h"
#include "Frost.h"

#include <algorithm>
#include <cmath>
#include <numbers>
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
    color.saturation = std::min(1.f, delta / (1.0f - std::abs(2.0f * lightness - 1.0f)));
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

bool TooltipColor(SceneColor const& c)
{
    static const auto fill = ToSceneColor({0x242429, 100});
    return std::abs(c.hue - fill.hue) <= .002f &&
           std::abs(c.saturation - fill.saturation) <= .002f &&
           std::abs(c.lightness - fill.lightness) <= .002f && c.alpha > 0 && c.alpha <= 1;
}

bool TooltipFill(SceneQuad const& q)
{
    if (!TooltipColor(q.color)) return false;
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

void TintBubble(SceneColor& color, SceneColor tint)
{
    // Keep Phoenix in charge of opacity (including the fade of the group).
    // Keep light labels readable even with a very bright Controls swatch.
    tint.lightness = std::min(tint.lightness, .34f);
    tint.alpha = color.alpha;
    color = tint;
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

std::optional<SceneRect> SettingsSearchShadow(std::span<SceneQuad const> scene, SceneQuad const& fade)
{
    // The settings list fades down from the bottom of its search field.
    // Measure against the field itself so Discord zoom can differ from DPI.
    auto const& b = fade.bounds;
    auto const& from = fade.stops[0].color;
    auto const& to = fade.stops[1].color;
    if (fade.order <= scene.front().order || fade.angle != 180 || b.height < 16 || b.height > 200 ||
        !(from.alpha >= 0 && from.alpha <= 1) || to.alpha != 0 ||
        from.hue != to.hue || from.saturation != to.saturation || from.lightness != to.lightness ||
        fade.stops[0].position != 0 || fade.stops[1].position != 1) return {};
    auto const unit = b.height / 40.f;
    auto const near = [unit](float a, float b) { return std::abs(a - b) <= std::max(1.25f, unit * 1.5f); };
    if (!near(b.width, 224 * unit) || !near(b.x, fade.clip.x + 12 * unit) ||
        fade.clip.height < 4 * b.height || !Contains(fade.clip, b)) return {};
    for (auto const& q : scene) {
        auto const& field = q.bounds;
        if (q.order + 1 != fade.order || q.tag != 0 || !near(field.height, b.height) ||
            !near(field.x, b.x + 4 * unit) || !near(field.x + field.width, b.x + b.width) ||
            !near(field.y + field.height, b.y) || !Contains(fade.clip, field)) continue;
        // The native 40px strip overhangs one edge and covers the first row.
        // Anchor it to the straight part of the rounded input instead.
        return SceneRect{field.x + 8 * unit, field.y + field.height, field.width - 16 * unit, 10 * unit};
    }
    return {};
}

uint32_t TintShadows(std::span<SceneQuad> scene, SceneColor tint, float rail, float navigation, float title, float scale,
                     std::vector<BlurRegion>* regions)
{
    // Phoenix fades scrolling content into the original opaque background.
    // Find the panels before tinting their fills. Their clips can appear on
    // either side of the fade in draw order.
    auto const near = [scale](float a, float b) { return std::abs(a - b) <= 1.5f * scale; };
    auto const& window = scene.front().bounds;
    float const inset = 8 * scale;
    uint32_t settingsOrder{};
    for (auto& quad : scene) {
        if (quad.tag != SceneQuad::LinearGradient || quad.widths != std::array<float, 4>{}) continue;
        auto& b = quad.bounds;
        auto const& clip = quad.clip;
        auto const& source = quad.stops[0].color;
        if (!(source.lightness >= 0 && source.lightness < .23f &&
              source.saturation >= 0 && source.saturation <= .28f)) continue;
        if (auto const search = SettingsSearchShadow(scene, quad)) {
            settingsOrder = quad.order;
            auto color = tint;
            color.alpha *= source.alpha; // Preserve the scroll animation in both directions.
            b = *search;
            auto const radius = b.height * .5f;
            quad.corners = {0, 0, radius, radius};
            quad.stops[0] = {color, 0};
            color.alpha = 0;
            quad.stops[1] = {color, 1};
            if (quad.stops[0].color.alpha > 0) AddRegion(regions, Shadows, window, b, clip, radius);
            else quad.clip.height = 0;
            continue;
        }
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
    return settingsOrder;
}

struct HomeSlot {
    SceneRect button, visible;
    std::array<SceneBitmap*, 2> sprites{};
};

// Identify Home by the two paints in the current rail, never by a rectangle
// from a previous frame. The root and glyph may reuse different cached clips.
std::optional<HomeSlot> HomeTile(std::span<SceneQuad const> scene, std::span<SceneBitmap> artwork,
                                 HomeArtworkKey* known)
{
    auto const order = scene.front().order;
    auto const divider = std::ranges::find_if(scene, [order](SceneQuad const& q) {
        auto const& r = q.bounds;
        auto const& rail = q.clip;
        auto const unit = rail.width / 72;
        return q.order == order && q.tag == 0 && rail.x == 0 && rail.y > 0 &&
               rail.width >= 32 && rail.width <= 360 && rail.height >= rail.width &&
               r.height > 0 && r.height <= 2 * unit && std::abs(r.width - 32 * unit) <= 1.5f * unit &&
               std::abs(r.x - 20 * unit) <= 1.5f * unit && r.y <= rail.y + rail.height;
    });
    if (divider == scene.end()) return {};
    auto const& rail = divider->clip;
    auto const unit = rail.width / 72;
    float const side = 40 * unit, pitch = 48 * unit;
    auto const near = [](float a, float b) { return std::abs(a - b) <= 1.01f; };
    HomeSlot slot{};
    HomeArtworkKey current{};
    for (auto& art : artwork) {
        auto const& clip = art.clip;
        auto const& b = art.bounds;
        auto const relativeY = b.y - clip.y;
        if (!near(b.x, 16 * unit) || !near(b.width, side) || !near(b.height, side) ||
            !near(clip.x, rail.x) || !near(clip.width, rail.width) ||
            !(relativeY <= unit && relativeY + side > 0)) continue;
        // A resize often leaves the old bottom edge in the cached artwork.
        // Only the mask over the visible part of Home has to agree.
        auto const index = art.order - order;
        if (index >= slot.sprites.size() || slot.sprites[index] || art.kind != 1 ||
            !(art.opacity > 0 && art.opacity <= 1) || art.width <= 0 || art.width != art.height ||
            art.width > 512 || art.corners != std::array<float, 4>{} ||
            !(clip.height >= relativeY + side - 1.01f && std::isfinite(clip.height))) return {};
        slot.sprites[index] = &art;
        current.parts[index] = {art.texture, art.tile, art.x, art.y, art.width};
    }
    auto const [base, glyph] = slot.sprites;
    if (!base || !glyph) return {};
    float const offset = base->bounds.y - base->clip.y;
    if (!near(offset, glyph->bounds.y - glyph->clip.y) ||
        !near(base->bounds.x, glyph->bounds.x) || !near(base->bounds.width, glyph->bounds.width) ||
        !near(base->bounds.height, glyph->bounds.height)) return {};

    // A notification can move the divider before its badge exists. Check
    // the row spacing, without requiring every intervening badge to paint.
    // A transient hover marker alone is not evidence that Home became a DM.
    auto const top = rail.y + offset;
    auto const gap = divider->bounds.y - top;
    auto const rows = std::round(gap / pitch);
    auto const recognized = known && current.parts[0] != current.parts[1] && *known == current;
    if (!(gap >= side && std::isfinite(gap))) return {};
    if (!recognized && (!near(gap, rows * pitch) || base->opacity != 1 || glyph->opacity != 1)) return {};
    slot.button = {16 * unit, top, side, side};
    slot.visible = {slot.button.x, std::max(top, rail.y), side, side + std::min(offset, 0.f)};
    auto const& tile = slot.visible;
    auto const aligned = [unit](float a, float b) { return std::abs(a - b) <= 1.5f * unit; };
    for (auto const& q : scene) {
        if (q.tag != 0) continue;
        auto const& b = q.bounds;
        // A scrolled unread avatar can occupy the exact Home position.
        bool const badge = aligned(b.x + b.width, 56 * unit) && b.width >= 15 * unit &&
            b.width <= 36 * unit && aligned(b.height, 16 * unit) && aligned(b.y, top + 24 * unit);
        bool const marker = aligned(b.x, -12 * unit) && aligned(b.width, 16 * unit) &&
            aligned(b.height, 8 * unit) && aligned(b.y, top + 16 * unit);
        if (badge || (marker && !recognized)) return {};
        if (q.order <= order || q.color.alpha < 1 || q.corners != std::array<float, 4>{}) continue;
        auto const& c = q.clip;
        if (std::max(b.x, c.x) <= tile.x && std::max(b.y, c.y) <= tile.y &&
            std::min(b.x + b.width, c.x + c.width) >= tile.x + tile.width &&
            std::min(b.y + b.height, c.y + c.height) >= tile.y + tile.height) return {};
    }
    if (known) *known = current;
    return slot;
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

}

bool TintTooltipLayer(std::span<SceneQuad> quads, Profile const& profile)
{
    // Animated tooltips have their own scene, with no window background.
    // Require the complete rounded body, never recolor an arbitrary layer.
    if (quads.size() < RoundedPanelQuads) return false;
    auto const body = quads.first(RoundedPanelQuads);
    auto const& first = body.front();
    if (!std::ranges::all_of(body, [&](SceneQuad const& part) {
            return part.order == first.order && part.bounds == first.bounds &&
                   Dark(part, 0) && TooltipFill(part);
        })) return false;
    auto const tint = ToSceneColor(profile.palette[Controls]);
    for (auto& part : body) TintBubble(part.color, tint);
    return true;
}

bool TintTooltipArrows(std::span<SceneSymbol> symbols, std::span<SceneRect const> bodies, Profile const& profile)
{
    // The triangular pointer is a monochrome icon, not part of the rounded
    // fill. Its center lies just outside one edge, including on clipped tips.
    bool changed{};
    auto const tint = ToSceneColor(profile.palette[Controls]);
    for (auto& symbol : symbols) {
        auto const& b = symbol.bounds;
        if (symbol.kind != 0 || !TooltipColor(symbol.color) || !(b.width >= 6 && b.width <= 96) ||
            b.width != b.height || symbol.width <= 0 || symbol.width != symbol.height) continue;
        auto const x = b.x + b.width * .5f, y = b.y + b.height * .5f;
        auto const edge = [&](float distance) { return distance >= 0 && distance <= b.width * .4f; };
        if (std::ranges::any_of(bodies, [&](SceneRect const& box) {
            return (x >= box.x && x <= box.x + box.width && (edge(box.y - y) || edge(y - box.y - box.height))) ||
                   (y >= box.y && y <= box.y + box.height && (edge(box.x - x) || edge(x - box.x - box.width)));
        })) {
            TintBubble(symbol.color, tint);
            changed = true;
        }
    }
    return changed;
}

namespace {

void LinearFill(SceneQuad& quad, SceneColor edge, float angle, float from, float to)
{
    quad.tag = SceneQuad::LinearGradient;
    quad.colorSpace = 0;
    quad.angle = angle;
    quad.stops[0] = {quad.color, from};
    quad.stops[1] = {edge, to};
}

// GPUI scales the angle vector by the aspect ratio and chooses extent
// along the dominant axis. Invert that projection to express the gradient
// in screen pixels. Offset is the amount of B at the center of the quad.
void ProjectFill(SceneQuad& quad, SceneColor edge, float gx, float gy, float distance, float offset)
{
    auto const w = quad.bounds.width, h = quad.bounds.height;
    if (!(w > 0 && h > 0 && distance > 0)) return;
    // Keep ties away from the rounding boundary in the shader.
    if (std::abs(std::abs(gx) - std::abs(gy)) < .0001f * std::abs(gy)) gx *= 1.0002f;
    auto const extent = std::abs(gx) > std::abs(gy) ? w : h;
    auto const span = distance / extent;
    auto const from = .5f - offset * span;
    auto const angle = 90.f + std::atan2(gy * w, gx * h) * (180.f / std::numbers::pi_v<float>);
    LinearFill(quad, edge, angle < 0 ? angle + 360.f : angle, from, from + span);
}

void LinearSurface(SceneQuad& quad, SceneColor edge, uint32_t degrees)
{
    auto const angle = static_cast<float>(degrees % 360);
    if (degrees % 90 == 0) return LinearFill(quad, edge, angle, 0, 1);
    // Match the editor: opposite corners reach A and B at any CSS angle.
    auto const radians = (angle - 90.f) * std::numbers::pi_v<float> / 180.f;
    auto const dx = std::cos(radians), dy = std::sin(radians);
    auto const distance = std::abs(dx) * quad.bounds.width + std::abs(dy) * quad.bounds.height;
    ProjectFill(quad, edge, dx, dy, distance, .5f);
}

struct RadialFill {
    size_t source;
    SceneColor edge;
    unsigned side{};
    size_t extra{};
};

constexpr unsigned GridSide = 28;
struct Bands {
    struct Band { float start, length, center; };
    std::array<Band, GridSide> bands;
    unsigned count{};

    Bands(float start, float length, float clip, float visible, unsigned side)
    {
        if (!(length > 0 && length <= 32768 && visible > 0)) return;
        // More samples near the center, where the direction changes fastest.
        // Derive the center before clipping so split rounded panels line up.
        float previous = start;
        for (unsigned i = 1; i <= side; ++i) {
            float const u = 2.f * i / side - 1;
            float const t = .5f + .5f * u * (.2f + .8f * std::abs(u));
            float const next = i == side ? start + length :
                std::clamp(std::round(start + length * t), start, start + length);
            float const left = std::max(previous, clip), right = std::min(next, clip + visible);
            if (right > left)
                bands[count++] = {left, right - left, ((previous - start) + (next - start)) / length - 1};
            previous = next;
        }
    }
};

struct RadialGrid {
    Bands x, y;
    RadialGrid(SceneQuad const& q, unsigned side)
        : x(q.bounds.x, q.bounds.width, q.clip.x, q.clip.width, side),
          y(q.bounds.y, q.bounds.height, q.clip.y, q.clip.height, side) {}
};

void PaintCell(SceneQuad& quad, SceneColor edge, Bands::Band x, Bands::Band y)
{
    // Approximate elliptical distance sqrt(u² + v²) by its tangent in each
    // cell. GPUI interpolates between the stops per pixel. Only the clip
    // changes, keeping the original corners, border and shared center.
    quad.clip = {x.start, y.start, x.length, y.length};
    auto const w = quad.bounds.width, h = quad.bounds.height;
    auto const gx = x.center / w, gy = y.center / h;
    if (gx == 0 && gy == 0) return;
    auto const distance = .5f * std::sqrt((x.center * x.center + y.center * y.center) /
                                          (gx * gx + gy * gy));
    ProjectFill(quad, edge, gx, gy, distance, 0);
}

void ExpandRadial(std::vector<SceneQuad>& quads, std::vector<RadialFill>& fills, std::vector<BlurRegion>* regions)
{
    if (fills.empty()) return;
    // Budget all surfaces together before writing anything. A busy settings
    // sheet gets a coarser mesh, never a partially painted gradient.
    size_t extra{};
    for (unsigned resolution = GridSide; resolution >= 2; resolution -= 2) {
        extra = 0;
        for (auto& fill : fills) {
            auto const& q = quads[fill.source];
            auto const area = q.bounds.width * q.bounds.height;
            unsigned const ideal = area >= 60000 ? GridSide : area >= 12000 ? 18 : 10;
            fill.side = std::max(2u, (resolution * ideal / GridSide) & ~1u);
            RadialGrid const grid(q, fill.side);
            auto const cells = grid.x.count * grid.y.count;
            fill.extra = cells ? cells - 1 : 0;
            extra += fill.extra;
            if (extra > MaxGradientQuads) break;
        }
        if (extra <= MaxGradientQuads) break;
    }
    if (extra > MaxGradientQuads) return;
    if (regions) {
        for (auto& region : *regions) {
            if (region.area != ProfileCard) continue;
            auto const original = region.source;
            for (auto const& fill : fills) {
                if (fill.source >= original) break;
                region.source += fill.extra;
            }
        }
    }

    // Work backwards so no input or drawing order is lost during expansion.
    auto tail = quads.size();
    quads.resize(tail + extra);
    for (auto it = fills.rbegin(); it != fills.rend(); ++it) {
        auto const original = quads[it->source];
        if (extra) std::move_backward(quads.begin() + it->source + 1, quads.begin() + tail, quads.begin() + tail + extra);
        tail = it->source;
        extra -= it->extra;
        size_t out = tail + extra;
        RadialGrid const grid(original, it->side);
        if (!grid.x.count || !grid.y.count) quads[out] = original;
        for (unsigned row = 0; row < grid.y.count; ++row) {
            for (unsigned col = 0; col < grid.x.count; ++col) {
                auto& cell = quads[out++];
                cell = original;
                PaintCell(cell, it->edge, grid.x.bands[col], grid.y.bands[row]);
            }
        }
    }
}

bool TintSceneImpl(std::span<SceneQuad> quads, Profile const& profile, float scale, bool opaque,
                   SceneOverlays* overlays, std::vector<BlurRegion>* regions, bool tintTooltips,
                   std::vector<RadialFill>* radial)
{
    if (overlays) {
        overlays->visible = overlays->settingsShadow = overlays->transient = false;
        overlays->tooltipBodies.clear();
    }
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
    auto const settingsOrder = TintShadows(quads, colors[Shadows], rail, navigation, title, scale, regions);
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
    auto const paint = [&](size_t i, Area area, SceneColor color, bool legible = false, bool scrim = false) {
        auto& q = quads[i];
        q.color = legible ? LegibleChat(color, scrim) : color;
        auto const& style = profile.palette[area];
        if (!SupportsGradient(area) || style.mode == FillMode::Solid || style.rgb == style.rgbB || !q.color.alpha) return;
        auto edge = ToSceneColor({style.rgbB, 100});
        edge.alpha = color.alpha;
        if (legible) edge = LegibleChat(edge, scrim);
        if (style.mode == FillMode::Linear)
            LinearSurface(q, edge, style.angle);
        else if (style.mode == FillMode::Radial && radial)
            radial->push_back({i, edge});
    };
    for (size_t i = 0; i < quads.size(); ++i) {
        auto& quad = quads[i];
        bool const floating = quad.order > quads.front().order;
        if (i == fullProfile || (popout && i >= *popout && i < *popout + RoundedPanelQuads)) {
            collect(i, ProfileCard);
            paint(i, ProfileCard, colors[ProfileCard]);
            continue;
        }
        if (fullProfile && details && i >= *details && i < *details + RoundedPanelQuads) {
            quad.color.alpha = 0; // The outer profile already supplies the selected background.
            continue;
        }
        // Tint all five clips before excluding the border and shortcut keys.
        if (floating && Dark(quad, 0) && TooltipFill(quad)) {
            tooltip = &quad;
            popup = true;
            if (overlays) overlays->transient = true;
            if (tintTooltips) {
                TintBubble(quad.color, colors[Controls]);
                if (overlays && (overlays->tooltipBodies.empty() || overlays->tooltipBodies.back() != quad.bounds))
                    overlays->tooltipBodies.push_back(quad.bounds);
            }
            continue;
        }
        if (floating && tooltip && quad.order >= tooltip->order && Contains(tooltip->bounds, quad.bounds)) continue;
        if (tintAccent && TintDiscordAccent(quad, colors[DiscordAccent], keepAccentColor)) continue;
        if (!Dark(quad, floating ? 0.f : .02f)) continue;
        if (floating && SameBounds(quad.bounds, size)) {
            popup = true;
            if (overlays && quad.order >= settingsOrder) overlays->transient = true;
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
                if (overlays && quad.order >= settingsOrder) overlays->transient = true;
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
            bool const legible = area == Chat && profile.protectChatText && quad.order == quads[0].order &&
                std::abs(bounds.x - navigation) <= 5 * scale && bounds.y <= title + 58 * scale &&
                bounds.height >= size.height * .55f;
            collect(i, area);
            paint(i, area, color, legible, !opaque && !chatScrim);
            if (legible) chatScrim = true;
        } else if (split && i == 1) {
            quad.bounds = quad.clip = {0, 0, size.width, title};
            collect(i, TitleBar);
            paint(i, TitleBar, colors[TitleBar]);
        } else if (split && i == 2) {
            quad.bounds = quad.clip = {0, title, rail, size.height - title};
            collect(i, Servers);
            paint(i, Servers, colors[Servers]);
        } else {
            paint(i, WindowBase, roots++ == 0 ? base : duplicate);
        }
    }
    if (overlays) {
        overlays->visible = popup;
        overlays->settingsShadow = settingsOrder != 0;
    }
    return true;
}

} // namespace

bool TintScene(std::span<SceneQuad> quads, Profile const& profile, float scale, bool opaque,
               SceneOverlays* overlays, std::vector<BlurRegion>* regions, bool tintTooltips)
{
    return TintSceneImpl(quads, profile, scale, opaque, overlays, regions, tintTooltips, nullptr);
}

bool TintScene(std::vector<SceneQuad>& quads, Profile const& profile, float scale, bool opaque,
               SceneOverlays* overlays, std::vector<BlurRegion>* regions, bool tintTooltips)
{
    std::vector<RadialFill> radial;
    if (!TintSceneImpl(quads, profile, scale, opaque, overlays, regions, tintTooltips, &radial)) return false;
    ExpandRadial(quads, radial, regions);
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

std::optional<SceneRect> PaintNativeHome(std::vector<SceneQuad>& quads, std::span<SceneBitmap> artwork,
                                        Profile const& profile, std::span<uint32_t const> pixels, HomeArtworkKey* known)
{
    if (profile.homeIcon.mode == HomeIconMode::Discord || quads.empty() ||
        pixels.size() != HomeImageSide * HomeImageSide) return {};
    auto const slot = HomeTile(quads, artwork, known);
    if (!slot) return {};
    auto const& tile = slot->button;
    auto const order = quads.front().order;

    // Paint in the rail itself, below even the first composited popup frame.
    auto const position = std::ranges::find_if(quads, [order](SceneQuad const& q) {
        return q.order > order;
    }) - quads.begin();
    auto const previousSize = quads.size();
    float const scale = tile.width / 40;
    auto const inset = (40.f - HomeImageSide) * .5f * scale;
    quads.reserve(quads.size() + pixels.size());
    auto const flame = profile.homeIcon.mode == HomeIconMode::Flame;
    auto const tint = ToSceneColor({profile.homeIcon.rgb, 100});
    static auto const ember = ToSceneColor({Ember.flame, 100});
    auto const straight = [&](uint32_t pixel) {
        auto const alpha = pixel >> 24;
        auto const channel = [&](unsigned shift) {
            return std::min(255u, (((pixel >> shift) & 255) * 255 + alpha / 2) / alpha);
        };
        auto color = ToSceneColor({(channel(16) << 16) | (channel(8) << 8) | channel(0), 100});
        if (flame) {
            // Rotate the original flame palette, preserving highlights and sparks.
            color.hue = std::fmod(color.hue + tint.hue - ember.hue + 1.f, 1.f);
            color.saturation *= tint.saturation;
            color.lightness = std::clamp(color.lightness + .5f * (tint.lightness - ember.lightness), 0.f, 1.f);
        }
        color.alpha = alpha / 255.f;
        return color;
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
            run.color = straight(pixel);
        }
    }
    // Even a completely transparent GIF frame or the last clipped pixels
    // must keep the original sprites hidden until the next animation frame.
    for (auto* part : slot->sprites) part->opacity = 0;
    std::rotate(quads.begin() + position, quads.begin() + previousSize, quads.end());
    return slot->visible;
}

}
