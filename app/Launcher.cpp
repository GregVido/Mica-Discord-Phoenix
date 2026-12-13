#include "Launcher.h"
#include "PhoenixRenderer.h"

#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winrt/base.h>

#include <algorithm>
#include <fstream>
#include <memory>
#include <regex>
#include <string>

namespace mica {
namespace {

using std::filesystem::path;
constexpr auto Title = L"Mica Discord Phoenix";
constexpr auto LaunchArgument = L"--discord";
constexpr auto SessionMutex = L"Local\\MicaDiscordPhoenix.Launcher";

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

path DiscordRoot()
{
    return KnownFolder(FOLDERID_LocalAppData) / L"Discord";
}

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

void SaveLink(path const& file)
{
    auto link = NewLink();
    auto exe = Executable();
    winrt::check_hresult(link->SetPath(exe.c_str()));
    winrt::check_hresult(link->SetWorkingDirectory(exe.parent_path().c_str()));
    winrt::check_hresult(link->SetArguments(LaunchArgument));
    winrt::check_hresult(link->SetDescription(L"Open Discord Phoenix with the saved backdrop and colors"));
    winrt::check_hresult(link.as<IPersistFile>()->Save(file.c_str(), TRUE));
}

path FindInstalledPhoenix()
{
    auto const root = DiscordRoot();
    static const std::wregex pattern(L"^phoenix-([0-9]{1,9})\\.([0-9]{1,9})\\.([0-9]{1,9})$");
    std::array<unsigned long, 3> newest{};
    path match;
    if (std::filesystem::is_directory(root)) {
        for (auto const& folder : std::filesystem::directory_iterator(root)) {
            auto const name = folder.path().filename().native();
            std::wsmatch version;
            if (!std::regex_match(name, version, pattern)) continue;
            auto const parts = std::array{std::stoul(version[1]), std::stoul(version[2]), std::stoul(version[3])};
            auto const executable = folder.path() / L"Discord.exe";
            if ((match.empty() || parts > newest) && std::filesystem::is_regular_file(executable)) {
                newest = parts;
                match = executable;
            }
        }
    }
    if (match.empty()) throw winrt::hresult_error(E_FAIL, L"No native Phoenix installation was found. Enable Discord Phoenix and open it once.");
    return match;
}

bool IsDiscordPhoenix(DWORD pid)
{
    winrt::handle process{ OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) };
    if (!process) return false;
    wchar_t name[32768]{};
    auto size = static_cast<DWORD>(std::size(name));
    if (!QueryFullProcessImageNameW(process.get(), 0, name, &size)) return false;
    path const image(name);
    return CompareStringOrdinal(image.filename().c_str(), -1, L"Discord.exe", -1, TRUE) == CSTR_EQUAL &&
           image.parent_path().filename().native().starts_with(L"phoenix-") &&
           SamePath(image.parent_path().parent_path(), DiscordRoot());
}

bool PhoenixRunning()
{
    auto const snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) winrt::throw_last_error();
    winrt::handle processes{ snapshot };
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (bool valid = Process32FirstW(processes.get(), &entry); valid;
         valid = Process32NextW(processes.get(), &entry)) {
        if (CompareStringOrdinal(entry.szExeFile, -1, L"Discord.exe", -1, TRUE) == CSTR_EQUAL &&
            IsDiscordPhoenix(entry.th32ProcessID)) return true;
    }
    return false;
}

BOOL CALLBACK ActivatePhoenix(HWND window, LPARAM)
{
    DWORD pid{};
    GetWindowThreadProcessId(window, &pid);
    if (!IsWindowVisible(window) || !IsDiscordPhoenix(pid)) return TRUE;
    if (IsIconic(window)) ShowWindow(window, SW_RESTORE);
    SetForegroundWindow(window);
    return FALSE;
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
    if (!SessionActive()) return L"Discord will load this profile when opened from a Mica shortcut.";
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
    winrt::handle running{ CreateMutexW(nullptr, FALSE, SessionMutex) };
    auto const existing = GetLastError() == ERROR_ALREADY_EXISTS;
    if (!running) winrt::throw_last_error();
    if (existing) {
        EnumWindows(ActivatePhoenix, 0);
        return 0;
    }
    if (PhoenixRunning()) {
        throw winrt::hresult_error(E_FAIL, L"Discord Phoenix is already running. Quit it from the notification area, then open it with your Mica shortcut.");
    }

    auto const data = AppData();
    auto const log = data / L"launch.log";
    std::filesystem::create_directories(data);
    std::ofstream output(log, std::ios::binary | std::ios::trunc);
    if (!output) throw winrt::hresult_error(E_FAIL, L"The renderer log could not be opened.");
    auto const status = [&](std::wstring_view message) { output << winrt::to_string(message) << std::endl; };
    try {
        auto const executable = FindInstalledPhoenix();
        status(L"Checking rendering compatibility for " + executable.parent_path().filename().native() + L"…");
        auto const initial = LoadProfile(data / L"profile.json");
        LiveProfile live(initial);
        RunPhoenix(executable, initial, live, status);
    } catch (winrt::hresult_error const& error) {
        status(error.message());
        throw;
    } catch (std::exception const& error) {
        status(winrt::to_hstring(error.what()));
        throw;
    }
    return 0;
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
        auto const root = DiscordRoot();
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
