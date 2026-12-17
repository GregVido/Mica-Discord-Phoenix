#include "Launcher.h"
#include "BuildCache.h"
#include "PhoenixRenderer.h"

#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/base.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <memory>
#include <optional>
#include <regex>
#include <string>
#include <thread>

namespace mica {
namespace {

using std::filesystem::path;
using namespace std::chrono_literals;
constexpr auto Title = L"Mica Discord Phoenix";
constexpr auto LaunchArgument = L"--discord";
constexpr auto WatchArgument = L"--watch-discord";
constexpr auto SessionMutex = L"Local\\MicaDiscordPhoenix.Launcher";
constexpr auto WatchMutex = L"Local\\MicaDiscordPhoenix.Watcher";
constexpr auto WatchStopEvent = L"Local\\MicaDiscordPhoenix.WatcherStop";
constexpr auto VersionPattern = L"^(phoenix|app)-([0-9]{1,9})\\.([0-9]{1,9})\\.([0-9]{1,9})$";

struct Edition { wchar_t const* folder; wchar_t const* image; wchar_t const* label; char const* setting; };
constexpr std::array Editions{
    Edition{L"Discord", L"Discord.exe", L"Discord", "stable"},
    Edition{L"DiscordCanary", L"DiscordCanary.exe", L"Discord Canary", "canary"},
    Edition{L"DiscordPTB", L"DiscordPTB.exe", L"Discord PTB", "ptb"},
    Edition{L"DiscordDevelopment", L"DiscordDevelopment.exe", L"Discord Development", "development"},
};

Edition const& GetEdition(DiscordChannel channel) { return Editions.at(static_cast<size_t>(channel)); }

path KnownFolder(REFKNOWNFOLDERID id)
{
    PWSTR value{};
    winrt::check_hresult(SHGetKnownFolderPath(id, 0, nullptr, &value));
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(value, CoTaskMemFree);
    return value;
}

path Shortcut(REFKNOWNFOLDERID id)
{
    return KnownFolder(id) / L"Mica Discord Phoenix.lnk";
}

path DiscordShortcut()
{
    return KnownFolder(FOLDERID_Programs) / L"Discord Inc" / L"Discord.lnk";
}

path DiscordRoot(DiscordChannel channel)
{
    return KnownFolder(FOLDERID_LocalAppData) / GetEdition(channel).folder;
}

path MonitorShortcut() { return KnownFolder(FOLDERID_Startup) / L"Mica Discord Phoenix Monitor.lnk"; }

winrt::com_ptr<IShellLinkW> NewLink()
{
    return winrt::create_instance<IShellLinkW>(CLSID_ShellLink);
}

void ReadLink(path const& file, winrt::com_ptr<IShellLinkW> const& link)
{
    winrt::check_hresult(link.as<IPersistFile>()->Load(file.c_str(), STGM_READ));
}

bool SamePath(path const& first, path const& second)
{
    return CompareStringOrdinal(first.c_str(), -1, second.c_str(), -1, TRUE) == CSTR_EQUAL;
}

path LinkTarget(winrt::com_ptr<IShellLinkW> const& link)
{
    wchar_t target[32768]{};
    winrt::check_hresult(link->GetPath(target, static_cast<int>(std::size(target)), nullptr, 0));
    return target;
}

void SaveLink(path const& file, wchar_t const* arguments = LaunchArgument)
{
    auto link = NewLink();
    auto exe = Executable();
    winrt::check_hresult(link->SetPath(exe.c_str()));
    winrt::check_hresult(link->SetWorkingDirectory(exe.parent_path().c_str()));
    winrt::check_hresult(link->SetArguments(arguments));
    winrt::check_hresult(link->SetDescription(L"Open Discord Phoenix with the saved backdrop and colors"));
    winrt::check_hresult(link.as<IPersistFile>()->Save(file.c_str(), TRUE));
}

struct Build { path image; bool native{}; };
struct Running { DWORD pid{}; Build build; };
struct OfficialLaunch { path image; std::wstring arguments; };

std::wstring ChannelObject(DiscordChannel channel, std::wstring_view purpose)
{
    std::wstring name = L"Local\\MicaDiscordPhoenix.";
    name.append(purpose);
    name.push_back(L'.');
    name.append(GetEdition(channel).folder);
    return name;
}

std::optional<OfficialLaunch> FindOfficial(DiscordChannel channel)
{
    auto const root = DiscordRoot(channel);
    auto const image = GetEdition(channel).image;
    if (std::filesystem::is_regular_file(root / image)) return OfficialLaunch{root / image, {}};
    if (std::filesystem::is_regular_file(root / L"Update.exe")) {
        return OfficialLaunch{root / L"Update.exe", std::wstring(L"--processStart ") + image};
    }
    return std::nullopt;
}

std::optional<Build> FindInstalled(DiscordChannel channel)
{
    auto const root = DiscordRoot(channel);
    if (!std::filesystem::is_directory(root)) return std::nullopt;
    static const std::wregex pattern(VersionPattern);
    std::array<unsigned long, 3> newest{};
    std::optional<Build> result;
    for (auto const& folder : std::filesystem::directory_iterator(root)) {
        auto const name = folder.path().filename().native();
        std::wsmatch version;
        if (!std::regex_match(name, version, pattern)) continue;
        auto const native = version[1] == L"phoenix";
        auto const parts = std::array{std::stoul(version[2]), std::stoul(version[3]), std::stoul(version[4])};
        auto const executable = folder.path() / GetEdition(channel).image;
        if ((!result || (native && !result->native) || (native == result->native && parts > newest)) &&
            std::filesystem::is_regular_file(executable)) {
            newest = parts;
            result = Build{executable, native};
        }
    }
    return result;
}

std::optional<Build> InspectDiscord(DWORD pid, path const& root, wchar_t const* imageName)
{
    winrt::handle process{ OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) };
    if (!process) return std::nullopt;
    wchar_t name[32768]{};
    auto size = static_cast<DWORD>(std::size(name));
    if (!QueryFullProcessImageNameW(process.get(), 0, name, &size)) return std::nullopt;
    path const image(name);
    if (!SamePath(image.filename(), imageName) || !SamePath(image.parent_path().parent_path(), root)) return std::nullopt;
    auto const version = image.parent_path().filename().native();
    static const std::wregex pattern(VersionPattern);
    if (!std::regex_match(version, pattern)) return std::nullopt;
    return Build{image, version.starts_with(L"phoenix-")};
}

Running FindRunning(DiscordChannel channel, DWORD ignore = 0, bool nativeOnly = false)
{
    auto const root = DiscordRoot(channel);
    auto const imageName = GetEdition(channel).image;
    auto const snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) winrt::throw_last_error();
    winrt::handle processes{ snapshot };
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    Running classic;
    for (bool valid = Process32FirstW(processes.get(), &entry); valid;
         valid = Process32NextW(processes.get(), &entry)) {
        if (entry.th32ProcessID == ignore || _wcsicmp(entry.szExeFile, imageName) != 0) continue;
        if (auto build = InspectDiscord(entry.th32ProcessID, root, imageName)) {
            if (build->native) return {entry.th32ProcessID, std::move(*build)};
            if (!nativeOnly && !classic.pid) classic = {entry.th32ProcessID, std::move(*build)};
        }
    }
    return classic;
}

BOOL CALLBACK CloseDiscordWindow(HWND window, LPARAM parameter)
{
    DWORD pid{};
    GetWindowThreadProcessId(window, &pid);
    if (pid == static_cast<DWORD>(parameter)) PostMessageW(window, WM_CLOSE, 0, 0);
    return TRUE;
}

uint64_t FileTimeTicks(FILETIME time)
{
    return (static_cast<uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

std::optional<BuildStamp> InspectBuild(path const& image)
{
    auto const raw = CreateFileW(image.c_str(), FILE_READ_ATTRIBUTES,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (raw == INVALID_HANDLE_VALUE) return std::nullopt;
    winrt::handle file{raw};
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.get(), &info)) return std::nullopt;
    return BuildStamp{info.dwVolumeSerialNumber,
                      (uint64_t{info.nFileIndexHigh} << 32) | info.nFileIndexLow,
                      (uint64_t{info.nFileSizeHigh} << 32) | info.nFileSizeLow,
                      FileTimeTicks(info.ftLastWriteTime)};
}

std::optional<bool> PhoenixBootStable(path const& marker, std::wstring_view version, uint64_t created)
{
    constexpr uint64_t WindowsEpochMs = 11644473600000;
    std::ifstream input(marker, std::ios::binary);
    if (!input) return std::nullopt;
    std::array<char, 512> bytes{};
    input.read(bytes.data(), bytes.size());
    if (!input.eof()) return std::nullopt;
    using winrt::Windows::Data::Json::JsonObject;
    JsonObject data{nullptr};
    try {
        if (!JsonObject::TryParse(winrt::to_hstring(std::string_view(bytes.data(), static_cast<size_t>(input.gcount()))), data) ||
            data.GetNamedNumber(L"schema", 0) != 1 || data.GetNamedString(L"version", L"") != version) return std::nullopt;
        auto const started = data.GetNamedNumber(L"started_at", 0);
        auto const processStart = static_cast<double>(created / 10000 - WindowsEpochMs);
        if (started < processStart - 1000) return std::nullopt;
        auto const attempts = data.GetNamedNumber(L"attempts", -1);
        if (attempts < 0) return std::nullopt;
        return attempts == 0 && data.GetNamedBoolean(L"stable", true);
    } catch (winrt::hresult_error const&) {
        return std::nullopt;
    }
}

std::optional<bool> PhoenixBootStable(DiscordChannel channel, std::wstring_view version, uint64_t created)
{
    auto const root = DiscordRoot(channel);
    auto const data = path(root.native() + L"-PhoenixData");
    if (auto const stable = PhoenixBootStable(data / L"boot-state", version, created)) return stable;
    return PhoenixBootStable(root / L"phoenix" / L"boot-state", version, created);
}

void WaitForPhoenixStartup(DiscordChannel channel)
{
    auto const running = FindRunning(channel, 0, true);
    if (!running.pid) return;
    winrt::handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, running.pid)};
    if (!process) return;
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(process.get(), &created, &exited, &kernel, &user)) return;
    auto const start = FileTimeTicks(created);
    auto const version = running.build.image.parent_path().filename().native().substr(8);
    // The marker is owned by Discord. A healthy start resets its attempt count to zero.
    while (WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT) {
        auto const stable = PhoenixBootStable(channel, version, start);
        if (stable == true) return;
        FILETIME now{};
        GetSystemTimeAsFileTime(&now);
        auto const current = FileTimeTicks(now);
        auto const elapsedMs = current >= start ? (current - start) / 10000 : 0;
        if (!stable && elapsedMs >= 35000) return;
        if (elapsedMs >= 70000) {
            throw winrt::hresult_error(E_FAIL, L"Discord Phoenix has not finished starting. Wait for its window to finish loading and try again.");
        }
        WaitForSingleObject(process.get(), 250);
    }
}

void CloseDiscord(DiscordChannel channel)
{
    WaitForPhoenixStartup(channel);
    auto const deadline = std::chrono::steady_clock::now() + 10s;
    for (auto running = FindRunning(channel); running.pid; running = FindRunning(channel)) {
        if (std::chrono::steady_clock::now() >= deadline) {
            throw winrt::hresult_error(E_FAIL, L"Discord could not be fully closed. Quit it from the notification area and try again.");
        }
        winrt::handle process{OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, running.pid)};
        if (!process) {
            if (GetLastError() == ERROR_INVALID_PARAMETER) continue;
            winrt::throw_last_error();
        }
        auto const verified = InspectDiscord(running.pid, DiscordRoot(channel), GetEdition(channel).image);
        if (!verified || !SamePath(verified->image, running.build.image)) continue;
        EnumWindows(CloseDiscordWindow, static_cast<LPARAM>(running.pid));
        auto const wait = WaitForSingleObject(process.get(), 2500);
        if (wait == WAIT_OBJECT_0) continue;
        if (wait != WAIT_TIMEOUT || (!TerminateProcess(process.get(), 0) && WaitForSingleObject(process.get(), 0) != WAIT_OBJECT_0)) {
            winrt::throw_last_error();
        }
        if (WaitForSingleObject(process.get(), 2000) != WAIT_OBJECT_0) {
            throw winrt::hresult_error(E_FAIL, L"Discord is still closing. Try again in a moment.");
        }
    }
}

path LaunchLog(DiscordChannel channel)
{
    auto const file = channel == DiscordChannel::Stable ? std::wstring(L"launch.log")
        : std::wstring(L"launch-") + GetEdition(channel).folder + L".log";
    return AppData() / file;
}

int Render(DiscordChannel channel, Build const& build, DWORD pid = 0, PhoenixLayout const& layout = {},
           HandoffRecovery* handoff = nullptr)
{
    auto const data = AppData();
    std::filesystem::create_directories(data);
    std::ofstream output(LaunchLog(channel), std::ios::binary | std::ios::trunc);
    if (!output) throw winrt::hresult_error(E_FAIL, L"The renderer log could not be opened.");
    winrt::handle native{CreateEventW(nullptr, TRUE, FALSE, ChannelObject(channel, L"Native").c_str())};
    winrt::handle windowOnly{CreateEventW(nullptr, TRUE, FALSE, ChannelObject(channel, L"WindowOnly").c_str())};
    if (!native || !windowOnly) winrt::throw_last_error();
    bool effectsApplied{};
    RenderStatus const status{[&](std::wstring_view message, RenderPhase phase) {
        output << winrt::to_string(message) << std::endl;
        if (phase == RenderPhase::Native) SetEvent(native.get());
        if (phase == RenderPhase::WindowOnly) SetEvent(windowOnly.get());
        effectsApplied |= phase != RenderPhase::Pending;
    }};
    try {
        status(L"Checking rendering compatibility for " + build.image.parent_path().filename().native() + L"…");
        auto const initial = LoadProfile(data / L"profile.json");
        LiveProfile live(initial);
        if (pid) {
            AttachPhoenix(pid, build.image, layout, initial, live, status, handoff);
            if (handoff && handoff->closing && DirectLaunchEnabled() && !FindRunning(channel, pid).pid) {
                try {
                    RunPhoenix(build.image, true, live.Read().value_or(initial), live, status);
                } catch (...) {
                    if (!FindRunning(channel, pid).pid) OpenDiscord(channel);
                    throw;
                }
            }
        } else {
            RunPhoenix(build.image, build.native, initial, live, status);
        }
    } catch (winrt::hresult_error const& error) {
        status(error.message());
        if (!pid) throw;
        return effectsApplied ? 0 : 1;
    } catch (std::exception const& error) {
        status(winrt::to_hstring(error.what()));
        if (!pid) throw;
        return effectsApplied ? 0 : 1;
    }
    return 0;
}

std::wstring Tail(path const& log)
{
    std::ifstream stream(log, std::ios::binary);
    stream.seekg(0, std::ios::end);
    auto const length = static_cast<std::streamoff>(stream.tellg());
    if (length <= 0) return {};
    stream.seekg(length - (std::min)(length, static_cast<std::streamoff>(2000)));
    std::string bytes((std::istreambuf_iterator<char>(stream)), {});
    try { return winrt::to_hstring(bytes).c_str(); }
    catch (winrt::hresult_error const&) { return {}; }
}

bool EnabledEvent(DiscordChannel channel, std::wstring_view name)
{
    winrt::handle event{OpenEventW(SYNCHRONIZE, FALSE, ChannelObject(channel, name).c_str())};
    return event && WaitForSingleObject(event.get(), 0) == WAIT_OBJECT_0;
}

bool ClientSession(DiscordChannel channel)
{
    winrt::handle session{OpenMutexW(SYNCHRONIZE, FALSE, ChannelObject(channel, L"Session").c_str())};
    return static_cast<bool>(session);
}

ClientState RunningState(DiscordChannel channel, Running const& running, bool expectsPhoenix)
{
    if (!running.pid) return ClientState::Closed;
    if (expectsPhoenix && !running.build.native) return ClientState::Electron;
    if (EnabledEvent(channel, L"Native")) return ClientState::Active;
    if (EnabledEvent(channel, L"WindowOnly")) return ClientState::WindowOnly;
    return ClientSession(channel) ? ClientState::Applying : ClientState::Open;
}

bool HasVisibleWindow(DWORD pid)
{
    if (!pid) return false;
    struct Search { DWORD pid; bool visible; } search{pid, false};
    EnumWindows([](HWND window, LPARAM parameter) -> BOOL {
        auto& candidate = *reinterpret_cast<Search*>(parameter);
        DWORD owner{};
        GetWindowThreadProcessId(window, &owner);
        if (owner != candidate.pid || !IsWindowVisible(window) || IsIconic(window) || GetWindow(window, GW_OWNER)) return TRUE;
        candidate.visible = true;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.visible;
}

using ConfiguredChannels = std::array<bool, DiscordChannels.size()>;

ConfiguredChannels EnabledChannels()
{
    ConfiguredChannels channels{};
    auto const file = AppData() / L"installed-channels.txt";
    if (!std::filesystem::exists(file)) {
        channels.at(static_cast<size_t>(SelectedChannel())) = DirectLaunchEnabled();
        return channels;
    }
    std::ifstream input(file);
    if (!input) throw winrt::hresult_error(E_FAIL, L"The installed channels could not be read.");
    std::string choice;
    while (std::getline(input, choice)) {
        for (auto channel : DiscordChannels) {
            if (choice == GetEdition(channel).setting) channels.at(static_cast<size_t>(channel)) = true;
        }
    }
    return channels;
}

void SaveChannels(ConfiguredChannels const& channels)
{
    auto const root = AppData();
    std::filesystem::create_directories(root);
    auto const pending = root / (L"installed-" + std::to_wstring(GetCurrentProcessId()) + L".tmp");
    std::ofstream output(pending);
    for (auto channel : DiscordChannels) {
        if (channels.at(static_cast<size_t>(channel))) output << GetEdition(channel).setting << '\n';
    }
    output.close();
    if (!output || !MoveFileExW(pending.c_str(), (root / L"installed-channels.txt").c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ignored;
        std::filesystem::remove(pending, ignored);
        throw winrt::hresult_error(E_FAIL, L"The installed channels could not be saved.");
    }
}

}

path AppData()
{
    return KnownFolder(FOLDERID_LocalAppData) / L"Mica Discord Phoenix";
}

path Executable()
{
    wchar_t file[32768]{};
    auto const length = GetModuleFileNameW(nullptr, file, static_cast<DWORD>(std::size(file)));
    if (!length || length >= std::size(file)) winrt::throw_last_error();
    return std::wstring_view(file, length);
}

std::wstring_view ChannelLabel(DiscordChannel channel) { return GetEdition(channel).label; }

std::vector<DiscordClient> ScanClients()
{
    auto const configured = EnabledChannels();
    std::vector<DiscordClient> clients;
    for (auto channel : DiscordChannels) {
        auto const installed = FindInstalled(channel);
        auto const launch = FindOfficial(channel);
        if (!installed || !launch) continue;
        auto const running = FindRunning(channel);
        auto const& displayed = running.pid ? running.build : *installed;
        auto const version = displayed.image.parent_path().filename().native();
        auto const label = displayed.native ? L"Phoenix " + version.substr(8) : L"Classic " + version.substr(4);
        clients.push_back({channel, launch->image, label, configured.at(static_cast<size_t>(channel)),
                           RunningState(channel, running, installed->native), HasVisibleWindow(running.pid)});
    }
    return clients;
}

DiscordChannel SelectedChannel()
{
    std::ifstream input(AppData() / L"channel.txt");
    std::string choice;
    std::getline(input, choice);
    for (auto channel : DiscordChannels) if (choice == GetEdition(channel).setting) return channel;
    return DiscordChannel::Stable;
}

void SelectChannel(DiscordChannel channel)
{
    auto const root = AppData();
    std::filesystem::create_directories(root);
    auto const pending = root / (L"channel-" + std::to_wstring(GetCurrentProcessId()) + L".tmp");
    std::ofstream output(pending);
    output << GetEdition(channel).setting << '\n';
    output.close();
    if (!output || !MoveFileExW(pending.c_str(), (root / L"channel.txt").c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ignored;
        std::filesystem::remove(pending, ignored);
        throw winrt::hresult_error(E_FAIL, L"The Discord channel could not be saved.");
    }
}

bool DirectLaunchEnabled() { return std::filesystem::is_regular_file(MonitorShortcut()); }

void SetDirectLaunch(bool enabled)
{
    auto const shortcut = MonitorShortcut();
    winrt::handle stopped{OpenEventW(EVENT_MODIFY_STATE, FALSE, WatchStopEvent)};
    if (enabled) {
        SaveLink(shortcut, WatchArgument);
        if (stopped) ResetEvent(stopped.get());
        OpenFile(Executable(), WatchArgument);
    } else {
        std::filesystem::remove(shortcut);
        if (stopped) SetEvent(stopped.get());
    }
}

void EnsureDiscordMonitor()
{
    if (!DirectLaunchEnabled()) return;
    winrt::handle watcher{OpenMutexW(SYNCHRONIZE, FALSE, WatchMutex)};
    if (!watcher) OpenFile(Executable(), WatchArgument);
}

namespace {

HandoffRecovery RecoverLateStartup(DiscordChannel channel, Running const& running, HANDLE stopped)
{
    auto const version = running.build.image.parent_path().filename().native().substr(8);
    winrt::handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, running.pid)};
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!process || !GetProcessTimes(process.get(), &created, &exited, &kernel, &user)) return {};
    auto const startedAt = FileTimeTicks(created);
    HandoffRecovery recovery;
    recovery.canRestart = [channel, stopped, version, startedAt] {
        return WaitForSingleObject(stopped, 0) == WAIT_TIMEOUT && DirectLaunchEnabled() &&
               EnabledChannels().at(static_cast<size_t>(channel)) && PhoenixBootStable(channel, version, startedAt) == true;
    };
    if (channel == DiscordChannel::Development) {
        recovery.quitInTray = [pid = running.pid, startedAt] {
            winrt::handle target{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE, FALSE, pid)};
            FILETIME started{}, exited{}, kernel{}, user{};
            return target && GetProcessTimes(target.get(), &started, &exited, &kernel, &user) &&
                   FileTimeTicks(started) == startedAt && !HasVisibleWindow(pid) && TerminateProcess(target.get(), 0);
        };
    }
    return recovery;
}

void WatchChannel(DiscordChannel channel, HANDLE stopped)
{
    using Clock = std::chrono::steady_clock;
    winrt::handle ready{CreateEventW(nullptr, TRUE, FALSE, ChannelObject(channel, L"Ready").c_str())};
    if (!ready) winrt::throw_last_error();
    auto refresh = Clock::time_point{};
    bool enabled{};
    bool expectsPhoenix{};
    unsigned long lastPid{};
    unsigned long retryPid{};
    unsigned retries{};
    auto retryAt = Clock::time_point{};
    auto lastClassicSeen = Clock::time_point::min();
    BuildCache cache;
    while (WaitForSingleObject(stopped, enabled ? 35 : 250) == WAIT_TIMEOUT) {
        auto const now = Clock::now();
        if (now >= refresh) {
            if (!DirectLaunchEnabled()) return;
            auto const configured = EnabledChannels().at(static_cast<size_t>(channel));
            if (configured != enabled) {
                enabled = configured;
                lastPid = retryPid = 0;
                retries = 0;
                lastClassicSeen = Clock::time_point::min();
            }
            refresh = now + (enabled ? 1000ms : 350ms);
            if (!enabled) { ResetEvent(ready.get()); continue; }
            try {
                auto const installed = FindInstalled(channel);
                expectsPhoenix = installed && installed->native;
                if (expectsPhoenix) cache.Get(installed->image, BuildUse::Installed, InspectBuild, FindPhoenixLayout);
                else cache = {};
            } catch (std::exception const&) { cache = {}; }
            SetEvent(ready.get());
        }
        if (!enabled || ClientSession(channel)) continue;
        auto const running = FindRunning(channel, lastPid);
        if (!running.pid || (running.pid == retryPid && now < retryAt)) continue;
        if (expectsPhoenix && !running.build.native) {
            lastClassicSeen = now;
            continue;
        }
        winrt::handle session{CreateMutexW(nullptr, FALSE, ChannelObject(channel, L"Session").c_str())};
        if (GetLastError() == ERROR_ALREADY_EXISTS || !session) continue;
        winrt::handle anySession{CreateMutexW(nullptr, FALSE, SessionMutex)};
        if (!anySession) winrt::throw_last_error();
        auto detected = PhoenixLayout{};
        if (running.build.native) {
            try {
                detected = cache.Get(running.build.image, BuildUse::Running, InspectBuild, FindPhoenixLayout);
            } catch (std::exception const&) {}
        }
        HandoffRecovery handoff;
        if (detected.HasPalette() && (channel == DiscordChannel::Development || lastClassicSeen >= now - 15s)) {
            handoff = RecoverLateStartup(channel, running, stopped);
        }
        auto const failed = Render(channel, running.build, running.pid, detected, handoff.canRestart ? &handoff : nullptr) != 0;
        if (failed && (running.pid != retryPid || retries < 2)) {
            if (running.pid != retryPid) retries = 0;
            retryPid = running.pid;
            retryAt = Clock::now() + 250ms * ++retries;
        } else {
            lastPid = running.pid;
            retryPid = 0;
            retries = 0;
            lastClassicSeen = Clock::time_point::min();
        }
        refresh = Clock::time_point{};
    }
}

}

int WatchDiscord()
{
    winrt::handle watcher{CreateMutexW(nullptr, FALSE, WatchMutex)};
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    if (!watcher) winrt::throw_last_error();
    winrt::handle stopped{CreateEventW(nullptr, TRUE, FALSE, WatchStopEvent)};
    if (!stopped) winrt::throw_last_error();
    std::array<std::jthread, DiscordChannels.size()> workers;
    for (auto channel : DiscordChannels) {
        workers.at(static_cast<size_t>(channel)) = std::jthread([channel, stop = stopped.get()] {
            try {
                winrt::init_apartment();
                WatchChannel(channel, stop);
                winrt::uninit_apartment();
            } catch (winrt::hresult_error const& error) {
                std::ofstream(LaunchLog(channel), std::ios::app) << winrt::to_string(error.message()) << '\n';
            } catch (std::exception const& error) {
                std::ofstream(LaunchLog(channel), std::ios::app) << error.what() << '\n';
            }
        });
    }
    return 0;
}

void OpenDiscord(DiscordChannel channel)
{
    auto const launch = FindOfficial(channel);
    if (!launch || !FindInstalled(channel)) throw winrt::hresult_error(E_FAIL, L"This Discord installation is no longer available.");
    OpenFile(launch->image, launch->arguments.empty() ? nullptr : launch->arguments.c_str());
}

void ConfigureDiscord(DiscordChannel channel, bool enable)
{
    auto const build = FindInstalled(channel);
    auto const official = FindOfficial(channel);
    if (!build || !official) {
        throw winrt::hresult_error(E_FAIL, L"Install this Discord channel before configuring Mica.");
    }
    winrt::handle operation{CreateMutexW(nullptr, FALSE, L"Local\\MicaDiscordPhoenix.Configure")};
    auto const alreadyRunning = GetLastError() == ERROR_ALREADY_EXISTS;
    if (!operation) winrt::throw_last_error();
    if (alreadyRunning) throw winrt::hresult_error(E_FAIL, L"Another Discord setup operation is in progress.");

    auto const wasOpen = FindRunning(channel).pid != 0;
    auto const previousChannel = SelectedChannel();
    auto const original = EnabledChannels();
    auto channels = original;
    channels.at(static_cast<size_t>(channel)) = enable;
    if (wasOpen) CloseDiscord(channel);
    try {
        SaveChannels(channels);
        SetDirectLaunch(std::ranges::any_of(channels, [](bool configured) { return configured; }));
        if (enable) {
            SelectChannel(channel);
            auto const deadline = std::chrono::steady_clock::now() + 10s;
            while (!EnabledEvent(channel, L"Ready")) {
                if (std::chrono::steady_clock::now() >= deadline) {
                    throw winrt::hresult_error(E_FAIL, L"The Discord monitor did not become ready. Try installing the effects again.");
                }
                std::this_thread::sleep_for(50ms);
            }
        } else {
            auto const deadline = std::chrono::steady_clock::now() + 3s;
            while (EnabledEvent(channel, L"Ready") && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(50ms);
        }
        if (enable && build->native && official->arguments.empty()) {
            // Ask the official bootstrapper for Phoenix for this themed launch.
            OpenFile(official->image, L"--distribution=phoenix");
        } else if (enable || wasOpen) {
            OpenDiscord(channel);
        }
    } catch (...) {
        try {
            SaveChannels(original);
            SelectChannel(previousChannel);
            SetDirectLaunch(std::ranges::any_of(original, [](bool configured) { return configured; }));
            if (wasOpen && !FindRunning(channel).pid) OpenDiscord(channel);
        } catch (...) {}
        throw;
    }
    if (!enable) return;
    auto const deadline = std::chrono::steady_clock::now() + 15s;
    ClientState state{};
    while (std::chrono::steady_clock::now() < deadline) {
        state = RunningState(channel, FindRunning(channel), build->native);
        if (state == ClientState::Active || state == ClientState::WindowOnly) return;
        std::this_thread::sleep_for(100ms);
    }
    if (state == ClientState::Electron) {
        throw winrt::hresult_error(E_FAIL, L"Discord fell back to Electron. Use Discord Settings → Phoenix to switch back after Phoenix can finish starting.");
    }
    auto const last = Tail(LaunchLog(channel));
    auto const message = L"Mica was registered, but Discord has not confirmed the effects. " +
        (last.empty() ? std::wstring(L"Check the launch log in Settings.") : last.substr(0, 400));
    throw winrt::hresult_error(E_FAIL, message);
}

void OpenFile(path const& file, wchar_t const* arguments)
{
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.lpFile = file.c_str();
    info.lpParameters = arguments;
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info)) winrt::throw_last_error();
}

void Launch() { OpenFile(Executable(), LaunchArgument); }

bool SessionActive()
{
    winrt::handle session{ OpenMutexW(SYNCHRONIZE, FALSE, SessionMutex) };
    return static_cast<bool>(session);
}

void OpenDataFolder()
{
    auto const directory = AppData();
    std::filesystem::create_directories(directory);
    OpenFile(directory);
}

int RunDiscord()
{
    auto const channel = SelectedChannel();
    winrt::handle session{ CreateMutexW(nullptr, FALSE, ChannelObject(channel, L"Session").c_str()) };
    auto const existing = GetLastError() == ERROR_ALREADY_EXISTS;
    if (!session) winrt::throw_last_error();
    if (existing) { OpenDiscord(channel); return 0; }
    winrt::handle anySession{CreateMutexW(nullptr, FALSE, SessionMutex)};
    if (!anySession) winrt::throw_last_error();
    auto const build = FindInstalled(channel);
    if (auto const running = FindRunning(channel, 0, build && build->native); running.pid) {
        return Render(channel, running.build, running.pid, running.build.native ? FindPhoenixLayout(running.build.image) : PhoenixLayout{});
    }
    if (build) return Render(channel, *build);
    throw winrt::hresult_error(E_FAIL, std::wstring(ChannelLabel(channel)) + L" was not found. Install it or select another channel.");
}

void CreateShortcuts()
{
    SaveLink(Shortcut(FOLDERID_Desktop));
    SaveLink(Shortcut(FOLDERID_Programs));
}

bool StartAtSignIn()
{
    return std::filesystem::is_regular_file(Shortcut(FOLDERID_Startup));
}

void SetStartAtSignIn(bool enabled)
{
    auto const file = Shortcut(FOLDERID_Startup);
    if (enabled) SaveLink(file);
    else std::filesystem::remove(file);
}

bool UsesDiscordShortcut()
{
    auto const file = DiscordShortcut();
    if (!std::filesystem::is_regular_file(file)) return false;
    auto link = NewLink();
    ReadLink(file, link);
    wchar_t arguments[256]{};
    winrt::check_hresult(link->GetArguments(arguments, static_cast<int>(std::size(arguments))));
    return SamePath(LinkTarget(link), Executable()) && std::wstring_view(arguments) == LaunchArgument;
}

void RedirectDiscordShortcut(bool enabled)
{
    auto const file = DiscordShortcut();
    auto const backup = AppData() / L"Discord-original.lnk";
    if (enabled == UsesDiscordShortcut()) return;
    if (enabled) {
        if (!std::filesystem::is_regular_file(file)) {
            throw winrt::hresult_error(E_FAIL, L"The Discord shortcut was not found in your Start menu. Create the Mica shortcuts instead.");
        }
        auto link = NewLink();
        ReadLink(file, link);
        auto const target = LinkTarget(link);
        auto const root = DiscordRoot(DiscordChannel::Stable);
        if (!SamePath(target, root / L"Update.exe") && !SamePath(target, root / L"Discord.exe")) {
            throw winrt::hresult_error(E_FAIL, L"The existing shortcut has a custom target. Create the Mica shortcuts instead.");
        }
        std::filesystem::create_directories(AppData());
        std::filesystem::copy_file(file, backup, std::filesystem::copy_options::overwrite_existing);
        SaveLink(file);
    } else {
        if (!std::filesystem::is_regular_file(backup)) {
            throw winrt::hresult_error(E_FAIL, L"The original Discord shortcut backup is missing.");
        }
        std::filesystem::copy_file(backup, file, std::filesystem::copy_options::overwrite_existing);
    }
}

void RefreshShortcuts()
{
    if (DirectLaunchEnabled()) SetDirectLaunch(true);
    for (auto const id : {FOLDERID_Desktop, FOLDERID_Programs, FOLDERID_Startup}) {
        auto const file = Shortcut(id);
        if (std::filesystem::is_regular_file(file)) SaveLink(file);
    }
    auto const original = DiscordShortcut();
    if (!std::filesystem::is_regular_file(original) ||
        !std::filesystem::is_regular_file(AppData() / L"Discord-original.lnk")) return;
    auto link = NewLink();
    ReadLink(original, link);
    wchar_t arguments[256]{};
    winrt::check_hresult(link->GetArguments(arguments, static_cast<int>(std::size(arguments))));
    if (std::wstring_view(arguments) == LaunchArgument &&
        SamePath(LinkTarget(link).filename(), Executable().filename())) SaveLink(original);
}

void RemoveShortcuts()
{
    if (DirectLaunchEnabled()) SetDirectLaunch(false);
    if (UsesDiscordShortcut()) RedirectDiscordShortcut(false);
    for (auto const id : {FOLDERID_Desktop, FOLDERID_Programs, FOLDERID_Startup}) {
        auto const file = Shortcut(id);
        if (!std::filesystem::is_regular_file(file)) continue;
        auto link = NewLink();
        ReadLink(file, link);
        if (SamePath(LinkTarget(link), Executable())) std::filesystem::remove(file);
    }
}

}
