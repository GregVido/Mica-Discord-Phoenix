#include "Profile.h"

#include <windows.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

#include <algorithm>
#include <cmath>
#include <fstream>

namespace mica {

struct LiveProfilePacket {
    uint64_t revision;
    Profile profile;
};

struct LiveProfile::State {
    winrt::handle mapping, mutex;
    LiveProfilePacket* packet{};
    uint64_t revision{};
    ~State() { if (packet) UnmapViewOfFile(packet); }
};

namespace {

using namespace winrt;
using namespace Windows::Data::Json;
constexpr auto MapName = L"Local\\MicaDiscordPhoenix.LiveProfile.3";
constexpr auto LockName = L"Local\\MicaDiscordPhoenix.LiveProfileLock.3";
constexpr auto ThemeFormat = L"mica-discord-phoenix-theme";
constexpr size_t MaxThemes = 128;
constexpr std::array Keys{L"Window", L"Title", L"Servers", L"Channels", L"Chat", L"Members", L"Composer", L"Account", L"Controls", L"ProfileCard"};
static_assert(Keys.size() == AreaCount);
constexpr std::array Materials{Material::Acrylic, Material::Mica, Material::MicaAlt, Material::Solid};
constexpr std::array Policies{HdrPolicy::Automatic, HdrPolicy::Solid, HdrPolicy::Experimental};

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

JsonObject ReadDocument(std::filesystem::path const& path)
{
    if (std::filesystem::file_size(path) > 1024 * 1024) throw hresult_error(E_INVALIDARG, L"This file exceeds the 1 MB profile limit.");
    std::ifstream input(path, std::ios::binary);
    if (!input) throw hresult_error(E_FAIL, L"The profile file could not be opened.");
    std::string bytes((std::istreambuf_iterator<char>(input)), {});
    if (bytes.starts_with("\xef\xbb\xbf")) bytes.erase(0, 3);
    JsonObject result{nullptr};
    if (!JsonObject::TryParse(to_hstring(bytes), result)) throw hresult_error(E_INVALIDARG, L"This file does not contain a valid JSON profile.");
    return result;
}

Profile DecodeProfile(JsonObject const& document)
{
    Profile profile;
    auto const material = document.GetNamedString(L"backdrop", L"acrylic");
    auto const hdr = document.GetNamedString(L"hdr", L"auto");
    profile.keepBackdropInBackground = document.GetNamedBoolean(L"keepBackdropInBackground", false);
    profile.protectChatText = document.GetNamedBoolean(L"protectChatText", profile.protectChatText);
    for (auto value : Materials) if (material == MaterialName(value)) profile.material = value;
    for (auto value : Policies) if (hdr == HdrName(value)) profile.hdr = value;

    auto const areas = document.GetNamedObject(L"areas", JsonObject());
    for (size_t i = 0; i < Keys.size(); ++i) {
        auto& defaults = profile.palette[i];
        auto const area = areas.GetNamedObject(Keys[i], JsonObject());
        auto const color = area.GetNamedString(L"color", FormatRgb(defaults.rgb));
        auto const opacity = area.GetNamedNumber(L"opacity", defaults.opacity);
        defaults.rgb = ParseRgb(color);
        defaults.opacity = static_cast<uint32_t>(std::lround(std::clamp(opacity, 0.0, 100.0)));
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
    JsonObject areas;
    for (size_t i = 0; i < Keys.size(); ++i) {
        JsonObject area;
        area.SetNamedValue(L"color", JsonValue::CreateStringValue(FormatRgb(profile.palette[i].rgb)));
        area.SetNamedValue(L"opacity", JsonValue::CreateNumberValue(profile.palette[i].opacity));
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

void SaveProfile(std::filesystem::path const& path, Profile const& profile)
{
    WriteDocument(path, EncodeProfile(profile));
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

Theme ImportTheme(std::filesystem::path const& path)
{
    auto const document = ReadDocument(path);
    if (document.GetNamedString(L"format", L"") == ThemeFormat && document.GetNamedNumber(L"version", 0) == 1) return DecodeTheme(document);
    if (!document.HasKey(L"format") && document.HasKey(L"areas") && document.HasKey(L"backdrop")) {
        return {ThemeName(path.stem().native().substr(0, 64)), DecodeProfile(document)};
    }
    throw hresult_error(E_INVALIDARG, L"Choose an exported Mica Discord Phoenix theme or a saved profile.");
}

void ExportTheme(std::filesystem::path const& path, Theme const& theme)
{
    auto document = EncodeTheme(theme);
    document.SetNamedValue(L"format", JsonValue::CreateStringValue(ThemeFormat));
    document.SetNamedValue(L"version", JsonValue::CreateNumberValue(1));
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
    if (!guard || state->packet->revision == state->revision) return std::nullopt;
    state->revision = state->packet->revision;
    return state->packet->profile;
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
    ++packet->revision;
    UnmapViewOfFile(packet);
    return true;
}

}
