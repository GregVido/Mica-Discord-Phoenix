#pragma once

#include "../app/PhoenixScene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace {

void Check(bool result, char const* message);

void TestSettingsShadow()
{
    // The Settings sheet can move independently of the display DPI and Discord zoom.
    for (float zoom : {1.f, 1.25f, 1.5f, 2.f}) {
        float const dpi = zoom == 1.25f ? 1.f : zoom;
        float const dx = zoom == 1.f ? 0.f : 113.f, dy = zoom == 1.f ? 0.f : 67.f;
        auto const rect = [&](float x, float y, float w, float h) -> mica::SceneRect {
            return {dx + x * zoom, dy + y * zoom, w * zoom, h * zoom};
        };
        auto const fill = [](mica::SceneRect bounds, uint32_t order) {
            mica::SceneQuad q{};
            q.order = order;
            q.bounds = q.clip = bounds;
            q.color = {.667f, .07f, .11f, 1};
            return q;
        };
        auto root = fill({0, 0, 1129 * zoom + 2 * dx, 653 * zoom + 2 * dy}, 1);
        auto dimmer = fill(root.bounds, 9);
        dimmer.color = {0, 0, 0, .7f};
        auto sidebar = fill(rect(41, 41, 253, 571), 10);
        sidebar.clip = rect(41, 41, 1047, 571);
        auto search = fill(rect(57, 129, 220, 40), 10);
        search.corners.fill(8 * zoom);
        auto fade = fill(rect(53, 169, 224, 40), 11);
        fade.clip = sidebar.clip;
        fade.tag = mica::SceneQuad::LinearGradient;
        fade.angle = 180;
        fade.stops[0] = {{.667f, .07f, .11f, 1}, 0};
        fade.stops[1] = {{.667f, .07f, .11f, 0}, 1};
        std::array const original{root, dimmer, sidebar, search, fade};
        mica::Profile profile;
        mica::SceneOverlays overlays{};
        std::vector<mica::BlurRegion> regions;
        auto hidden = original;
        Check(mica::TintScene(hidden, profile, dpi, false, &overlays, &regions) &&
              overlays.visible && overlays.settingsShadow && !hidden.back().clip.height && !overlays.BlocksPreview(),
              "Hidden settings shadows must still accept a live opacity preview");

        profile.palette[mica::Shadows] = {0x00FF00, 40};
        auto const expected = rect(65, 169, 204, 10);
        for (bool opaque : {true, false}) {
            for (float alpha : {.07f, .5f, 1.f, .14f}) {
                auto scene = original;
                scene.back().stops[0].color.alpha = alpha;
                Check(mica::TintScene(scene, profile, dpi, opaque, &overlays, &regions) &&
                      overlays.visible && overlays.settingsShadow && !overlays.BlocksPreview(),
                      "Track the Settings shadow throughout scroll-in and scroll-out");
                auto const& q = scene.back();
                auto const& start = q.stops[0].color;
                auto const& end = q.stops[1].color;
                Check(q.bounds == expected && q.clip == sidebar.clip && q.angle == 180 &&
                      q.bounds.y + q.bounds.height < rect(57, 181, 220, 36).y,
                      "Keep the fade under the straight search edge and above the first full row");
                Check(std::abs(start.hue - 1.f / 3) < .00001f && start.saturation == 1 && start.lightness == .5f &&
                      std::abs(start.alpha - .4f * alpha) < .00001f && !end.alpha &&
                      start.hue == end.hue && start.saturation == end.saturation && start.lightness == end.lightness,
                      "Tint both stops while preserving the native animation and fade direction");
                auto const region = std::ranges::find(regions, mica::Shadows, &mica::BlurRegion::area);
                Check(opaque ? region == regions.end() : region != regions.end() && region->bounds == expected,
                      "The shadow blur must follow the corrected bounds only in translucent mode");
            }
        }

        auto top = original;
        Check(mica::TintScene(std::span{top}.first(4), profile, dpi, false, &overlays, &regions) &&
              overlays.visible && !overlays.settingsShadow && overlays.BlocksPreview() &&
              std::ranges::find(regions, mica::Shadows, &mica::BlurRegion::area) == regions.end(),
              "Returning to the top must clear the shadow and blur even while Settings stays open");
        auto const untouched = [&](auto scene) {
            auto const before = scene.back();
            return mica::TintScene(scene, profile, dpi, false, &overlays) && !overlays.settingsShadow &&
                   std::memcmp(&before, &scene.back(), sizeof(before)) == 0;
        };
        Check(untouched(std::array{root, dimmer, sidebar, fade}), "Require a matching search field");
        auto adjacent = original;
        adjacent.back().bounds.y += 48 * zoom;
        Check(untouched(adjacent), "Leave other sidebar gradients alone");
        auto colorful = original;
        colorful.back().stops[0].color.saturation = .85f;
        Check(untouched(colorful), "Preserve colorful gradients even near the search field");

        for (auto dialog : {fill(rect(208, 220, 220, 240), 12), fill(rect(200, 358, 140, 34), 12)}) {
            if (dialog.bounds.height > 100 * zoom) dialog.color.lightness = .17f;
            else {
                dialog.color = {.667f, .065f, .151f, 1};
                dialog.corners.fill(8 * zoom);
            }
            auto layered = std::array{root, dimmer, sidebar, search, fade, dialog};
            Check(mica::TintScene(layered, profile, dpi, false, &overlays) && overlays.settingsShadow &&
                  overlays.BlocksPreview(), "Do not dismiss a menu or tooltip on top of Settings");
        }
        auto resumed = original;
        Check(mica::TintScene(resumed, profile, dpi, false, &overlays) && !overlays.BlocksPreview(),
              "Refresh the preview when a tooltip or menu closes without closing Settings");
    }
}

}
