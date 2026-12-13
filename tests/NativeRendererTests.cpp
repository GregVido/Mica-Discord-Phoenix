#include "../app/PhoenixLayout.h"
#include "../app/PhoenixScene.h"

#include <array>
#include <iostream>
#include <stdexcept>

namespace {

void Check(bool result, char const* message)
{
    if (!result) throw std::runtime_error(message);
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

}

int main()
{
    try { TestRelocatedSignatures(); TestPalette(); }
    catch (std::exception const& error) { std::cerr << error.what() << '\n'; return 1; }
    std::cout << "Native layout and live-palette tests passed.\n";
}
