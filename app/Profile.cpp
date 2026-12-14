#include "Profile.h"

#include <windows.h>
#include <winrt/Windows.Data.Json.h>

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
constexpr auto MapName = L"Local\\MicaDiscordPhoenix.LiveProfile.2";
constexpr auto LockName = L"Local\\MicaDiscordPhoenix.LiveProfileLock.2";
constexpr std::array Keys{L"Window", L"Title", L"Servers", L"Channels", L"Chat", L"Members", L"Composer", L"Account", L"Controls"};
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

Profile LoadProfile(std::filesystem::path const& path)
{
    Profile profile;
    if (!std::filesystem::exists(path)) return profile;
    std::ifstream input(path, std::ios::binary);
    if (!input) throw hresult_error(E_FAIL, L"The saved profile could not be opened.");
    std::string bytes((std::istreambuf_iterator<char>(input)), {});
    if (bytes.starts_with("\xef\xbb\xbf")) bytes.erase(0, 3);
    auto const document = JsonObject::Parse(to_hstring(bytes));
    auto const material = document.GetNamedString(L"backdrop", L"acrylic");
    auto const hdr = document.GetNamedString(L"hdr", L"auto");
    profile.keepBackdropInBackground = document.GetNamedBoolean(L"keepBackdropInBackground", false);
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

void SaveProfile(std::filesystem::path const& path, Profile const& profile)
{
    JsonObject document;
    document.SetNamedValue(L"backdrop", JsonValue::CreateStringValue(MaterialName(profile.material)));
    document.SetNamedValue(L"hdr", JsonValue::CreateStringValue(HdrName(profile.hdr)));
    document.SetNamedValue(L"keepBackdropInBackground", JsonValue::CreateBooleanValue(profile.keepBackdropInBackground));
    JsonObject areas;
    for (size_t i = 0; i < Keys.size(); ++i) {
        JsonObject area;
        area.SetNamedValue(L"color", JsonValue::CreateStringValue(FormatRgb(profile.palette[i].rgb)));
        area.SetNamedValue(L"opacity", JsonValue::CreateNumberValue(profile.palette[i].opacity));
        areas.SetNamedValue(Keys[i], area);
    }
    document.SetNamedValue(L"areas", areas);
    std::filesystem::create_directories(path.parent_path());
    auto const pending = path.parent_path() / (L"profile-" + std::to_wstring(GetCurrentProcessId()) + L".tmp");
    std::ofstream output(pending, std::ios::binary | std::ios::trunc);
    output << to_string(document.Stringify()) << '\n';
    output.close();
    if (!output || !MoveFileExW(pending.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ignored;
        std::filesystem::remove(pending, ignored);
        throw hresult_error(E_FAIL, L"The profile could not be saved.");
    }
}

LiveProfile::LiveProfile(Profile const& initial) : state(std::make_unique<State>())
{
    state->mapping = winrt::handle{CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(LiveProfilePacket), MapName)};
    state->mutex = winrt::handle{CreateMutexW(nullptr, FALSE, LockName)};
    if (!state->mapping || !state->mutex) throw_last_error();
    Lock guard(state->mutex.get(), 100);
    if (!guard) throw hresult_error(E_FAIL, L"The live profile is busy.");
    state->packet = static_cast<LiveProfilePacket*>(MapViewOfFile(state->mapping.get(), FILE_MAP_ALL_ACCESS, 0, 0, sizeof(LiveProfilePacket)));
    if (!state->packet) throw_last_error();
    *state->packet = {1, initial};
    state->revision = 1;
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
