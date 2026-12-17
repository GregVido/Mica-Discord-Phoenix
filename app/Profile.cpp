#include "Profile.h"
#include "BackgroundAsset.h"
#include "HomeIcon.h"

#include <windows.h>
#include <wincrypt.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

#include <algorithm>
#include <cmath>
#include <fstream>

namespace mica {

struct LiveProfilePacket {
    uint64_t revision;
    Profile profile;
    DWORD captureEditor{};
};

struct LiveProfile::State {
    winrt::handle mapping, mutex;
    LiveProfilePacket* packet{};
    uint64_t revision{};
    winrt::handle editor;
    DWORD editorPid{};
    ~State() { if (packet) UnmapViewOfFile(packet); }
};

namespace {

using namespace winrt;
using namespace Windows::Data::Json;
// The shared packet embeds Profile, so layout changes require a new mapping and lock.
constexpr auto MapName = L"Local\\MicaDiscordPhoenix.LiveProfile.12";
constexpr auto LockName = L"Local\\MicaDiscordPhoenix.LiveProfileLock.12";
constexpr auto ThemeFormat = L"mica-discord-phoenix-theme";
constexpr size_t MaxThemes = 128;
constexpr uint32_t MaxSurfaceBlur = 40;
constexpr std::array Keys{L"Window", L"Title", L"Servers", L"Channels", L"Chat", L"Members", L"Composer", L"Account", L"Controls", L"ProfileCard", L"DiscordAccent", L"Shadows"};
static_assert(Keys.size() == AreaCount);
constexpr std::array Materials{Material::Acrylic, Material::Mica, Material::MicaAlt, Material::Solid};
constexpr std::array Policies{HdrPolicy::Automatic, HdrPolicy::Solid, HdrPolicy::Experimental};
constexpr std::array BorderNames{L"system", L"custom", L"hidden"};
constexpr std::array CornerNames{L"system", L"square", L"small", L"rounded"};
constexpr std::array IconNames{L"discord", L"flame", L"image"};
constexpr std::array FillNames{L"solid", L"linear", L"radial"};
constexpr uint32_t MaxFillAngle = 360;

template <typename Mode, size_t Count>
Mode DecodeMode(std::array<wchar_t const*, Count> const& names, std::wstring_view value)
{
    auto const match = std::ranges::find(names, value);
    return match == names.end() ? Mode{} : static_cast<Mode>(match - names.begin());
}

class Lock {
public:
    explicit Lock(HANDLE mutex, DWORD timeout) : mutex(mutex)
    {
        auto result = WaitForSingleObject(mutex, timeout);
        held = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    ~Lock() { if (held) ReleaseMutex(mutex); }
    explicit operator bool() const { return held; }
    Lock(Lock const&) = delete;
    Lock& operator=(Lock const&) = delete;

private:
    HANDLE mutex;
    bool held;
};

}

std::wstring FormatRgb(uint32_t rgb)
{
    wchar_t result[8]{};
    swprintf_s(result, L"#%06X", rgb & 0xFFFFFFu);
    return result;
}

uint32_t ParseRgb(std::wstring_view color)
{
    if (color.size() != 7 || color.front() != L'#' ||
        color.find_first_not_of(L"0123456789ABCDEFabcdef", 1) != std::wstring_view::npos) {
        throw hresult_error(E_INVALIDARG, L"Invalid RGB color.");
    }
    return std::stoul(std::wstring(color.substr(1)), nullptr, 16);
}

std::wstring_view MaterialName(Material material)
{
    switch (material) {
    case Material::Mica: return L"mica";
    case Material::MicaAlt: return L"mica-alt";
    case Material::Solid: return L"solid";
    default: return L"acrylic";
    }
}

std::wstring_view HdrName(HdrPolicy policy)
{
    switch (policy) {
    case HdrPolicy::Solid: return L"solid";
    case HdrPolicy::Experimental: return L"experimental";
    default: return L"auto";
    }
}

namespace {

JsonObject ReadDocument(std::filesystem::path const& path, size_t maxBytes = 1024 * 1024)
{
    auto const size = std::filesystem::file_size(path);
    if (size > maxBytes) throw hresult_error(E_INVALIDARG, L"This theme or profile file is too large.");
    std::ifstream input(path, std::ios::binary);
    if (!input) throw hresult_error(E_FAIL, L"The profile file could not be opened.");
    std::string bytes(static_cast<size_t>(size), '\0');
    if (!input.read(bytes.data(), static_cast<std::streamsize>(size))) {
        throw hresult_error(E_FAIL, L"The profile file could not be read.");
    }
    if (bytes.starts_with("\xef\xbb\xbf")) bytes.erase(0, 3);
    JsonObject result{nullptr};
    if (!JsonObject::TryParse(to_hstring(bytes), result)) throw hresult_error(E_INVALIDARG, L"This file does not contain a valid JSON profile.");
    return result;
}

Profile DecodeProfile(JsonObject const& document)
{
    Profile profile;
    // Missing fields in older saved looks must keep the original palette.
    // Only a new profile starts with Ember.
    profile.palette = {{
        {0x17131B, 28}, {0x211923, 48}, {0x1D1620, 46}, {0x211923, 48}, {0x241B26, 52},
        {0x211923, 60}, {0x302435, 80}, {0x2C2231, 76}, {0x382A3B, 88}, {0x302332, 92},
        DefaultDiscordAccent, DefaultShadows,
    }};
    auto const material = document.GetNamedString(L"backdrop", L"acrylic");
    auto const hdr = document.GetNamedString(L"hdr", L"auto");
    profile.keepBackdropInBackground = document.GetNamedBoolean(L"keepBackdropInBackground", false);
    profile.protectChatText = document.GetNamedBoolean(L"protectChatText", profile.protectChatText);
    for (auto value : Materials) if (material == MaterialName(value)) profile.material = value;
    for (auto value : Policies) if (hdr == HdrName(value)) profile.hdr = value;

    auto const frame = document.GetNamedObject(L"frame", JsonObject());
    profile.frame.border = DecodeMode<BorderMode>(BorderNames, frame.GetNamedString(L"border", L"system"));
    profile.frame.corners = DecodeMode<CornerMode>(CornerNames, frame.GetNamedString(L"corners", L"system"));
    profile.frame.borderRgb = ParseRgb(frame.GetNamedString(L"borderColor", FormatRgb(profile.frame.borderRgb)));
    auto const icon = document.GetNamedObject(L"homeIcon", JsonObject());
    profile.homeIcon.mode = DecodeMode<HomeIconMode>(IconNames, icon.GetNamedString(L"mode", L"discord"));
    profile.homeIcon.rgb = ParseRgb(icon.GetNamedString(L"flameColor", FormatRgb(profile.homeIcon.rgb)));
    auto const asset = icon.GetNamedString(L"asset", L"");
    if (ValidIconAsset(asset)) std::ranges::copy(asset, profile.homeIcon.asset.begin());

    auto const background = document.GetNamedObject(L"background", JsonObject());
    auto const picture = background.GetNamedString(L"asset", L"");
    if (ValidIconAsset(picture)) std::ranges::copy(picture, profile.background.asset.begin());
    auto const setting = [](JsonObject const& object, wchar_t const* name, uint32_t& value, double minimum, double maximum) {
        auto const number = object.GetNamedNumber(name, value);
        if (std::isfinite(number)) value = static_cast<uint32_t>(std::lround(std::clamp(number, minimum, maximum)));
    };
    setting(background, L"opacity", profile.background.opacity, 0, 100);
    setting(background, L"blur", profile.background.blur, 0, 40);
    setting(background, L"zoom", profile.background.zoom, 100, 300);
    setting(background, L"positionX", profile.background.positionX, 0, 100);
    setting(background, L"positionY", profile.background.positionY, 0, 100);

    auto const areas = document.GetNamedObject(L"areas", JsonObject());
    for (size_t i = 0; i < Keys.size(); ++i) {
        auto& defaults = profile.palette[i];
        auto const area = areas.GetNamedObject(Keys[i], JsonObject());
        auto const color = area.GetNamedString(L"color", FormatRgb(defaults.rgb));
        defaults.rgb = ParseRgb(color);
        setting(area, L"opacity", defaults.opacity, 0, 100);
        setting(area, L"blur", profile.surfaceBlur[i], 0, MaxSurfaceBlur);
        if (SupportsGradient(static_cast<Area>(i))) {
            defaults.mode = DecodeMode<FillMode>(FillNames, area.GetNamedString(L"fill", L"solid"));
            if (area.HasKey(L"colorB")) defaults.rgbB = ParseRgb(area.GetNamedString(L"colorB"));
            setting(area, L"angle", defaults.angle, 0, MaxFillAngle);
        }
    }
    return profile;
}

JsonObject EncodeProfile(Profile const& profile)
{
    JsonObject document;
    document.SetNamedValue(L"backdrop", JsonValue::CreateStringValue(MaterialName(profile.material)));
    document.SetNamedValue(L"hdr", JsonValue::CreateStringValue(HdrName(profile.hdr)));
    document.SetNamedValue(L"keepBackdropInBackground", JsonValue::CreateBooleanValue(profile.keepBackdropInBackground));
    document.SetNamedValue(L"protectChatText", JsonValue::CreateBooleanValue(profile.protectChatText));
    JsonObject frame;
    frame.SetNamedValue(L"border", JsonValue::CreateStringValue(BorderNames.at(static_cast<size_t>(profile.frame.border))));
    frame.SetNamedValue(L"corners", JsonValue::CreateStringValue(CornerNames.at(static_cast<size_t>(profile.frame.corners))));
    frame.SetNamedValue(L"borderColor", JsonValue::CreateStringValue(FormatRgb(profile.frame.borderRgb)));
    document.SetNamedValue(L"frame", frame);
    JsonObject icon;
    icon.SetNamedValue(L"mode", JsonValue::CreateStringValue(IconNames.at(static_cast<size_t>(profile.homeIcon.mode))));
    icon.SetNamedValue(L"flameColor", JsonValue::CreateStringValue(FormatRgb(profile.homeIcon.rgb)));
    std::wstring_view const asset(profile.homeIcon.asset.data(), profile.homeIcon.asset.size());
    // The full 32-character ID has no trailing null for a borrowed HSTRING.
    if (ValidIconAsset(asset)) icon.SetNamedValue(L"asset", JsonValue::CreateStringValue(hstring(asset)));
    document.SetNamedValue(L"homeIcon", icon);
    JsonObject background;
    background.SetNamedValue(L"opacity", JsonValue::CreateNumberValue(std::min(profile.background.opacity, 100u)));
    background.SetNamedValue(L"blur", JsonValue::CreateNumberValue(std::min(profile.background.blur, 40u)));
    background.SetNamedValue(L"zoom", JsonValue::CreateNumberValue(std::clamp(profile.background.zoom, 100u, 300u)));
    background.SetNamedValue(L"positionX", JsonValue::CreateNumberValue(std::min(profile.background.positionX, 100u)));
    background.SetNamedValue(L"positionY", JsonValue::CreateNumberValue(std::min(profile.background.positionY, 100u)));
    if (HasBackground(profile.background)) {
        auto const& picture = profile.background.asset;
        background.SetNamedValue(L"asset", JsonValue::CreateStringValue(hstring(picture.data(), static_cast<uint32_t>(picture.size()))));
    }
    document.SetNamedValue(L"background", background);
    JsonObject areas;
    for (size_t i = 0; i < Keys.size(); ++i) {
        JsonObject area;
        auto const& entry = profile.palette[i];
        area.SetNamedValue(L"color", JsonValue::CreateStringValue(FormatRgb(entry.rgb)));
        area.SetNamedValue(L"opacity", JsonValue::CreateNumberValue(entry.opacity));
        area.SetNamedValue(L"blur", JsonValue::CreateNumberValue(std::min(profile.surfaceBlur[i], MaxSurfaceBlur)));
        // Keep color as the first stop for earlier readers. Preserve edits to
        // the second stop and angle even while a solid fill is selected.
        if (SupportsGradient(static_cast<Area>(i)) &&
            (entry.mode != FillMode::Solid || entry.rgbB != PaletteEntry{}.rgbB || entry.angle != PaletteEntry{}.angle)) {
            area.SetNamedValue(L"fill", JsonValue::CreateStringValue(FillNames.at(static_cast<size_t>(entry.mode))));
            area.SetNamedValue(L"colorB", JsonValue::CreateStringValue(FormatRgb(entry.rgbB)));
            area.SetNamedValue(L"angle", JsonValue::CreateNumberValue(std::min(entry.angle, MaxFillAngle)));
        }
        areas.SetNamedValue(Keys[i], area);
    }
    document.SetNamedValue(L"areas", areas);
    return document;
}

void WriteDocument(std::filesystem::path const& path, JsonObject const& document)
{
    std::filesystem::create_directories(path.parent_path());
    auto pending = path;
    pending += L"." + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetCurrentThreadId()) + L".tmp";
    std::ofstream output(pending, std::ios::binary | std::ios::trunc);
    output << to_string(document.Stringify()) << '\n';
    output.close();
    if (!output || !MoveFileExW(pending.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ignored;
        std::filesystem::remove(pending, ignored);
        throw hresult_error(E_FAIL, L"The profile could not be saved.");
    }
}

Theme DecodeTheme(JsonObject const& document)
{
    auto const profile = document.GetNamedObject(L"profile");
    if (!profile.HasKey(L"areas") || !profile.HasKey(L"backdrop")) {
        throw hresult_error(E_INVALIDARG, L"This theme is missing its palette or backdrop.");
    }
    return {ThemeName(document.GetNamedString(L"name")), DecodeProfile(profile)};
}

JsonObject EncodeTheme(Theme const& theme)
{
    JsonObject document;
    document.SetNamedValue(L"name", JsonValue::CreateStringValue(ThemeName(theme.name)));
    document.SetNamedValue(L"profile", EncodeProfile(theme.profile));
    return document;
}

}

Profile LoadProfile(std::filesystem::path const& path)
{
    return std::filesystem::exists(path) ? DecodeProfile(ReadDocument(path)) : Profile{};
}

int StartupProfile::SelectedIndex(std::vector<Theme> const& themes) const
{
    if (activeTheme && activeTheme->empty()) return -1;
    int match = -1;
    for (size_t i = 0; i < themes.size(); ++i) {
        if (themes[i].profile != profile) continue;
        if (activeTheme) {
            if (SameThemeName(themes[i].name, *activeTheme)) return static_cast<int>(i);
        } else {
            // Legacy profiles have no name. Only infer an unambiguous match.
            if (match >= 0) return -1;
            match = static_cast<int>(i);
        }
    }
    return match;
}

StartupProfile LoadStartupProfile(std::filesystem::path const& path)
{
    StartupProfile saved;
    if (!std::filesystem::exists(path)) return saved;
    auto const document = ReadDocument(path);
    saved.profile = DecodeProfile(document);
    if (document.HasKey(L"activeTheme")) saved.activeTheme = document.GetNamedString(L"activeTheme").c_str();
    else saved.activeTheme.reset();
    saved.custom = document.HasKey(L"customProfile") ? DecodeProfile(document.GetNamedObject(L"customProfile")) : saved.profile;
    return saved;
}

void SaveProfile(std::filesystem::path const& path, Profile const& profile, std::wstring_view activeTheme)
{
    // Keep the entire active look at the root so the Windows sign-in monitor
    // and older launchers can load it without opening the theme library.
    auto document = EncodeProfile(profile);
    if (!activeTheme.empty()) {
        auto const saved = LoadStartupProfile(path);
        document.SetNamedValue(L"customProfile", EncodeProfile(saved.custom));
    }
    document.SetNamedValue(L"activeTheme", JsonValue::CreateStringValue(activeTheme.empty() ? std::wstring{} : ThemeName(activeTheme)));
    WriteDocument(path, document);
}

std::wstring ThemeName(std::wstring_view input)
{
    auto const first = input.find_first_not_of(L" \t\r\n");
    if (first != std::wstring_view::npos) {
        auto const name = input.substr(first, input.find_last_not_of(L" \t\r\n") - first + 1);
        if (name.size() <= 64 && std::ranges::none_of(name, [](wchar_t c) { return c < L' ' || c == 127; })) return std::wstring(name);
    }
    throw hresult_error(E_INVALIDARG, L"Enter a theme name with 1 to 64 characters.");
}

bool SameThemeName(std::wstring_view first, std::wstring_view second)
{
    return CompareStringOrdinal(first.data(), static_cast<int>(first.size()), second.data(), static_cast<int>(second.size()), TRUE) == CSTR_EQUAL;
}

std::vector<Theme> LoadThemes(std::filesystem::path const& path)
{
    if (!std::filesystem::exists(path)) return {};
    auto const document = ReadDocument(path);
    if (document.GetNamedNumber(L"version", 0) != 1) throw hresult_error(E_INVALIDARG, L"This theme library version is unsupported.");
    auto const list = document.GetNamedArray(L"themes");
    if (list.Size() > MaxThemes) throw hresult_error(E_INVALIDARG, L"The library supports up to 128 themes.");
    std::vector<Theme> themes;
    for (auto const& item : list) themes.push_back(DecodeTheme(item.GetObject()));
    return themes;
}

void SaveThemes(std::filesystem::path const& path, std::vector<Theme> const& previous, std::vector<Theme> const& themes)
{
    if (themes.size() > MaxThemes) throw hresult_error(E_INVALIDARG, L"The library supports up to 128 themes.");
    winrt::handle mutex{CreateMutexW(nullptr, FALSE, L"Local\\MicaDiscordPhoenix.ThemeLibrary")};
    if (!mutex) throw_last_error();
    Lock guard(mutex.get(), 1500);
    if (!guard) throw hresult_error(E_FAIL, L"The theme library is busy. Try again.");
    if (LoadThemes(path) != previous) {
        throw hresult_error(E_FAIL, L"The theme library changed in another window. Reopen Mica before saving again.");
    }
    JsonObject document;
    document.SetNamedValue(L"version", JsonValue::CreateNumberValue(1));
    JsonArray list;
    for (auto const& theme : themes) list.Append(EncodeTheme(theme));
    document.SetNamedValue(L"themes", list);
    WriteDocument(path, document);
}

namespace {

std::filesystem::path BackgroundDirectory(std::filesystem::path const& iconDirectory)
{
    if (iconDirectory.empty()) throw hresult_error(E_INVALIDARG, L"Choose a location for the theme's images.");
    return iconDirectory.parent_path() / L"backgrounds";
}

std::vector<uint8_t> DecodeAttachment(hstring const& encoded, size_t limit)
{
    DWORD size{};
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT;
    if (encoded.empty() || !CryptStringToBinaryW(encoded.c_str(), encoded.size(), flags, nullptr, &size, nullptr, nullptr) ||
        !size || size > limit) {
        throw hresult_error(E_INVALIDARG, L"A theme image is missing, invalid or too large.");
    }
    std::vector<uint8_t> bytes(size);
    if (!CryptStringToBinaryW(encoded.c_str(), encoded.size(), flags, bytes.data(), &size, nullptr, nullptr)) throw_last_error();
    return bytes;
}

JsonValue EncodeAttachment(std::span<uint8_t const> bytes)
{
    auto const length = static_cast<DWORD>(bytes.size());
    DWORD size{};
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    if (!CryptBinaryToStringW(bytes.data(), length, flags, nullptr, &size)) throw_last_error();
    std::wstring encoded(size, L'\0');
    if (!CryptBinaryToStringW(bytes.data(), length, flags, encoded.data(), &size)) throw_last_error();
    encoded.resize(size);
    return JsonValue::CreateStringValue(encoded);
}

}

Theme ImportTheme(std::filesystem::path const& path, std::filesystem::path const& iconDirectory)
{
    // Reserve room for both base64 attachments plus the profile JSON.
    constexpr auto maxThemeBytes = 1024 * 1024 + (MaxBackgroundBytes + MaxIconBytes + 4) / 3 * 4;
    auto const document = ReadDocument(path, maxThemeBytes);
    if (document.GetNamedString(L"format", L"") == ThemeFormat && document.GetNamedNumber(L"version", 0) == 1) {
        auto theme = DecodeTheme(document);
        // IDs belong to one local library. Imports must supply their own bytes.
        auto& icon = theme.profile.homeIcon;
        auto& background = theme.profile.background;
        icon.asset = {};
        std::filesystem::path importedBackground;
        if (HasBackground(background) || document.HasKey(L"backgroundImage")) {
            auto const bytes = DecodeAttachment(document.GetNamedString(L"backgroundImage", L""), MaxBackgroundBytes);
            auto const directory = BackgroundDirectory(iconDirectory);
            background.asset = StoreBackground(directory, bytes).asset;
            importedBackground = BackgroundAssetPath(directory, background);
        }
        try {
            if (icon.mode == HomeIconMode::Image) {
                auto const bytes = DecodeAttachment(document.GetNamedString(L"iconImage", L""), MaxIconBytes);
                icon.asset = StoreIcon(iconDirectory, bytes).asset;
            }
        } catch (...) {
            std::error_code ignored;
            if (!importedBackground.empty()) std::filesystem::remove(importedBackground, ignored);
            throw;
        }
        return theme;
    }
    if (!document.HasKey(L"format") && document.HasKey(L"areas") && document.HasKey(L"backdrop")) {
        auto profile = DecodeProfile(document);
        profile.background.asset = {};
        profile.homeIcon.asset = {};
        if (profile.homeIcon.mode == HomeIconMode::Image) profile.homeIcon.mode = HomeIconMode::Discord;
        return {ThemeName(path.stem().native().substr(0, 64)), profile};
    }
    throw hresult_error(E_INVALIDARG, L"Choose an exported Mica Discord Phoenix theme or a saved profile.");
}

void ExportTheme(std::filesystem::path const& path, Theme const& theme, std::filesystem::path const& iconDirectory)
{
    auto portable = theme;
    portable.profile.homeIcon.asset = {};
    portable.profile.background.asset = {};
    auto document = EncodeTheme(portable);
    document.SetNamedValue(L"format", JsonValue::CreateStringValue(ThemeFormat));
    document.SetNamedValue(L"version", JsonValue::CreateNumberValue(1));
    if (theme.profile.homeIcon.mode == HomeIconMode::Image) {
        auto const bytes = ReadIconBytes(IconAssetPath(iconDirectory, theme.profile.homeIcon));
        document.SetNamedValue(L"iconImage", EncodeAttachment(bytes));
    }
    if (HasBackground(theme.profile.background)) {
        auto const file = BackgroundAssetPath(BackgroundDirectory(iconDirectory), theme.profile.background);
        document.SetNamedValue(L"backgroundImage", EncodeAttachment(ReadBackgroundBytes(file)));
    }
    WriteDocument(path, document);
}

LiveProfile::LiveProfile(Profile const& initial) : state(std::make_unique<State>())
{
    state->mutex = winrt::handle{CreateMutexW(nullptr, FALSE, LockName)};
    if (!state->mutex) throw_last_error();
    Lock guard(state->mutex.get(), 100);
    if (!guard) throw hresult_error(E_FAIL, L"The live profile is busy.");
    state->mapping = winrt::handle{CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(LiveProfilePacket), MapName)};
    auto const existing = GetLastError() == ERROR_ALREADY_EXISTS;
    if (!state->mapping) throw_last_error();
    state->packet = static_cast<LiveProfilePacket*>(MapViewOfFile(state->mapping.get(), FILE_MAP_ALL_ACCESS, 0, 0, sizeof(LiveProfilePacket)));
    if (!state->packet) throw_last_error();
    if (!existing) {
        *state->packet = {1, initial};
        state->revision = 1;
    }
}

LiveProfile::~LiveProfile() = default;

std::optional<Profile> LiveProfile::Read()
{
    Lock guard(state->mutex.get(), 0);
    if (!guard) return std::nullopt;
    auto& packet = *state->packet;
    if (packet.captureEditor && (state->editorPid != packet.captureEditor || !state->editor)) {
        state->editorPid = packet.captureEditor;
        state->editor = winrt::handle{OpenProcess(SYNCHRONIZE, FALSE, packet.captureEditor)};
    }
    if (packet.profile.captureForProfileBlur && (!packet.captureEditor || !state->editor ||
        WaitForSingleObject(state->editor.get(), 0) != WAIT_TIMEOUT)) {
        packet.captureEditor = 0;
        packet.profile.captureForProfileBlur = false;
        ++packet.revision;
    }
    if (!packet.captureEditor) {
        state->editor.close();
        state->editorPid = 0;
    }
    if (packet.revision == state->revision) return std::nullopt;
    state->revision = state->packet->revision;
    auto profile = state->packet->profile;
    for (auto& blur : profile.surfaceBlur) blur = std::min(blur, MaxSurfaceBlur);
    for (size_t i = 0; i < profile.palette.size(); ++i) {
        auto& entry = profile.palette[i];
        if (!SupportsGradient(static_cast<Area>(i))) {
            entry = {entry.rgb, entry.opacity};
            continue;
        }
        if (entry.mode > FillMode::Radial) entry.mode = FillMode::Solid;
        entry.angle = std::min(entry.angle, MaxFillAngle);
        entry.rgbB &= 0xFFFFFFu;
    }
    return profile;
}

bool SendLiveProfile(Profile const& profile)
{
    winrt::handle mapping{OpenFileMappingW(FILE_MAP_WRITE, FALSE, MapName)};
    winrt::handle mutex{OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, LockName)};
    if (!mapping || !mutex) return false;
    Lock guard(mutex.get(), 20);
    if (!guard) return false;
    auto* packet = static_cast<LiveProfilePacket*>(MapViewOfFile(mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof(LiveProfilePacket)));
    if (!packet) return false;
    packet->profile = profile;
    packet->captureEditor = profile.captureForProfileBlur ? GetCurrentProcessId() : 0;
    ++packet->revision;
    UnmapViewOfFile(packet);
    return true;
}

void StopProfileCapture() noexcept
{
    winrt::handle mapping{OpenFileMappingW(FILE_MAP_WRITE, FALSE, MapName)};
    winrt::handle mutex{OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, LockName)};
    if (!mapping || !mutex) return;
    Lock guard(mutex.get(), 500);
    if (!guard) return;
    auto* packet = static_cast<LiveProfilePacket*>(MapViewOfFile(mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof(LiveProfilePacket)));
    if (!packet) return;
    if (packet->captureEditor == GetCurrentProcessId()) {
        packet->captureEditor = 0;
        packet->profile.captureForProfileBlur = false;
        ++packet->revision;
    }
    UnmapViewOfFile(packet);
}

}
