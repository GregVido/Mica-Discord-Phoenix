#include "../app/PhoenixLayout.h"
#include "../app/PhoenixScene.h"
#include "../app/Frost.h"
#include "../app/HomeIcon.h"
#include "../app/BackgroundAsset.h"
#include "../app/BackgroundLayer.h"
#include "../app/WindowRepaint.h"

#include <windows.h>
#include <winrt/base.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {

void Check(bool result, char const* message)
{
    if (!result) throw std::runtime_error(message);
}

void TestAnimationRepaint()
{
    WNDCLASSW type{};
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"MicaDiscordPhoenix.RepaintTest";
    type.lpfnWndProc = [](HWND window, UINT message, WPARAM w, LPARAM l) -> LRESULT {
        if (message == WM_SIZE || message == WM_ERASEBKGND) SetWindowLongPtrW(window, GWLP_USERDATA, 1);
        return DefWindowProcW(window, message, w, l);
    };
    Check(RegisterClassW(&type) != 0, "Register the repaint test window");
    auto window = CreateWindowW(type.lpszClassName, L"", WS_POPUP, 0, 0, 640, 480,
                                nullptr, nullptr, type.hInstance, nullptr);
    Check(window != nullptr, "Create a hidden repaint test window");
    SetWindowLongPtrW(window, GWLP_USERDATA, 0); // Ignore initial layout.
    using mica::PaintRequest;
    auto verifyPaint = [&](PaintRequest paint, bool popup) {
        bool const expected = paint == PaintRequest::Frame || !popup;
        bool const complete = mica::RequestRepaint(window, paint, popup);
        Check(complete == expected, "Animation and theme previews must defer while a popup is open");
        MSG msg{};
        auto const requested = PeekMessageW(&msg, window, mica::GpuiForceFrame, mica::GpuiForceFrame, PM_REMOVE);
        Check((requested != FALSE) == expected, "A deferred repaint must leave the popup frame untouched");
        for (UINT message : {WM_SIZE, WM_ERASEBKGND}) {
            while (PeekMessageW(&msg, window, message, message, PM_REMOVE)) DispatchMessageW(&msg);
        }
        GetUpdateRect(window, nullptr, TRUE); // Deliver any pending background erase.
        ValidateRect(window, nullptr);
    };
    for (bool popup : {false, true}) {
        verifyPaint(PaintRequest::Frame, popup);
        verifyPaint(PaintRequest::Animation, popup);
    }
    verifyPaint(PaintRequest::Preview, true);
    bool const disturbed = GetWindowLongPtrW(window, GWLP_USERDATA) != 0;
    DestroyWindow(window);
    UnregisterClassW(type.lpszClassName, type.hInstance);
    Check(!disturbed, "Animation frames and open popups must never resize or erase the client");
}

void TestBackgroundPlacement()
{
    auto wide = mica::CenterBackground(3840, 2160, 1080, 1080);
    Check(wide.scale == .5f && wide.x == -420 && wide.y == 0, "Wide photos must crop evenly on both sides");
    auto tall = mica::CenterBackground(800, 1200, 1600, 800);
    Check(tall.scale == 2 && tall.x == 0 && tall.y == -800, "Portrait photos must crop evenly at top and bottom");
    auto same = mica::CenterBackground(3840, 2160, 1920, 1080);
    Check(same.scale == .5f && same.x == 0 && same.y == 0, "Matching ratios must fill the client without cropping");

    mica::BackgroundStyle style;
    style.zoom = 200;
    style.positionX = 25;
    style.positionY = 75;
    auto const offset = mica::CenterBackground(400, 200, 200, 100, style);
    Check(offset.scale == 1 && offset.x == -50 && offset.y == -75,
          "Zoom must multiply the cover scale and position each axis within its cropped extent");
    style.zoom = 300;
    style.positionX = 100;
    style.positionY = 0;
    auto const corner = mica::CenterBackground(400, 200, 200, 200, style);
    Check(corner.scale == 3 && corner.x == -1000 && corner.y == 0,
          "Top-right positioning must align both edges at maximum zoom");
}

void TestRelocatedSignatures()
{
    auto const pattern = "55 48 E8 ?? ?? 80 7D D8 01";
    constexpr std::array<uint8_t, 9> first{0x55, 0x48, 0xE8, 0x10, 0x20, 0x80, 0x7D, 0xD8, 0x01};
    constexpr std::array<uint8_t, 13> relocated{0, 0, 0, 0x90, 0x55, 0x48, 0xE8, 0x30, 0x70, 0x80, 0x7D, 0xD8, 0x01};
    constexpr std::array<uint8_t, 18> ambiguous{0x55, 0x48, 0xE8, 0, 0, 0x80, 0x7D, 0xD8, 1,
                                               0x55, 0x48, 0xE8, 0, 0, 0x80, 0x7D, 0xD8, 1};
    Check(mica::FindUniquePattern(first, pattern) == 0, "Original function must match");
    Check(mica::FindUniquePattern(relocated, pattern) == 4, "Relocated function must match");
    Check(mica::FindUniquePattern(ambiguous, pattern) == std::string_view::npos, "Ambiguous function must be rejected");
    Check(mica::FindUniquePattern(first, "55 48 11") == std::string_view::npos, "Incompatible function must be rejected");
}

void TestPalette()
{
    std::array<mica::SceneQuad, 2> scene{};
    auto& background = scene[0];
    background.bounds = background.clip = {0, 0, 1000, 620};
    background.color = {0, 0.1f, 0.12f, 1};
    auto& foreground = scene[1];
    foreground.tag = 5;
    foreground.bounds = foreground.clip = {340, 90, 60, 35};
    foreground.color = {0, 0.05f, 0.14f, 1};

    mica::Profile profile;
    profile.palette[mica::WindowBase] = {0xFF0000, 35};
    auto copy = scene;
    Check(mica::TintScene(copy, profile, 1, false), "Dark scene must accept the live palette");
    Check(copy[0].color.saturation == 1 && copy[0].color.alpha == 0.35f, "Window tint and opacity must change");
    Check(copy[1].color.alpha == 1 && copy[1].color.lightness == 0.14f, "Foreground must be untouched");
    Check(mica::TintScene(scene, profile, 1, true) && scene[0].color.alpha == 1, "HDR protection must preserve opaque window base");
}

void TestMenusAndServerHover()
{
    auto const quad = [](mica::SceneRect bounds, uint32_t order, float lightness = .165f) {
        mica::SceneQuad q{};
        q.bounds = q.clip = bounds;
        q.order = order;
        q.color = {.66f, .07f, lightness, 1};
        return q;
    };
    auto const root = quad({0, 0, 1218, 672}, 1);
    auto const sidebar = quad({72, 32, 220, 640}, 1);
    mica::Profile profile;
    profile.palette[mica::Controls] = {0x00FF00, 40};
    bool popup = true;
    std::array normal{root, sidebar};
    Check(mica::TintScene(normal, profile, 1, false, &popup) && !popup,
          "A normal sidebar must not count as a floating menu");
    for (auto panel : {quad({36, 88, 224, 577}, 2), quad({485, 407, 230, 228}, 3),
                       quad({68, 139, 200, 88}, 2)}) {
        for (float alpha : {1.f, .1f, .03f, .01f}) {
            std::array scene{root, sidebar, panel};
            auto& color = scene.back().color;
            color.alpha = alpha;
            popup = false;
            Check(mica::TintScene(scene, profile, 1, false, &popup) && popup &&
                  color.hue == 1.f / 3 && color.saturation == 1 && color.lightness == .5f && color.alpha == alpha,
                  "Context menus, even next to the rail, must keep their native fade with the chosen control color");
        }
    }
    std::array hover{root, sidebar, quad({16, 128, 40, 40}, 2)};
    hover.back().color.alpha = .1f;
    Check(mica::TintScene(hover, profile, 1, false, &popup) && !popup &&
          std::abs(hover.back().color.alpha - .04f) < .00001f,
          "A server hover must scale the control opacity without opening a popup");
    std::array sliding{root, sidebar, quad({79, 139, 106, 36}, 2, .155f)};
    sliding.back().color.alpha = .03f;
    Check(mica::TintScene(sliding, profile, 1, false, &popup) &&
          std::abs(sliding.back().color.alpha - .012f) < .00001f,
          "A floating control crossing the tooltip boundary must never jump to full opacity");
    std::array menu{root, root, root, quad({56, 42, 224, 577}, 2)};
    Check(mica::TintScene(menu, profile, 1, false, &popup) && popup &&
          menu[2].bounds.width == 72 && menu[2].bounds.y == 32,
          "A tall floating menu must not change the size of the rail or title bar");
}

void TestTooltipTransition()
{
    mica::Profile profile;
    profile.palette[mica::Controls] = {0x00FF00, 40};
    profile.surfaceBlur[mica::Controls] = 40;
    // Phoenix composites the fade independently. The first regular scene
    // already has an opaque tooltip, which can then change paint order.
    for (float unit : {1.f, 1.25f, 1.5f, 2.f}) {
        auto const rect = [unit](float x, float y, float w, float h) -> mica::SceneRect {
            return {x * unit, y * unit, w * unit, h * unit};
        };
        mica::SceneQuad root{};
        root.bounds = root.clip = rect(0, 0, 1103, 634);
        root.order = 1;
        root.color = {.667f, .065f, .09f, 1};
        auto sidebar = root;
        sidebar.bounds = sidebar.clip = rect(72, 32, 220, 602);
        for (auto b : {rect(68, 34, 138, 36), rect(68, 353, 200, 88), rect(64, 139, 48, 36),
                       rect(72, 139, 106, 36), rect(175, 546, 159, 34), rect(8, 39, 85, 61),
                       rect(845, 40, 190, 36), rect(682, 280, 132, 34), rect(550, 595, 210, 34)}) {
            for (auto order : {6u, 4u, 3u, 2u}) {
                for (float alpha : {1.f, .1f, .01f}) {
                    std::array scene{root, sidebar, root, root, root, root, root};
                    float const r = 8 * unit;
                    for (size_t i = 2; i < scene.size(); ++i) {
                        scene[i].order = order;
                        scene[i].bounds = b;
                        scene[i].color = {.667f, .065f, .151f, alpha};
                        if (i != 2) scene[i].corners.fill(r);
                    }
                    scene[2].clip = {b.x + r, b.y + r, b.width - 2*r, b.height - 2*r};
                    scene[3].clip = {b.x, b.y, b.width, r};
                    scene[4].clip = {b.x, b.y + b.height - r, b.width, r};
                    scene[5].clip = {b.x, b.y + r, r, b.height - 2*r};
                    scene[6].clip = {b.x + b.width - r, b.y + r, r, b.height - 2*r};
                    auto const native = scene;
                    bool popup{};
                    std::vector<mica::BlurRegion> regions;
                    // Discord zoom may differ from Windows display scaling.
                    float const dpi = unit == 1.25f ? 1.f : unit;
                    Check(mica::TintScene(scene, profile, dpi, false, &popup, &regions) && popup &&
                          std::memcmp(&scene[2], &native[2], 5 * sizeof(mica::SceneQuad)) == 0,
                          "Tooltips anywhere in the window must keep the original paint on all five clips");
                    Check(regions.size() == 2 && regions[0].area == mica::WindowBase && regions[1].area == mica::Channels,
                          "The tooltip must never add blur to the title, composer, sidebar or controls");
                }
            }
        }
    }
}

void TestBackTooltipOverHome()
{
    mica::SceneQuad root{};
    root.bounds = root.clip = {0, 0, 1112, 644};
    root.color = {.667f, .065f, .09f, 1};
    root.order = 1;
    auto divider = root;
    divider.bounds = {20, 80, 32, 1};
    divider.clip = {0, 32, 72, 612};
    auto glyph = root;
    glyph.tag = 5;
    glyph.order = 2;
    glyph.bounds = glyph.clip = {24, 40, 24, 24};
    auto back = root;
    back.bounds = back.clip = {8, 39, 85, 61};
    back.corners.fill(8);
    back.color = {.667f, .065f, .151f, 1};
    auto key = root;
    key.bounds = key.clip = {20, 69, 34, 23};
    auto control = key;
    control.bounds = {160, 40, 112, 40};
    control.clip = root.clip;
    control.color = back.color;
    control.order = 6;

    mica::Profile profile;
    profile.palette[mica::Controls] = {0x00FF00, 50};
    std::array<uint32_t, mica::HomeImageSide * mica::HomeImageSide> image{};
    image.fill(0xff445566);
    for (auto order : {4u, 3u}) {
        back.order = key.order = order;
        std::vector scene{root, divider, glyph, back, key, control};
        bool popup{};
        Check(mica::TintScene(scene, profile, 1, false, &popup) && popup &&
              std::memcmp(&scene[3], &back, sizeof(back)) == 0 &&
              std::memcmp(&scene[4], &key, sizeof(key)) == 0 &&
              scene[5].color.hue == 1.f / 3 && scene[5].color.alpha == .5f,
              "Preserve Back and its shortcut without exempting an unrelated flat control of the same color");
        for (auto mode : {mica::HomeIconMode::Flame, mica::HomeIconMode::Image}) {
            profile.homeIcon.mode = mode;
            auto rendered = scene;
            auto const tile = mode == mica::HomeIconMode::Flame ? mica::AddHomeFlame(rendered, profile, .5f)
                                                               : mica::PaintHomeImage(rendered, profile, image);
            Check(tile && rendered.size() > scene.size() && rendered[3].bounds == *tile &&
                  std::memcmp(&rendered[rendered.size() - 3], &scene[3], 3 * sizeof(back)) == 0,
                  "Home must precede the partially overlapping Back tooltip even in the same layer");
            for (size_t i = 3; i < rendered.size() - 3; ++i)
                Check(rendered[i].order == glyph.order + 1 && rendered[i].order <= back.order,
                      "Home must not move to a higher layer as the tooltip settles");
        }
    }
}

void TestDiscordAccent()
{
    // Sampled from Phoenix's Add Friend button and translucent chat highlight.
    constexpr mica::SceneColor blue{.652597f, .855556f, .647059f, 1};
    std::array<mica::SceneQuad, 11> original{};
    original[0].bounds = original[0].clip = {0, 0, 1218, 672};
    original[0].color = {0, .1f, .12f, 1};
    for (size_t i = 1; i < original.size(); ++i) {
        original[i].bounds = original[i].clip = {679, 41, 76, 32};
        original[i].color = blue;
        original[i].order = 1;
    }
    original[1].clip = {682, 44, 70, 26};
    original[2].clip = {679, 41, 76, 3};
    original[3].clip = {679, 70, 76, 3};
    original[4].clip = {679, 44, 3, 26};
    original[5].clip = {752, 44, 3, 26};
    original[6].bounds = original[6].clip = {363, 83, 68, 21};
    original[6].color.alpha = .239216f;
    original[7].bounds = original[7].clip = {375, 33, 843, 36};
    original[7].order = 8;
    original[8].tag = 1;
    original[9].color = {.563889f, .891f, .531f, 1};
    original[10].color = {.652597f, .855556f, .65098f, 1};

    mica::Profile profile;
    profile.palette[mica::DiscordAccent] = mica::DefaultDiscordAccent;
    auto scene = original;
    Check(mica::TintScene(scene, profile, 1, false), "The original palette should be usable");
    Check(std::memcmp(&scene[1], &original[1], 10 * sizeof(mica::SceneQuad)) == 0,
          "The Discord blue setting must preserve native colors and highlight opacity exactly");
    for (bool opaque : {false, true}) {
        scene = original;
        profile.palette[mica::DiscordAccent] = {0xFF0000, 60};
        profile.palette[mica::WindowBase] = mica::DefaultDiscordAccent;
        Check(mica::TintScene(scene, profile, 1, opaque), "Accent override should work with either backdrop");
        for (size_t i = 1; i <= 7; ++i) {
            auto const& color = scene[i].color;
            Check(color.hue == 0 && color.saturation == 1 && color.lightness == .5f &&
                  std::abs(color.alpha - .6f * original[i].color.alpha) < .00001f,
                  "Tint every button clip, banner and highlight relative to its native opacity");
            auto expected = original[i];
            expected.color = color;
            Check(!std::memcmp(&scene[i], &expected, sizeof(expected)), "Accent changes must preserve geometry");
        }
        Check(scene[0].color.hue > .65f && std::memcmp(&scene[8], &original[8], 3 * sizeof(mica::SceneQuad)) == 0,
              "Preserve themed panels, gradients and unrelated blues");
    }
    constexpr mica::SceneColor hover{.647059f, .466667f, .5f, 1};
    scene = original;
    scene[1].color = hover;
    Check(mica::TintScene(scene, profile, 1, false) && scene[1].color.hue == 0 &&
          scene[1].color.lightness < scene[2].color.lightness && scene[1].color.alpha == .6f,
          "The hovered button should use a darker shade of the selected accent");
    profile.palette[mica::DiscordAccent] = {mica::DefaultDiscordAccent.rgb, 35};
    scene = original;
    scene[1].color = hover;
    Check(mica::TintScene(scene, profile, 1, false) && scene[1].color.hue == hover.hue &&
          scene[1].color.saturation == hover.saturation && scene[1].color.alpha == .35f,
          "Opacity-only edits must preserve Discord's hover color");
    profile.palette[mica::DiscordAccent].opacity = 0;
    scene = original;
    Check(mica::TintScene(scene, profile, 1, false) && !scene[1].color.alpha && !scene[6].color.alpha,
          "Zero accent opacity must hide both the button fill and the highlight");
}

void TestShadows()
{
    for (float scale : {1.f, 1.25f, 2.f}) {
        auto const rect = [scale](float x, float y, float w, float h) {
            return mica::SceneRect{x * scale, y * scale, w * scale, h * scale};
        };
        auto const panel = [](mica::SceneRect b) {
            mica::SceneQuad q{};
            q.bounds = q.clip = b;
            q.color = {.66f, .07f, .11f, 1};
            return q;
        };
        auto const fade = [](mica::SceneRect b, mica::SceneRect clip, float angle) {
            mica::SceneQuad q{};
            q.bounds = b;
            q.clip = clip;
            q.tag = 1;
            q.angle = angle;
            q.stops[0] = {{.66f, .07f, .11f, 0}, 0};
            q.stops[1] = {{.66f, .07f, .11f, 1}, 1};
            return q;
        };

        // The chat fade starts 8 px outside the composer. The rail fade
        // occupies just 72 px of a much wider account panel.
        auto const window = rect(0, 0, 1220, 673);
        auto const chat = rect(291, 33, 929, 640);
        std::array original{
            panel(window), panel(rect(73, 33, 218, 640)),
            fade(rect(0, 607, 72, 16), window, 180),
            fade(rect(291, 607, 648, 16), chat, 180),
            fade(rect(748, 41, 8, 32), rect(307, 41, 449, 32), 90),
            panel(rect(8, 607, 275, 58)), panel(rect(299, 607, 648, 58)),
            fade(rect(8, 607, 275, 58), window, 90),
            fade(rect(291, 400, 648, 16), chat, 180),
            fade(rect(291, 607, 648, 16), chat, 90),
            fade(rect(748, 41, 8, 32), window, 90),
            fade(rect(291, 607, 648, 16), chat, 180),
            panel(rect(300, 608, 646, 56)), // The inner composer fill is drawn last.
        };
        original[11].stops[0].color.saturation = .85f;
        mica::Profile profile;
        auto scene = original;
        Check(mica::TintScene(scene, profile, scale, false), "The bottom panels must be recognized");
        for (size_t i = 2; i <= 4; ++i) {
            Check(!scene[i].clip.height && !scene[i].stops[1].color.alpha, "No dark seams with shadows off");
        }
        profile.palette[mica::Shadows] = {0x00FF00, 37};
        for (bool opaque : {false, true}) {
            scene = original;
            Check(mica::TintScene(scene, profile, scale, opaque), "Shadows should work with or without transparency");
            for (size_t i = 2; i <= 4; ++i) {
                auto const& q = scene[i];
                Check(q.stops[0].color.alpha == 0 && q.stops[1].color.alpha == .37f &&
                      q.stops[0].color.hue == q.stops[1].color.hue && q.stops[1].color.saturation == 1 &&
                      std::abs(q.stops[1].color.hue - 1.f / 3) < .00001f, "Fade into the chosen shadow tint");
                Check(std::memcmp(&q.clip, &original[i].clip, sizeof(q.clip)) == 0, "Keep native clipping");
                if (i == 4) continue;
                auto const& b = q.bounds;
                auto const& surface = original[i + 3].bounds;
                Check(b.x == surface.x + 8 * scale && b.width == surface.width - 16 * scale &&
                      b.y + b.height == surface.y && b.height == 8 * scale,
                      "Even a colored shadow must stay out of the side gap and panel interior");
            }
            Check(!std::memcmp(&scene[7], &original[7], 5 * sizeof(mica::SceneQuad)),
                  "Preserve profile gradients and unrelated toolbar, chat and colorful fills");
        }
        scene = original;
        scene[5].bounds.y -= 50 * scale;
        scene[6].bounds.width -= 42 * scale;
        Check(mica::TintScene(scene, profile, scale, false) &&
              !std::memcmp(&scene[2], &original[2], 2 * sizeof(mica::SceneQuad)),
              "Unmatched fades must keep their original colors and geometry");
    }
}

mica::BlurRegion const& CheckBlurRegion(std::vector<mica::BlurRegion> const& regions, mica::Area area,
                                        mica::SceneRect expected, char const* message)
{
    auto const matches = [area](auto const& region) { return region.area == area; };
    Check(std::ranges::count_if(regions, matches) == 1, message);
    auto const& region = *std::ranges::find_if(regions, matches);
    auto const& bounds = region.bounds;
    Check(bounds.x == expected.x && bounds.y == expected.y && bounds.width == expected.width &&
          bounds.height == expected.height, message);
    return region;
}

void TestChatAndProfile()
{
    auto quad = [](mica::SceneRect bounds, uint32_t order = 1) {
        mica::SceneQuad result{};
        result.order = order;
        result.bounds = result.clip = bounds;
        result.color = {0, 0.1f, 0.12f, 1};
        return result;
    };
    auto const window = quad({0, 0, 1220, 673});
    auto const sidebar = quad({73, 33, 218, 640});
    auto popup = quad({648, 124, 300, 340}, 4);
    popup.corners.fill(4);
    auto const chat = quad({291, 33, 929, 640});
    auto username = quad({365, 186, 60, 16});
    username.tag = 5;
    username.color = {0.64f, 0.8f, 0.48f, 0.92f};
    std::array scene{window, sidebar, chat, username, popup, popup, popup, popup, popup};
    scene[4].clip = {651, 128, 294, 332};
    scene[5].clip = {648, 124, 300, 4};
    scene[6].clip = {648, 460, 300, 4};
    scene[7].clip = {648, 128, 3, 332};
    scene[8].clip = {945, 128, 3, 332};

    mica::Profile profile;
    profile.palette[mica::Chat] = {0xFFFFFF, 20};
    profile.palette[mica::ProfileCard] = {0x390027, 73};
    std::vector<mica::BlurRegion> regions;
    auto styled = scene;
    Check(mica::TintScene(styled, profile, 1, false, nullptr, &regions),
          "The chat and profile scene must accept the live palette");
    auto const& card = CheckBlurRegion(regions, mica::ProfileCard, popup.bounds,
                                       "The five profile clips must produce one region even with blur off");
    Check(card.radius == 4, "A rounded profile blur must follow the corners of the card");
    Check(card.source == 4, "The frosted fill belongs directly under the profile tint, above chat");
    std::vector<uint8_t> pixels(152 * 84 * 4);
    auto grid = mica::FrostColors(pixels, 152, 84, window.bounds, card.bounds, 25, 0x112233, 1100);
    Check(grid.cols && grid.rows && grid.cols * grid.rows <= 1100 && grid.rgb.front() == 0x112233,
          "A transparent window must use the theme color behind it");
    Check(mica::FrostColors(pixels, 152, 84, window.bounds, card.bounds, 0, 0, 1100).rgb.empty() &&
          mica::FrostColors(pixels, 152, 84, window.bounds, card.bounds, 28, 0, 0).rgb.empty() &&
          mica::FrostColors(pixels, 152, 85, window.bounds, card.bounds, 28, 0, 1100).rgb.empty(),
          "Disabled blur, exhausted budget or incomplete frames must not produce a glass fill");
    for (size_t i = 0; i < pixels.size(); i += 4) {
        pixels[i + 2] = (i / 4 % 152) >= 100 ? 255 : 0;
        pixels[i + 3] = 255;
    }
    grid = mica::FrostColors(pixels, 152, 84, window.bounds, card.bounds, 26, 0, 1100);
    Check(grid.rgb.front() == 0 && grid.rgb[grid.cols] == 0xff0000 &&
          std::any_of(grid.rgb.begin(), grid.rgb.end(), [](auto c) { return c > 0 && c < 0xff0000; }),
          "The card must sample its own part of the window and soften a hard red edge");
    auto const glass = mica::ProfileGlass(grid, card, popup.order);
    auto vertical = mica::ProfileGlass({1, 1, {0, 0, 0xeeeeee, 0xeeeeee}}, card, popup.order);
    Check(vertical.size() == 1 && vertical.front().angle == 180 && vertical.front().stops[0].position == 0 &&
          vertical.front().stops[1].position == 1 && vertical.front().stops[1].color.lightness > 0.9f,
          "A vertical gradient must stay smooth instead of forming horizontal bands");
    Check(glass.size() == grid.cols * grid.rows && glass.front().corners[0] == card.radius &&
          glass.front().bounds == card.bounds && glass.back().order == popup.order,
          "The frosted area must preserve the profile's rounded corners and layer");
    for (auto const& cell : glass) {
        Check(cell.clip.x >= card.bounds.x && cell.clip.y >= card.bounds.y && cell.color.alpha == 1 &&
              cell.clip.x + cell.clip.width <= card.bounds.x + card.bounds.width &&
              cell.clip.y + cell.clip.height <= card.bounds.y + card.bounds.height,
              "The profile glass must obscure sharp messages only inside the card");
    }
    Check(styled[2].color.alpha > 0.6f && styled[2].color.lightness < 0.30f,
          "A translucent chat must retain a dark backing for its text");
    Check(styled[3].color.alpha == username.color.alpha && styled[3].color.hue == username.color.hue,
          "Username and message foreground colors must be preserved");
    for (size_t i = 4; i < styled.size(); ++i) {
        Check(styled[i].color.alpha == 0.73f && styled[i].color.saturation > 0.9f,
              "Every clip of the popup background must use the profile style");
    }
    profile.protectChatText = false;
    profile.palette[mica::ProfileCard].opacity = 0;
    Check(mica::TintScene(scene, profile, 1, false) && scene[2].color.alpha == 0.20f &&
          scene[4].color.alpha == 0 && scene[8].color.alpha == 0,
          "The chat and profile opacity controls must work independently");

    auto const dimmed = quad({0, 0, 1220, 673}, 7);
    auto const details = quad({178, 80, 400, 593}, 8);
    std::array modal{quad({0, 0, 1220, 673}), dimmed, quad({129, 0, 962, 673}, 7),
                     details, details, details, details, details};
    modal[1].color = {0, 0, 0, 0.72f};
    modal[3].clip = {182, 88, 392, 584};
    modal[4].clip = {178, 80, 400, 8};
    modal[5].clip = {178, 672, 400, 1};
    modal[6].clip = {178, 88, 4, 584};
    modal[7].clip = {574, 88, 4, 584};
    profile.palette[mica::ProfileCard].opacity = 64;
    profile.surfaceBlur[mica::ProfileCard] = 28;
    Check(mica::TintScene(modal, profile, 1, false, nullptr, &regions) && modal[1].color.alpha == 0.72f &&
          modal[2].color.alpha == 0.64f && modal[3].color.alpha == 0,
          "A full profile must use the chosen opacity once and preserve the native modal scrim");
    CheckBlurRegion(regions, mica::ProfileCard, {129, 0, 962, 673},
                    "Only the outer profile needs blur, excluding its details and the window scrim");

    profile.surfaceBlur[mica::Chat] = 11;
    std::array dismissed{window, window, window, sidebar, quad({291, 33, 960, 700})};
    auto solid = dismissed;
    Check(mica::TintScene(dismissed, profile, 1, false, nullptr, &regions) &&
          std::ranges::none_of(regions, [](auto const& region) { return region.area == mica::ProfileCard; }),
          "Dismissing a profile must clear its blur region on the next frame");
    CheckBlurRegion(regions, mica::TitleBar, {0, 0, 1220, 33}, "Title blur must follow the detected title height");
    CheckBlurRegion(regions, mica::Servers, {0, 33, 73, 640}, "Server blur must follow the detected rail width");
    CheckBlurRegion(regions, mica::Channels, sidebar.bounds, "Channels must retain their own blur surface");
    CheckBlurRegion(regions, mica::Chat, chat.bounds, "Chat blur must stop at the right and bottom window edges");
    Check(mica::TintScene(solid, profile, 1, true, nullptr, &regions) && regions.empty(),
          "An opaque frame must release all previous blur regions");
}

void TestHomeFlame()
{
    mica::Profile profile;
    profile.homeIcon = {mica::HomeIconMode::Flame, 0x00FF00};
    using Scene = std::array<mica::SceneQuad, 18>;
    auto const makeScene = [](float scale, float scroll) {
        Scene scene{};
        scene[0].bounds = scene[0].clip = {0, 0, 1100, 700};
        scene[1].clip = {0, 32 * scale, 72 * scale, 600};
        scene[1].bounds = {20 * scale, (80 - scroll) * scale, 32 * scale, scale};
        for (size_t i = 2; i < 17; i += 5) {
            float const x = 120.f + 10.f * i;
            for (size_t j = 0; j < 5; ++j) {
                scene[i + j].bounds = {x, 100, 40, 30};
                scene[i + j].color = {0, 0, .1f, 1};
                if (j) scene[i + j].corners.fill(3);
            }
            scene[i].clip = {x + 3, 103, 34, 24};
            scene[i + 1].clip = {x, 100, 40, 3};
            scene[i + 2].clip = {x, 127, 40, 3};
            scene[i + 3].clip = {x, 103, 3, 24};
            scene[i + 4].clip = {x + 37, 103, 3, 24};
        }
        scene.back().tag = 5;
        scene.back().order = 6;
        return scene;
    };
    for (float scale : {1.f, 1.25f, 1.5f, 2.f}) {
        auto scene = makeScene(scale, 0);
        auto next = scene;
        auto const tile = mica::PaintHomeFlame(scene, profile, 0);
        Check(tile && tile->x == 16 * scale && tile->y == 32 * scale && tile->width == 40 * scale &&
              tile->height == 40 * scale, "Home must follow the actual rail scale");
        Check(scene[2].clip.width == 40 && scene[2].corners[0] == 3 && scene.back().tag == 5 &&
              scene[5].order == 2 && scene[6].color.hue == 1.f / 3.f, "Retain the panels, foreground and flame hue");
        Check(mica::PaintHomeFlame(next, profile, .25f) && next[7].bounds.x != scene[7].bounds.x &&
              next[5].bounds.x == scene[5].bounds.x, "Animate the tip without moving the button");

        auto scrolled = makeScene(scale, 29);
        auto const visible = mica::PaintHomeFlame(scrolled, profile, .5f);
        Check(visible && visible->y == 32 * scale && visible->height == 11 * scale &&
              scrolled[5].bounds.y == 3 * scale, "Keep the correct fragment when Home scrolls under the title bar");
        for (size_t i = 5; i + 1 < scrolled.size(); ++i)
            Check(scrolled[i].clip.y >= 32 * scale && scrolled[i].clip.height >= 0, "Never paint over the title bar");
    }

    auto const unchanged = [&](Scene scene) {
        auto const original = scene;
        return !mica::PaintHomeFlame(scene, profile, .5f) &&
               std::memcmp(scene.data(), original.data(), sizeof(scene)) == 0;
    };
    auto incomplete = makeScene(1, 0);
    incomplete[2].widths[0] = 1;
    Check(mica::PaintHomeFlame(incomplete, profile, 0) && incomplete[2].widths[0] == 1 &&
          incomplete[9].bounds.width == 40 && incomplete.back().tag == 5,
          "Use a compact flame without taking a bordered panel");
    incomplete = makeScene(1, 0);
    incomplete[5].clip.width = 2;
    incomplete[9].color.alpha = .5f;
    Check(unchanged(incomplete), "Incomplete and mismatched clips cannot supply paint space");
    auto obscured = makeScene(1, 0);
    obscured.back() = obscured.front();
    obscured.back().order = 5;
    obscured.back().color.alpha = 1.f;
    Check(unchanged(obscured) && unchanged(makeScene(1, 40)), "Skip Home under an opaque overlay or outside the scroll area");
    auto modal = obscured;
    modal.back().color.alpha = .6f;
    std::vector<mica::SceneQuad> settings(modal.begin(), modal.end());
    auto sheet = modal.back();
    sheet.bounds = sheet.clip = {41, 40, 1018, 550};
    settings.push_back(sheet);
    auto const underSettings = mica::AddHomeFlame(settings, profile, .5f);
    Check(underSettings && settings.size() == modal.size() + 13 &&
          settings[modal.size() - 1].bounds == *underSettings &&
          settings[modal.size() - 1].order < settings.back().order &&
          settings.back().bounds == sheet.bounds,
          "The flame must stay in the rail behind both the dimmer and the partly covering settings sheet");
    Check(mica::PaintHomeFlame(modal, profile, .5f) && modal.back().order == 5,
          "The compact flame must also stay below the dimmer");
    auto hovered = makeScene(1, 0);
    for (size_t i = 12; i < 17; ++i) hovered[i].order = 3;
    std::vector<mica::SceneQuad> animated(hovered.begin(), hovered.end());
    Check(mica::AddHomeFlame(animated, profile, .5f) && animated.size() == hovered.size() + 12 &&
          std::memcmp(animated.data(), hovered.data(), 12 * sizeof(mica::SceneQuad)) == 0 &&
          std::memcmp(&animated[24], &hovered[12], 6 * sizeof(mica::SceneQuad)) == 0,
          "Animating Home must preserve every original paint on both sides of the insertion");
    Check(mica::PaintHomeFlame(hovered, profile, .5f) &&
          std::memcmp(&hovered[12], &animated[24], 6 * sizeof(mica::SceneQuad)) == 0,
          "The compact fallback must keep all five popup clips above the flame");
    auto hiddenRail = makeScene(1, 0);
    hiddenRail[1].clip.x = 2;
    Check(unchanged(hiddenRail), "An unrelated divider must never replace a server icon");
    for (auto mode : {mica::HomeIconMode::Discord, mica::HomeIconMode::Image}) {
        profile.homeIcon.mode = mode;
        Check(unchanged(makeScene(1, 0)), "Respect Discord and imported icon modes");
    }

    profile.homeIcon.mode = mica::HomeIconMode::Image;
    constexpr auto side = mica::HomeImageSide;
    std::array<uint32_t, side * side> pixels{};
    pixels[0] = pixels[1] = 0xff00ff00;
    pixels.back() = 0x80800000;
    profile.palette[mica::Servers].rgb = 0;
    for (float scale : {1.f, 1.25f, 1.5f, 2.f}) {
        for (float scroll : {0.f, 29.f}) {
            auto const scene = makeScene(scale, scroll);
            std::vector<mica::SceneQuad> copy(scene.begin(), scene.end());
            auto tile = mica::PaintHomeImage(copy, profile, pixels);
            auto const first = scene.size() - 1;
            Check(tile && tile->x == 16 * scale && tile->y == 32 * scale &&
                  tile->height == (40 - scroll) * scale, "Image and flame follow the same divider");
            Check(std::memcmp(copy.data(), scene.data(), first * sizeof(mica::SceneQuad)) == 0 &&
                  std::memcmp(&copy.back(), &scene.back(), sizeof(mica::SceneQuad)) == 0 &&
                  copy[first].bounds.y == (32 - scroll) * scale && copy[first].clip.y == tile->y,
                  "The original scene remains intact and the tile stays inside the rail");
            Check(copy.size() == scene.size() + (scroll ? 2 : 3) && copy[copy.size() - 2].color.alpha == 1 &&
                  std::abs(copy[copy.size() - 2].color.lightness - 64.f / 255) < .001f,
                  "Merge identical runs, skip transparent pixels and composite partially transparent edges");
            if (!scroll) Check(copy[first + 1].color.hue == 1.f / 3 &&
                               copy[first + 1].bounds.width == std::round(20 * scale) - std::round(18 * scale),
                               "Each image pixel belongs to the native button at the current DPI");
            for (size_t j = first; j + 1 < copy.size(); ++j) {
                Check(copy[j].clip.y >= tile->y && copy[j].order == scene.front().order + 2,
                      "Draw above the original logo without crossing the title bar");
            }
        }
    }
    for (auto const& scene : {obscured, hiddenRail, makeScene(1, 40)}) {
        std::vector<mica::SceneQuad> copy(scene.begin(), scene.end());
        Check(!mica::PaintHomeImage(copy, profile, pixels) && copy.size() == scene.size(),
              "Hidden, covered or unrecognized Home should never leave a floating image");
    }
    obscured.back().color.alpha = .6f;
    std::vector<mica::SceneQuad> dimmedImage(obscured.begin(), obscured.end());
    Check(mica::PaintHomeImage(dimmedImage, profile, pixels) &&
          dimmedImage.back().order == 5 && dimmedImage[obscured.size() - 1].order < 5,
          "Custom Home images belong under the settings dimmer too");
    std::vector<mica::SceneQuad> empty;
    Check(!mica::PaintHomeImage(empty, profile, pixels), "No Home when the rail is missing");
    auto const initial = makeScene(1, 0);
    std::vector<mica::SceneQuad> full(initial.begin(), initial.end());
    Check(!mica::PaintHomeImage(full, profile, {}), "Missing image data should keep Discord's own icon");
    for (uint32_t i = 0; i < pixels.size(); ++i) pixels[i] = 0xff000000 | i;
    Check(mica::PaintHomeImage(full, profile, pixels) && full.size() == initial.size() + 1 + pixels.size(),
          "A detailed photo fits one complete native frame");
    // A pending message moves the divider down one row on Stable.
    // Scrolling can then put that message exactly at Home's usual position.
    for (float scroll : {0.f, 17.f, 48.f}) {
        auto inbox = makeScene(1, scroll);
        inbox[1].bounds.y += 48;
        inbox.back().tag = 0;
        inbox.back().bounds = {-12, 96 - scroll, 16, 8};
        auto withFlame = inbox;
        auto flame = profile;
        flame.homeIcon.mode = mica::HomeIconMode::Flame;
        auto const fire = mica::PaintHomeFlame(withFlame, flame, 0);
        // The small notification badge also identifies a hovered row.
        inbox.back().bounds = {40, 104 - scroll, 16, 16};
        std::vector<mica::SceneQuad> withImage(inbox.begin(), inbox.end());
        auto const photo = mica::PaintHomeImage(withImage, profile, pixels);
        Check(scroll < 40 ? fire && photo && fire->height == 40 - scroll && fire->height == photo->height
                          : !fire && !photo, "Unread DM rows must never take Home's image or hide it");
        inbox[1].bounds.y += 48;
        std::vector<mica::SceneQuad> twoRows(inbox.begin(), inbox.end());
        auto second = twoRows.back();
        second.bounds = {-12, 144 - scroll, 16, 8};
        twoRows.push_back(second);
        auto const doubleInbox = mica::PaintHomeImage(twoRows, profile, pixels);
        Check(scroll < 40 ? doubleInbox && doubleInbox->y == 32 && doubleInbox->height == 40 - scroll
                          : !doubleInbox, "Multiple pending conversations share the same Home anchor");
    }
}

void TestBackgroundAnimation(std::filesystem::path const& directory, std::filesystem::path& file)
{
    // Two pixels, red and green palette. Frame two restores its previous contents.
    // The final frame draws through a transparent red pixel on the left.
    constexpr uint8_t gif[]{
        'G', 'I', 'F', '8', '9', 'a', 2, 0, 1, 0, 0x80, 0, 0, 255, 0, 0, 0, 255, 0,
        0x21, 0xF9, 4,  4,  8, 0, 0, 0, 0x2C, 0, 0, 0, 0, 2, 0, 1, 0, 0, 2, 2, 0x04, 0x0A, 0,
        0x21, 0xF9, 4, 12, 14, 0, 0, 0, 0x2C, 1, 0, 0, 0, 1, 0, 1, 0, 0, 2, 2, 0x4C, 0x01, 0,
        0x21, 0xF9, 4,  4, 16, 0, 0, 0, 0x2C, 0, 0, 0, 0, 1, 0, 1, 0, 0, 2, 2, 0x4C, 0x01, 0,
        0x21, 0xF9, 4,  5, 18, 0, 0, 0, 0x2C, 0, 0, 0, 0, 2, 0, 1, 0, 0, 2, 2, 0x44, 0x0A, 0,
        0x3B,
    };
    auto rejected = [&](std::span<uint8_t const> bytes) {
        try { mica::StoreBackground(directory, bytes); }
        catch (winrt::hresult_error const&) { return true; }
        return false;
    };
    Check(rejected(std::span{gif}.first(sizeof(gif) - 1)), "Reject GIFs missing the trailer");
    auto outside = std::to_array(gif);
    outside[6] = 1; // Logical screen narrower than the first frame.
    Check(rejected(outside), "Reject GIF frames extending beyond the logical screen");

    file = mica::BackgroundAssetPath(directory, mica::StoreBackground(directory, gif));
    mica::BackgroundFrames frames(file);
    std::vector<uint8_t> const initial{0, 0, 255, 255, 0, 0, 255, 255};
    Check(frames.Animated() && frames.Pixels().width == 2 && frames.Pixels().height == 1 &&
          frames.DelayMs() == 80 && frames.Pixels().bgra == initial,
          "The first GIF frame must be ready with its own delay");
    frames.Advance();
    Check(frames.DelayMs() == 140 && frames.Pixels().bgra == std::vector<uint8_t>{0, 0, 255, 255, 0, 255, 0, 255},
          "Partial frames must keep the previous pixels outside the updated rectangle");
    frames.Advance();
    Check(frames.DelayMs() == 160 && frames.Pixels().bgra == std::vector<uint8_t>{0, 255, 0, 255, 0, 0, 255, 255},
          "GIF disposal 3 must restore the previous rectangle before drawing the next frame");
    frames.Advance();
    Check(frames.DelayMs() == 180 && frames.Pixels().bgra == std::vector<uint8_t>{0, 255, 0, 255, 0, 255, 0, 255},
          "Transparent pixels must leave the underlying frame visible");
    frames.Advance();
    Check(frames.DelayMs() == 80 && frames.Pixels().bgra == initial, "GIF playback must wrap to the first frame");
    std::filesystem::remove(file);
    auto clear = std::to_array(gif);
    clear[19 + 23 + 3] = 9; // Second frame uses disposal 2 and a transparent background.
    file = mica::BackgroundAssetPath(directory, mica::StoreBackground(directory, clear));
    mica::BackgroundFrames cleared(file);
    cleared.Advance();
    cleared.Advance();
    Check(cleared.Pixels().bgra == std::vector<uint8_t>{0, 255, 0, 255, 0, 0, 0, 0},
          "GIF disposal 2 must clear just the previous rectangle before compositing");
}

void TestThemes()
{
    struct Scratch {
        std::filesystem::path root = std::filesystem::temp_directory_path() /
            (L"MicaDiscordPhoenix-tests-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        std::filesystem::path library = root / L"themes.json";
        std::filesystem::path startup = root / L"profile.json";
        std::filesystem::path exported = root / L"export.json";
        std::filesystem::path legacy = root / L"legacy.json";
        std::filesystem::path assets = root / L"icons";
        std::filesystem::path backgrounds = root / L"backgrounds";
        std::filesystem::path destination = root / L"imported";
        std::filesystem::path importedAssets = destination / L"icons";
        std::filesystem::path importedBackgrounds = destination / L"backgrounds";
        std::filesystem::path originalIcon, importedIcon, originalBackground, importedBackground;
        ~Scratch() {
            std::error_code ignore;
            for (auto const& file : {originalIcon, importedIcon, originalBackground, importedBackground,
                                     assets, backgrounds, importedAssets, importedBackgrounds, destination,
                                     library, startup, exported, legacy, root}) {
                std::filesystem::remove(file, ignore);
            }
        }
    } scratch;

    auto fresh = mica::LoadProfile(scratch.exported);
    Check(fresh.MatchesPreset(mica::Ember) && fresh.MatchesPreset(mica::Presets.front()) &&
          fresh.palette[mica::WindowBase] == mica::PaletteEntry{0x1B1319, 34} &&
          fresh.palette[mica::DiscordAccent] == mica::PaletteEntry{0xBB481C, 100} &&
          fresh.homeIcon == mica::HomeIconStyle{mica::HomeIconMode::Flame, 0xFF985A},
          "A fresh install must start with the entire Ember preset, including the accent and flame");
    Check(!std::filesystem::exists(scratch.exported), "Reading the default must not create a saved profile");
    fresh.material = mica::Material::Mica;
    Check(fresh.MatchesPreset(mica::Ember), "Changing just the backdrop must preserve the palette selection");
    fresh.homeIcon.mode = mica::HomeIconMode::Discord;
    Check(!fresh.MatchesPreset(mica::Ember), "A different Home icon must remain a custom look");
    mica::SaveProfile(scratch.exported, fresh);
    Check(mica::LoadProfile(scratch.exported) == fresh, "Loading a saved profile must preserve the user's Home icon");
    for (auto const& preset : mica::Presets) {
        Check(preset.palette[mica::Shadows] == mica::DefaultShadows, "Preset shadows must start hidden");
        fresh.palette = preset.palette;
        fresh.homeIcon = {mica::HomeIconMode::Flame, preset.flame};
        mica::SaveProfile(scratch.exported, fresh);
        Check(mica::LoadProfile(scratch.exported).MatchesPreset(preset), "Reopening a preset must recover its selection");
        --fresh.palette[mica::DiscordAccent].opacity;
        Check(!fresh.MatchesPreset(preset), "An edited accent must be shown as custom");
    }

    mica::Profile profile;
    profile.material = mica::Material::MicaAlt;
    profile.keepBackdropInBackground = true;
    profile.protectChatText = false;
    profile.palette[mica::Chat] = {0xFF985A, 42};
    profile.palette[mica::ProfileCard] = {0x434C99, 73};
    profile.palette[mica::DiscordAccent] = {0xBB481C, 88};
    profile.palette[mica::Shadows] = {0xA553FF, 43};
    profile.surfaceBlur = {1, 3, 5, 7, 9, 12, 16, 20, 24, 40, 2, 4};
    profile.frame = {mica::BorderMode::Custom, mica::CornerMode::Small, 0xD37936};
    profile.homeIcon = {mica::HomeIconMode::Flame, 0x75C6FF};
    std::vector<mica::Theme> themes{{L"Amber", profile}};
    Check(mica::LoadThemes(scratch.library).empty(), "A missing library must start empty");
    mica::SaveThemes(scratch.library, {}, themes);
    Check(mica::LoadThemes(scratch.library) == themes, "The library must preserve the full theme and its per-area blur");
    auto renamed = themes;
    renamed.front().name = L"Amber Night";
    mica::SaveThemes(scratch.library, themes, renamed);
    bool staleRejected = false;
    try { mica::SaveThemes(scratch.library, themes, {}); }
    catch (winrt::hresult_error const&) { staleRejected = true; }
    Check(staleRejected, "A stale editor must not overwrite the library");
    mica::ExportTheme(scratch.exported, renamed.front());
    Check(mica::ImportTheme(scratch.exported) == renamed.front(),
          "An exported theme must round-trip with independent blur settings for every area");
    auto preview = renamed.front();
    preview.profile.captureForProfileBlur = true;
    mica::ExportTheme(scratch.exported, preview);
    Check(mica::ImportTheme(scratch.exported) == renamed.front(),
          "A theme must never preserve or restore consent to Discord window capture");
    profile.frame = {mica::BorderMode::Hidden, mica::CornerMode::Square, 0xD37936};
    mica::SaveProfile(scratch.exported, profile);
    Check(mica::LoadProfile(scratch.exported) == profile, "A hidden border and square corners must survive a profile save");
    std::ofstream(scratch.legacy) << R"({"backdrop":"mica","areas":{"Chat":{"color":"#FF985A","opacity":42}}})";
    auto const imported = mica::ImportTheme(scratch.legacy);
    Check(imported.profile.material == mica::Material::Mica && imported.profile.palette[mica::Chat] == profile.palette[mica::Chat],
          "A saved profile from an earlier version must import");
    Check(imported.profile.protectChatText && imported.profile.palette[mica::ProfileCard] == mica::PaletteEntry{0x302332, 92} &&
          imported.profile.palette[mica::WindowBase] == mica::PaletteEntry{0x17131B, 28},
          "An earlier theme must keep the original surface defaults for missing fields");
    Check(imported.profile.frame == mica::FrameStyle{}, "An earlier theme must use the default Windows frame");
    Check(imported.profile.palette[mica::DiscordAccent] == mica::DefaultDiscordAccent,
          "An earlier theme must preserve the native Discord accent");
    Check(imported.profile.palette[mica::Shadows] == mica::DefaultShadows,
          "An earlier theme must start without the dark edge artifacts");
    Check(imported.profile.homeIcon == mica::HomeIconStyle{}, "An earlier theme must keep Discord's original icon");
    Check(!mica::HasBackground(imported.profile.background) && !mica::HasBackground(fresh.background),
          "Existing themes and new profiles start without a background image");
    constexpr std::array<uint32_t, mica::AreaCount> noBlur{};
    Check(imported.profile.surfaceBlur == noBlur && fresh.surfaceBlur == noBlur,
          "New profiles and older themes must not enable any surface blur");

    auto const legacy = mica::LoadStartupProfile(scratch.legacy);
    Check(!legacy.activeTheme && legacy.SelectedIndex({imported}) == 0,
          "A unique saved theme must be recognized in an older startup profile without rewriting it");
    Check(legacy.SelectedIndex({imported, {L"Copy", imported.profile}}) == -1,
          "Ambiguous older profiles must not pick an arbitrary name");

    std::ofstream(scratch.legacy) << R"({"background":{"opacity":63,"asset":"0123456789abcdef0123456789abcdef"}})";
    auto const oldImage = mica::LoadProfile(scratch.legacy).background;
    Check(mica::HasBackground(oldImage) && oldImage.opacity == 63 && oldImage.blur == 0 &&
          oldImage.zoom == 100 && oldImage.positionX == 50 && oldImage.positionY == 50,
          "Existing background images must retain their opacity and centered crop without blur");
    std::ofstream(scratch.legacy) << R"({"background":{"blur":52,"zoom":41,"positionX":-2,"positionY":101}})";
    auto const limited = mica::LoadProfile(scratch.legacy).background;
    Check(limited.blur == 40 && limited.zoom == 100 && limited.positionX == 0 && limited.positionY == 100,
          "Invalid crop and blur settings must stay inside the editor's range");
    std::ofstream(scratch.legacy) << R"({"background":{"blur":8},"areas":{"Servers":{"blur":-5},)"
                                   R"("Chat":{"blur":19},"ProfileCard":{"blur":57}}})";
    auto const areas = mica::LoadProfile(scratch.legacy);
    Check(areas.surfaceBlur[mica::Servers] == 0 && areas.surfaceBlur[mica::Chat] == 19 &&
          areas.surfaceBlur[mica::ProfileCard] == 40 && areas.surfaceBlur[mica::Channels] == 0 &&
          areas.background.blur == 8, "Clamp each surface to 0-40 without changing the image blur or missing areas");

    mica::SaveProfile(scratch.startup, imported.profile);
    Check(mica::LoadStartupProfile(scratch.startup).SelectedIndex({imported}) == -1,
          "An explicit custom choice must stay custom even if the library contains a matching theme");
    std::vector<mica::Theme> choices{{L"Same colors", profile}, {L"Test palette", profile}};
    auto select = [&](mica::Theme const& theme) {
        mica::SaveProfile(scratch.startup, theme.profile, theme.name);
        auto const saved = mica::LoadStartupProfile(scratch.startup);
        Check(mica::LoadProfile(scratch.startup) == theme.profile && saved.profile == theme.profile,
              "Windows sign-in and the editor must read the same self-contained profile");
        Check(saved.SelectedIndex(choices) == 1 && saved.custom == imported.profile,
              "Preserve the exact theme identity and last custom settings across activations");
    };
    select(choices.back());
    std::swap(choices.front(), choices.back());
    Check(mica::LoadStartupProfile(scratch.startup).SelectedIndex(choices) == 0,
          "Reordering the theme library must not change the active name");
    std::swap(choices.front(), choices.back());
    choices.back().name = L"Test palette renamed";
    select(choices.back());
    choices.back().profile.palette[mica::Chat].opacity = 3;
    Check(mica::LoadStartupProfile(scratch.startup).SelectedIndex(choices) == -1,
          "A stale name must not override a separately applied profile");
    select(choices.back());
    Check(mica::LoadStartupProfile(scratch.startup).SelectedIndex({choices.front()}) == -1 &&
          mica::LoadProfile(scratch.startup) == choices.back().profile,
          "A missing library entry must leave the startup snapshot intact");
    mica::SaveProfile(scratch.startup, mica::LoadStartupProfile(scratch.startup).custom);
    Check(mica::LoadProfile(scratch.startup) == imported.profile &&
          mica::LoadStartupProfile(scratch.startup).SelectedIndex(choices) == -1,
          "Returning to the editor must recover the previous custom look");

    constexpr uint8_t gif[]{
        'G', 'I', 'F', '8', '9', 'a', 1, 0, 1, 0, 0x80, 0, 0, 0, 0, 0, 255, 255, 255,
        0x21, 0xF9, 4, 1, 0, 0, 0, 0, 0x2C, 0, 0, 0, 0, 1, 0, 1, 0, 0, 2, 1, 0x44, 0, 0x3B,
    };
    constexpr uint8_t animation[]{
        'G', 'I', 'F', '8', '9', 'a', 1, 0, 1, 0, 0x80, 0, 0, 255, 0, 0, 0, 255, 0,
        0x21, 0xF9, 4, 0, 10, 0, 0, 0, 0x2C, 0, 0, 0, 0, 1, 0, 1, 0, 0, 2, 2, 0x44, 1, 0,
        0x21, 0xF9, 4, 0, 10, 0, 0, 0, 0x2C, 0, 0, 0, 0, 1, 0, 1, 0, 0, 2, 2, 0x4C, 1, 0, 0x3B,
    };
    auto const animated = mica::StoreIcon(scratch.assets, animation);
    scratch.originalIcon = mica::IconAssetPath(scratch.assets, animated);
    mica::HomeImageFrames frames(scratch.assets);
    auto const start = std::chrono::steady_clock::now();
    constexpr auto center = (mica::HomeImageSide + 1) * (mica::HomeImageSide / 2);
    Check(frames.Update(animated, start, true) && frames.Animated() &&
          frames.Pixels().size() == mica::HomeImageSide * mica::HomeImageSide &&
          frames.Pixels()[center] == 0xFFFF0000 && frames.Pixels()[0] == 0,
          "Decode and round the first GIF frame");
    Check(!frames.Update(animated, start + std::chrono::milliseconds(25), true) &&
          !frames.Update(animated, start + std::chrono::milliseconds(110), false) &&
          frames.Update(animated, start + std::chrono::milliseconds(120), true) &&
          frames.Pixels()[center] == 0xFF00FF00, "Only visible animated images should advance after the frame delay");
    Check(frames.Update({}, start, false) && frames.Pixels().empty(), "Switching back to Discord releases the image");
    std::filesystem::remove(scratch.originalIcon);
    Check(!frames.Update(animated, start, true) && frames.Pixels().empty(), "A missing asset never reuses a stale frame");

    TestBackgroundAnimation(scratch.backgrounds, scratch.originalBackground);
    std::filesystem::remove(scratch.originalBackground);

    // One 24-bit BMP pixel and its row padding, independent of local photos.
    constexpr uint8_t bmp[]{
        'B', 'M', 58, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0,
        40, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 24, 0,
        0, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0x5A, 0x98, 0xFF, 0,
    };
    bool invalidRejected{};
    try { mica::StoreBackground(scratch.backgrounds, std::span{bmp}.first(14)); }
    catch (winrt::hresult_error const&) { invalidRejected = true; }
    Check(invalidRejected, "A truncated background must be rejected before it reaches the renderer");
    profile.background = mica::StoreBackground(scratch.backgrounds, bmp);
    profile.background.opacity = 37;
    profile.background.blur = 17;
    profile.background.zoom = 175;
    profile.background.positionX = 15;
    profile.background.positionY = 92;
    scratch.originalBackground = mica::BackgroundAssetPath(scratch.backgrounds, profile.background);
    {
        mica::BackgroundFrames still(scratch.originalBackground);
        auto const pixel = std::vector<uint8_t>{0x5A, 0x98, 0xFF, 0xFF};
        Check(!still.Animated() && still.Pixels().width == 1 && still.Pixels().height == 1 &&
              still.Pixels().bgra == pixel, "A still background must be ready without an animation timer");
        still.Advance();
        Check(still.Pixels().bgra == pixel, "Advancing a still background must preserve its pixels");
    }
    mica::SaveProfile(scratch.startup, profile, L"Wallpaper");
    Check(mica::LoadStartupProfile(scratch.startup).profile == profile &&
          mica::LoadProfile(scratch.startup) == profile, "Startup must preserve the background, opacity, blur and crop");
    Check(!mica::HasBackground(mica::ImportTheme(scratch.startup, scratch.importedAssets).profile.background),
          "Importing a raw profile must not resolve another user's local image ID");

    profile.homeIcon = mica::StoreIcon(scratch.assets, gif);
    scratch.originalIcon = mica::IconAssetPath(scratch.assets, profile.homeIcon);
    mica::ExportTheme(scratch.exported, {L"Custom icon and background", profile}, scratch.assets);
    std::filesystem::remove(scratch.originalIcon);
    std::filesystem::remove(scratch.originalBackground);
    bool missingRejected{};
    try { mica::ReadBackgroundBytes(scratch.originalBackground); }
    catch (winrt::hresult_error const&) { missingRejected = true; }
    Check(missingRejected, "A missing background must not be read as an empty image");
    auto shared = mica::ImportTheme(scratch.exported, scratch.importedAssets);
    scratch.importedIcon = mica::IconAssetPath(scratch.importedAssets, shared.profile.homeIcon);
    scratch.importedBackground = mica::BackgroundAssetPath(scratch.importedBackgrounds, shared.profile.background);
    Check(mica::ReadBackgroundBytes(scratch.importedBackground) == std::vector<uint8_t>(std::begin(bmp), std::end(bmp)),
          "An exported background must be portable even when the original file has been deleted");
    Check(mica::ReadIconBytes(scratch.importedIcon) == std::vector<uint8_t>(std::begin(gif), std::end(gif)),
          "A custom theme must carry its image independently of the original file");
    profile.homeIcon.asset = shared.profile.homeIcon.asset;
    profile.background.asset = shared.profile.background.asset;
    Check(shared.profile == profile, "Exporting both images must preserve the background adjustments and the theme");
    choices.back() = shared;
    select(choices.back());
    mica::SaveThemes(scratch.library, renamed, choices);
    Check(mica::LoadThemes(scratch.library) == choices, "Library themes must retain the background reference");
    auto const savedLibrary = choices;
    choices.back().profile.background = {};
    select(choices.back());
    Check(!mica::HasBackground(mica::LoadProfile(scratch.startup).background) &&
          std::filesystem::exists(scratch.importedBackground), "Clearing a background must leave shared assets intact");
    mica::SaveThemes(scratch.library, savedLibrary, {});
    Check(mica::LoadThemes(scratch.library).empty(), "Deleting the last theme must leave an empty library");
}

}

int main()
{
    try {
        winrt::init_apartment();
        TestAnimationRepaint();
        TestBackgroundPlacement();
        TestRelocatedSignatures();
        TestPalette();
        TestMenusAndServerHover();
        TestTooltipTransition();
        TestBackTooltipOverHome();
        TestDiscordAccent();
        TestShadows();
        TestChatAndProfile();
        TestHomeFlame();
        TestThemes();
    }
    catch (winrt::hresult_error const& error) { std::cerr << winrt::to_string(error.message()) << '\n'; return 1; }
    catch (std::exception const& error) { std::cerr << error.what() << '\n'; return 1; }
        std::cout << "Native rendering, surface blur, profile glass, menus, server hover, Home images, animation, theme library and startup profile tests passed.\n";
}
