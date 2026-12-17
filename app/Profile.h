#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <optional>
#include <string_view>
#include <vector>

namespace mica {

enum class Material : uint32_t { Acrylic = 3, Mica = 2, MicaAlt = 4, Solid = 1 };
enum class HdrPolicy : uint32_t { Automatic, Solid, Experimental };
enum class BorderMode : uint32_t { System, Custom, Hidden };
enum class CornerMode : uint32_t { System, Square, Small, Rounded };
enum class HomeIconMode : uint32_t { Discord, Flame, Image };
enum class FillMode : uint32_t { Solid, Linear, Radial };
enum Area { WindowBase, TitleBar, Servers, Channels, Chat, Members, Composer, Account, Controls, ProfileCard, DiscordAccent, Shadows, AreaCount };

constexpr bool SupportsGradient(Area area)
{
    // The accent and shadow settings already tint native effects.
    return area >= WindowBase && area <= ProfileCard;
}

struct FrameStyle {
    BorderMode border{BorderMode::System};
    CornerMode corners{CornerMode::System};
    uint32_t borderRgb{0xFF985A};
    bool operator==(FrameStyle const&) const = default;
};

struct PaletteEntry {
    uint32_t rgb;
    uint32_t opacity;
    FillMode mode{FillMode::Solid};
    uint32_t rgbB{0xFF985A};
    uint32_t angle{135};
    bool operator==(PaletteEntry const&) const = default;
};

inline constexpr PaletteEntry DefaultDiscordAccent{0x5865F2, 100};
inline constexpr PaletteEntry DefaultShadows{0x000000, 0};

struct PalettePreset {
    wchar_t const* name;
    uint32_t flame;
    std::array<PaletteEntry, AreaCount> palette;
};

inline constexpr PalettePreset Ember{
    L"Ember", 0xFF985A, {{
        {0x1B1319, 34}, {0x3B2326, 61}, {0x352026, 57}, {0x302024, 59}, {0x321D24, 58},
        {0x35232A, 64}, {0x4A2B31, 85}, {0x43262D, 79}, {0x513338, 88}, {0x3B252C, 92}, {0xBB481C, 100},
        DefaultShadows,
    }},
};

inline constexpr std::array Presets{
    Ember,
    PalettePreset{L"Graphite", 0xA6B2C7, {{
        {0x14171D, 32}, {0x1C2028, 55}, {0x171B22, 52}, {0x20242B, 56}, {0x22262F, 58},
        {0x20252F, 64}, {0x2B313D, 82}, {0x29313A, 76}, {0x343B48, 88}, {0x242A35, 92}, {0x526584, 100},
        DefaultShadows,
    }}},
    PalettePreset{L"Glacier", 0x75C6FF, {{
        {0x111C2A, 28}, {0x20364C, 55}, {0x162B40, 50}, {0x1B3046, 54}, {0x162941, 50},
        {0x223A52, 61}, {0x233B56, 80}, {0x22354D, 75}, {0x2C4664, 85}, {0x22354D, 92}, {0x126EA5, 100},
        DefaultShadows,
    }}},
    PalettePreset{L"High contrast", 0xFFF19A, {{
        {0x101117, 60}, {0x161921, 79}, {0x13161E, 79}, {0x171922, 83}, {0x181A22, 86},
        {0x181B25, 88}, {0x222631, 94}, {0x212530, 93}, {0x272D3A, 96}, {0x181B25, 100}, {0x745611, 100},
        DefaultShadows,
    }}},
};

inline constexpr size_t HomeImageSide = 36;

struct HomeIconStyle {
    HomeIconMode mode{HomeIconMode::Discord};
    uint32_t rgb{0xFF985A};
    std::array<wchar_t, 32> asset{};
    bool operator==(HomeIconStyle const&) const = default;
};

struct BackgroundStyle {
    std::array<wchar_t, 32> asset{};
    uint32_t opacity{85};
    uint32_t blur{};
    uint32_t zoom{100};
    uint32_t positionX{50}, positionY{50};
    bool operator==(BackgroundStyle const&) const = default;
};

struct Profile {
    Material material{Material::Acrylic};
    HdrPolicy hdr{HdrPolicy::Automatic};
    bool keepBackdropInBackground{};
    bool protectChatText{true};
    std::array<PaletteEntry, AreaCount> palette = Ember.palette;
    FrameStyle frame;
    HomeIconStyle homeIcon{HomeIconMode::Flame, Ember.flame};
    BackgroundStyle background;
    std::array<uint32_t, AreaCount> surfaceBlur{};
    // Explicit, local editor permission. Never serialized or imported.
    bool captureForProfileBlur{};
    constexpr bool MatchesPreset(PalettePreset const& preset) const
    {
        return palette == preset.palette && homeIcon.mode == HomeIconMode::Flame && homeIcon.rgb == preset.flame;
    }
    bool operator==(Profile const&) const = default;
};

std::wstring FormatRgb(uint32_t rgb);
uint32_t ParseRgb(std::wstring_view color);
std::wstring_view MaterialName(Material material);
std::wstring_view HdrName(HdrPolicy policy);
Profile LoadProfile(std::filesystem::path const& path);
void SaveProfile(std::filesystem::path const& path, Profile const& profile, std::wstring_view activeTheme = {});

struct Theme {
    std::wstring name;
    Profile profile;
    bool operator==(Theme const&) const = default;
};

struct StartupProfile {
    Profile profile;
    Profile custom;
    // Missing in older files. An empty name explicitly selects the custom editor.
    std::optional<std::wstring> activeTheme{std::wstring{}};
    int SelectedIndex(std::vector<Theme> const& themes) const;
};

StartupProfile LoadStartupProfile(std::filesystem::path const& path);

std::wstring ThemeName(std::wstring_view input);
bool SameThemeName(std::wstring_view first, std::wstring_view second);
std::vector<Theme> LoadThemes(std::filesystem::path const& path);
void SaveThemes(std::filesystem::path const& path, std::vector<Theme> const& previous, std::vector<Theme> const& themes);
Theme ImportTheme(std::filesystem::path const& path, std::filesystem::path const& iconDirectory = {});
void ExportTheme(std::filesystem::path const& path, Theme const& theme,
                 std::filesystem::path const& iconDirectory = {});

class LiveProfile {
public:
    explicit LiveProfile(Profile const& initial);
    ~LiveProfile();
    LiveProfile(LiveProfile const&) = delete;
    LiveProfile& operator=(LiveProfile const&) = delete;
    std::optional<Profile> Read();

private:
    struct State;
    std::unique_ptr<State> state;
};

bool SendLiveProfile(Profile const& profile);
void StopProfileCapture() noexcept;

}
