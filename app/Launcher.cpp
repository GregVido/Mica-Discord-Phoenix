#include "Launcher.h"
#include "PhoenixRenderer.h"

#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winrt/base.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <memory>
#include <optional>
#include <regex>
#include <string>

namespace mica {
namespace {

using std::filesystem::path;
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

Running FindRunning(DiscordChannel channel, DWORD ignore = 0)
{
    auto const root = DiscordRoot(channel);
    auto const imageName = GetEdition(channel).image;
    auto const snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) winrt::throw_last_error();
    winrt::handle processes{ snapshot };
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (bool valid = Process32FirstW(processes.get(), &entry); valid;
         valid = Process32NextW(processes.get(), &entry)) {
        if (entry.th32ProcessID == ignore || _wcsicmp(entry.szExeFile, imageName) != 0) continue;
        if (auto build = InspectDiscord(entry.th32ProcessID, root, imageName)) return {entry.th32ProcessID, std::move(*build)};
    }
    return {};
}

BOOL CALLBACK ActivateDiscord(HWND window, LPARAM parameter)
{
    DWORD pid{};
    GetWindowThreadProcessId(window, &pid);
    if (!IsWindowVisible(window) || pid != static_cast<DWORD>(parameter)) return TRUE;
    if (IsIconic(window)) ShowWindow(window, SW_RESTORE);
    SetForegroundWindow(window);
    return FALSE;
}

int Render(Build const& build, DWORD pid = 0, PhoenixLayout const& layout = {})
{
    auto const data = AppData();
    std::filesystem::create_directories(data);
    std::ofstream output(data / L"launch.log", std::ios::binary | std::ios::trunc);
    if (!output) throw winrt::hresult_error(E_FAIL, L"The renderer log could not be opened.");
    auto const status = [&](std::wstring_view message) { output << winrt::to_string(message) << std::endl; };
    try {
        status(L"Checking rendering compatibility for " + build.image.parent_path().filename().native() + L"…");
        auto const initial = LoadProfile(data / L"profile.json");
        LiveProfile live(initial);
        if (pid) AttachPhoenix(pid, build.image, layout, initial, live, status);
        else RunPhoenix(build.image, build.native, initial, live, status);
    } catch (winrt::hresult_error const& error) {
        status(error.message());
        if (!pid) throw;
    } catch (std::exception const& error) {
        status(winrt::to_hstring(error.what()));
        if (!pid) throw;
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

std::wstring ChannelAvailability(DiscordChannel channel)
{
    auto const installed = FindInstalled(channel);
    if (!installed) return L"Not installed";
    if (!installed->native) return L"Classic client · Windows effects only";
    return L"Phoenix " + installed->image.parent_path().filename().native().substr(8);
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

int WatchDiscord()
{
    winrt::handle watcher{CreateMutexW(nullptr, FALSE, WatchMutex)};
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    if (!watcher) winrt::throw_last_error();
    winrt::handle stopped{CreateEventW(nullptr, TRUE, FALSE, WatchStopEvent)};
    if (!stopped) winrt::throw_last_error();

    // Prepare the read-only compatibility check before the official launcher starts Phoenix.
    using Clock = std::chrono::steady_clock;
    auto refresh = Clock::time_point{};
    auto channel = DiscordChannel::Stable;
    unsigned long lastPid{};
    path prepared;
    std::filesystem::file_time_type modified{};
    PhoenixLayout layout;
    while (WaitForSingleObject(stopped.get(), 35) == WAIT_TIMEOUT) {
        auto const now = Clock::now();
        if (now >= refresh) {
            if (!DirectLaunchEnabled()) return 0;
            auto const selected = SelectedChannel();
            if (selected != channel) { channel = selected; lastPid = 0; }
            refresh = now + std::chrono::seconds(2);
            try {
                auto const installed = FindInstalled(channel);
                if (installed && installed->native) {
                    auto const time = std::filesystem::last_write_time(installed->image);
                    if (installed->image != prepared || time != modified) {
                        layout = FindPhoenixLayout(installed->image);
                        modified = time;
                        prepared = installed->image;
                    }
                } else { prepared.clear(); layout = {}; }
            } catch (std::exception const&) { prepared.clear(); layout = {}; }
        }
        if (SessionActive()) continue;
        auto const running = FindRunning(channel, lastPid);
        if (!running.pid) continue;
        winrt::handle session{CreateMutexW(nullptr, FALSE, SessionMutex)};
        if (GetLastError() == ERROR_ALREADY_EXISTS || !session) continue;
        lastPid = running.pid;
        auto detected = PhoenixLayout{};
        if (running.build.native) {
            try {
                detected = running.build.image == prepared ? layout : FindPhoenixLayout(running.build.image);
            } catch (std::exception const&) {}
        }
        Render(running.build, running.pid, detected);
        refresh = Clock::time_point{};
    }
    return 0;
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

std::wstring SessionStatus()
{
    if (!SessionActive()) return DirectLaunchEnabled()
        ? L"Watching for launches of " + std::wstring(ChannelLabel(SelectedChannel())) + L"."
        : L"Discord will load this profile when opened from a Mica shortcut.";
    auto log = Tail(AppData() / L"launch.log");
    auto const last = log.find_last_not_of(L"\r\n");
    if (last == std::wstring::npos) return L"Starting the Mica session…";
    auto const start = log.rfind(L'\n', last);
    auto const offset = start == std::wstring::npos ? 0 : start + 1;
    return log.substr(offset, last - offset + 1);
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
    winrt::handle session{ CreateMutexW(nullptr, FALSE, SessionMutex) };
    auto const existing = GetLastError() == ERROR_ALREADY_EXISTS;
    if (!session) winrt::throw_last_error();
    if (existing) {
        auto const running = FindRunning(channel);
        if (running.pid) { EnumWindows(ActivateDiscord, running.pid); return 0; }
        throw winrt::hresult_error(E_FAIL, L"Quit the current Mica-managed Discord session before switching channels.");
    }
    if (auto const running = FindRunning(channel); running.pid) {
        EnumWindows(ActivateDiscord, running.pid);
        return Render(running.build, running.pid, running.build.native ? FindPhoenixLayout(running.build.image) : PhoenixLayout{});
    }
    if (auto const build = FindInstalled(channel)) return Render(*build);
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
