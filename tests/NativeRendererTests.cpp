#include "../app/PhoenixLayout.h"
#include "../app/PhoenixScene.h"

#include <windows.h>
#include <winrt/base.h>
#include <array>
#include <fstream>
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

void TestThemes()
{
    struct Scratch {
        std::filesystem::path root = std::filesystem::temp_directory_path() /
            (L"MicaDiscordPhoenix-tests-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        std::filesystem::path library = root / L"themes.json";
        std::filesystem::path exported = root / L"export.json";
        std::filesystem::path legacy = root / L"legacy.json";
        ~Scratch() {
            std::error_code ignore;
            for (auto const& file : {library, exported, legacy, root}) std::filesystem::remove(file, ignore);
        }
    } scratch;

    mica::Profile profile;
    profile.material = mica::Material::MicaAlt;
    profile.keepBackdropInBackground = true;
    profile.palette[mica::Chat] = {0xFF985A, 42};
    std::vector<mica::Theme> themes{{L"Amber", profile}};
    Check(mica::LoadThemes(scratch.library).empty(), "A missing library must start empty");
    mica::SaveThemes(scratch.library, {}, themes);
    Check(mica::LoadThemes(scratch.library) == themes, "The library must preserve the full theme");
    auto renamed = themes;
    renamed.front().name = L"Amber Night";
    mica::SaveThemes(scratch.library, themes, renamed);
    bool staleRejected = false;
    try { mica::SaveThemes(scratch.library, themes, {}); }
    catch (winrt::hresult_error const&) { staleRejected = true; }
    Check(staleRejected, "A stale editor must not overwrite the library");
    mica::ExportTheme(scratch.exported, renamed.front());
    Check(mica::ImportTheme(scratch.exported) == renamed.front(), "An exported theme must round-trip");
    std::ofstream(scratch.legacy) << R"({"backdrop":"mica","areas":{"Chat":{"color":"#FF985A","opacity":42}}})";
    auto const imported = mica::ImportTheme(scratch.legacy);
    Check(imported.profile.material == mica::Material::Mica && imported.profile.palette[mica::Chat] == profile.palette[mica::Chat],
          "A saved profile from an earlier version must import");
    mica::SaveThemes(scratch.library, renamed, {});
    Check(mica::LoadThemes(scratch.library).empty(), "Deleting the last theme must leave an empty library");
}

}

int main()
{
    try {
        winrt::init_apartment();
        TestRelocatedSignatures();
        TestPalette();
        TestThemes();
    }
    catch (winrt::hresult_error const& error) { std::cerr << winrt::to_string(error.message()) << '\n'; return 1; }
    catch (std::exception const& error) { std::cerr << error.what() << '\n'; return 1; }
    std::cout << "Native layout, live palette and theme library tests passed.\n";
}
