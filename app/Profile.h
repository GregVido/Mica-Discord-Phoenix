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
enum Area { WindowBase, TitleBar, Servers, Channels, Chat, Members, Composer, Account, Controls, ProfileCard, DiscordAccent, AreaCount };

struct FrameStyle {
    BorderMode border{BorderMode::System};
    CornerMode corners{CornerMode::System};
    uint32_t borderRgb{0xFF985A};
    bool operator==(FrameStyle const&) const = default;
};

struct PaletteEntry {
    uint32_t rgb;
    uint32_t opacity;
    bool operator==(PaletteEntry const&) const = default;
};

inline constexpr PaletteEntry DefaultDiscordAccent{0x5865F2, 100};

struct HomeIconStyle {
    HomeIconMode mode{HomeIconMode::Discord};
    uint32_t rgb{0xFF985A};
    std::array<wchar_t, 32> asset{};
    bool operator==(HomeIconStyle const&) const = default;
};

struct Profile {
    Material material{Material::Acrylic};
    HdrPolicy hdr{HdrPolicy::Automatic};
    bool keepBackdropInBackground{};
    bool protectChatText{true};
    std::array<PaletteEntry, AreaCount> palette{{
        {0x17131B, 28}, {0x211923, 48}, {0x1D1620, 46}, {0x211923, 48}, {0x241B26, 52},
        {0x211923, 60}, {0x302435, 80}, {0x2C2231, 76}, {0x382A3B, 88}, {0x302332, 92},
        DefaultDiscordAccent,
    }};
    FrameStyle frame;
    HomeIconStyle homeIcon;
    bool operator==(Profile const&) const = default;
};

std::wstring FormatRgb(uint32_t rgb);
uint32_t ParseRgb(std::wstring_view color);
std::wstring_view MaterialName(Material material);
std::wstring_view HdrName(HdrPolicy policy);
Profile LoadProfile(std::filesystem::path const& path);
void SaveProfile(std::filesystem::path const& path, Profile const& profile);

struct Theme {
    std::wstring name;
    Profile profile;
    bool operator==(Theme const&) const = default;
};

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

}
