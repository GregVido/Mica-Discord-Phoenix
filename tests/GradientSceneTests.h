#pragma once

#include "../app/PhoenixScene.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {

void Check(bool, char const*);

// Evaluate the native two-stop interpolation at a point in the full bounds.
float GradientAmount(mica::SceneQuad const& q, float x, float y)
{
    auto const radians = (q.angle - 90.f) * std::numbers::pi_v<float> / 180.f;
    auto const& b = q.bounds;
    auto const dx = std::cos(radians) * b.width, dy = std::sin(radians) * b.height;
    auto const extent = std::abs(dx) > std::abs(dy) ? b.width : b.height;
    auto const projection = (x - b.x - b.width * .5f) * dx + (y - b.y - b.height * .5f) * dy;
    auto const t = .5f + projection / (extent * std::sqrt(dx * dx + dy * dy));
    return std::clamp((t - q.stops[0].position) / (q.stops[1].position - q.stops[0].position), 0.f, 1.f);
}

void TestGradientScene()
{
    using namespace mica;
    auto const quad = [](SceneRect bounds, uint32_t order = 1) {
        SceneQuad fill{};
        fill.bounds = fill.clip = bounds;
        fill.order = order;
        fill.color = {0, .1f, .12f, 1};
        return fill;
    };
    auto const window = quad({0, 0, 1220, 673});
    auto const sidebar = quad({73, 33, 218, 640});
    auto const chat = quad({291, 33, 929, 640});
    Profile profile;
    profile.palette[WindowBase] = {0xff0000, 28, FillMode::Linear, 0x0000ff, 90};
    profile.palette[TitleBar] = {0xff0000, 36, FillMode::Linear, 0x0000ff, 360};
    profile.palette[Chat] = {0xffffff, 20, FillMode::Linear, 0xeeeeee, 135};
    for (bool opaque : {false, true}) {
        std::vector scene{window, window, window, sidebar, chat};
        Check(TintScene(scene, profile, 1, opaque) && scene.size() == 5,
              "Linear fills keep the original scene size");
        auto const& base = scene[0];
        Check(base.tag == SceneQuad::LinearGradient && base.stops[0].color.hue == 0 &&
              std::abs(base.stops[1].color.hue - 2.f / 3.f) < .001f &&
              base.stops[0].color.alpha == (opaque ? 1.f : .28f) &&
              base.stops[0].color.alpha == base.stops[1].color.alpha &&
              GradientAmount(base, 0, 320) < .001f && GradientAmount(base, 1220, 320) > .999f,
              "The window retains both endpoints and HDR protection at 90 degrees");
        Check(scene[1].angle == 0 && GradientAmount(scene[1], 610, 0) > .999f &&
              GradientAmount(scene[1], 610, 33) < .001f, "360 degrees points up");
        Check(GradientAmount(scene[4], 291, 33) < .001f && GradientAmount(scene[4], 1220, 673) > .999f &&
              std::abs(GradientAmount(scene[4], 1220, 33) - 929.f / (929 + 640)) < .001f,
              "The 135-degree diagonal matches the editor on a non-square panel");
        Check(scene[4].stops[0].color.lightness <= .30f &&
              scene[4].stops[1].color.lightness <= .30f &&
              scene[4].stops[0].color.alpha == scene[4].stops[1].color.alpha &&
              (opaque || scene[4].stops[1].color.alpha > .5f),
              "Text protection and the chat scrim apply equally to both endpoints");
    }

    profile.palette[WindowBase].mode = FillMode::Radial;
    profile.palette[ProfileCard] = {0x210000, 73, FillMode::Radial, 0xff8800};
    profile.palette[Controls].mode = FillMode::Radial;
    auto popup = quad({648, 124, 300, 340}, 4);
    popup.corners.fill(4);
    auto label = quad({690, 145, 75, 18}, 5);
    label.tag = 5;
    auto menu = quad({468, 78, 195, 140}, 6);
    menu.color.lightness = .17f;
    menu.color.alpha = .8f;
    auto tip = quad({65, 40, 130, 36}, 7);
    tip.color = {2.f / 3.f, 5.f / 77.f, 77.f / 510.f, .75f};
    tip.corners.fill(6);
    std::vector scene{window, sidebar, popup, popup, popup, popup, popup, label, menu, tip};
    scene[2].clip = {651, 128, 294, 332};
    scene[3].clip = {648, 124, 300, 4};
    scene[4].clip = {648, 460, 300, 4};
    scene[5].clip = {648, 128, 3, 332};
    scene[6].clip = {945, 128, 3, 332};
    std::vector<BlurRegion> regions;
    SceneOverlays overlays{};
    Check(TintScene(scene, profile, 1, false, &overlays, &regions) && scene.size() > 10 &&
          scene.size() <= 10 + MaxGradientQuads, "Radial fills expand within the scene budget");
    auto const card = std::ranges::find(regions, ProfileCard, &BlurRegion::area);
    Check(card != regions.end() && card->source > 2 && card->source < scene.size() &&
          scene[card->source].bounds == popup.bounds && scene[card->source - 1].bounds == sidebar.bounds,
          "Profile glass still precedes the first card clip after the base expands");
    float covered{};
    for (auto const& q : scene) {
        if (q.bounds != window.bounds && q.bounds != popup.bounds) continue;
        auto const& c = q.clip;
        auto const& b = q.bounds;
        Check(q.tag == SceneQuad::LinearGradient && q.stops[0].position < q.stops[1].position &&
              c.x >= b.x && c.y >= b.y && c.x + c.width <= b.x + b.width && c.y + c.height <= b.y + b.height,
              "A clipped radial cell keeps the original bounds");
        if (b == popup.bounds) {
            covered += c.width * c.height;
            Check(q.corners == popup.corners && q.order == popup.order && q.stops[1].color.alpha == .73f,
                  "Rounded clipped profile cells retain their corners, order and opacity");
        }
        float const x = c.x + c.width * .5f, y = c.y + c.height * .5f;
        float const u = 2 * (x - b.x) / b.width - 1, v = 2 * (y - b.y) / b.height - 1;
        float const radius = std::min(1.f, std::sqrt(u * u + v * v));
        Check(std::abs(GradientAmount(q, x, y) - radius) < .012f,
              "Radial interpolation follows elliptical distance, including the split edges");
    }
    Check(covered == popup.bounds.width * popup.bounds.height &&
          scene[scene.size() - 3].tag == label.tag && scene[scene.size() - 2].tag == 0 &&
          scene[scene.size() - 2].color.alpha == .8f && scene.back().tag == 0 &&
          scene.back().color.alpha == .75f && overlays.tooltipBodies.size() == 1,
          "Radial fills preserve labels, menus and fading tooltip bodies");

    std::vector busy(200, quad({350, 235, 60, 30}));
    busy.front() = window;
    Check(TintScene(busy, profile, 1, false) && busy.size() > 200 && busy.size() <= 200 + MaxGradientQuads,
          "Many controls share the radial budget");
}

} // namespace
