#pragma once

#include "../app/Profile.h"

#include <windows.h>
#include <winrt/base.h>
#include <fstream>
#include <type_traits>

namespace {

void Check(bool result, char const* message);

void TestGradientProfiles()
{
    using mica::FillMode;
    static_assert(std::is_trivially_copyable_v<mica::Profile>);
    static_assert(mica::SupportsGradient(mica::WindowBase) && mica::SupportsGradient(mica::ProfileCard));
    static_assert(!mica::SupportsGradient(mica::DiscordAccent) && !mica::SupportsGradient(mica::Shadows));

    struct Scratch {
        std::filesystem::path root = std::filesystem::temp_directory_path() /
            (L"MicaDiscordPhoenix-gradients-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        std::filesystem::path profile = root / L"profile.json";
        std::filesystem::path library = root / L"themes.json";
        std::filesystem::path exported = root / L"export.json";
        ~Scratch() {
            std::error_code ignore;
            for (auto const& path : {profile, library, exported, root}) std::filesystem::remove(path, ignore);
        }
    } scratch;

    auto gradient = mica::Profile{};
    Check(gradient.MatchesPreset(mica::Ember), "Default solid fills must preserve the Ember preset");
    gradient.palette[mica::WindowBase].mode = FillMode::Linear;
    Check(!gradient.MatchesPreset(mica::Ember), "Changing just the fill mode creates a custom palette");
    for (uint32_t i = 0; i <= mica::ProfileCard; ++i) {
        gradient.palette[i] = {0x112200u + i, 35u + i, i % 2 ? FillMode::Radial : FillMode::Linear,
                               0xFFEEDD - i, i * 40};
        gradient.surfaceBlur[i] = i * 2;
    }
    auto solid = gradient;
    for (auto& entry : solid.palette) entry.mode = FillMode::Solid;
    mica::SaveProfile(scratch.profile, solid);
    Check(mica::LoadProfile(scratch.profile) == solid,
          "A saved solid fill must remember the second color and angle for the next edit");

    std::vector<mica::Theme> themes{{L"Gradients", gradient}, {L"Solids", solid}};
    mica::SaveThemes(scratch.library, {}, themes);
    Check(mica::LoadThemes(scratch.library) == themes, "Library must preserve all per-surface fills");
    mica::SaveProfile(scratch.profile, gradient, themes.front().name);
    auto const startup = mica::LoadStartupProfile(scratch.profile);
    Check(startup.profile == gradient && startup.custom == solid && startup.SelectedIndex(themes) == 0,
          "Sign-in must load the selected gradient theme and retain the custom editor");
    mica::ExportTheme(scratch.exported, themes.front());
    Check(mica::ImportTheme(scratch.exported) == themes.front(),
          "Theme export must retain both stops, angles including 0 and 360, opacity and blur");

    std::ofstream(scratch.profile) << R"({"backdrop":"mica","areas":{)"
        R"("Window":{"color":"#012345","opacity":30},)"
        R"("Title":{"fill":"linear","angle":-23,"colorB":"#abcdef"},)"
        R"("Servers":{"fill":"radial","angle":480},)"
        R"("Chat":{"fill":"unknown","angle":42.6},)"
        R"("DiscordAccent":{"fill":"linear","angle":1,"colorB":"#001122"},)"
        R"("Shadows":{"fill":"radial","colorB":"#FFFFFF"}}})";
    auto const palette = mica::ImportTheme(scratch.profile).profile.palette;
    Check(palette[mica::WindowBase] == mica::PaletteEntry{0x012345, 30},
          "Earlier profiles must remain solid with the original first color and opacity");
    Check(palette[mica::TitleBar].mode == FillMode::Linear && !palette[mica::TitleBar].angle &&
          palette[mica::TitleBar].rgbB == 0xABCDEF && palette[mica::Servers].mode == FillMode::Radial &&
          palette[mica::Servers].angle == 360 && palette[mica::Chat].angle == 43 &&
          palette[mica::Chat].mode == FillMode::Solid, "Clamp and round angles and fall back to solid for unknown modes");
    Check(palette[mica::DiscordAccent] == mica::DefaultDiscordAccent && palette[mica::Shadows] == mica::DefaultShadows,
          "Imports must ignore custom fills on the Discord accent and native shadow fades");

    std::ofstream(scratch.profile) << R"({"backdrop":"mica","areas":{"Chat":{"fill":"linear","colorB":"#QQ0000"}}})";
    bool invalid{};
    try { mica::ImportTheme(scratch.profile); }
    catch (winrt::hresult_error const&) { invalid = true; }
    Check(invalid, "Reject a malformed second color just like an invalid first color");
}

}
