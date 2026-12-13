#include "Launcher.h"

#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winrt/base.h>

#include <algorithm>
#include <fstream>
#include <memory>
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

std::wstring Quoted(path const& value)
{
    return L"\"" + value.native() + L"\"";
}

path Python()
{
    auto const embedded = Executable().parent_path() / L"python" / L"python.exe";
    if (std::filesystem::is_regular_file(embedded)) return embedded;
    wchar_t file[32768]{};
    auto const length = SearchPathW(nullptr, L"python.exe", nullptr,
                                    static_cast<DWORD>(std::size(file)), file, nullptr);
    if (!length || length >= std::size(file) || path(file).parent_path().filename() == L"WindowsApps") {
        throw winrt::hresult_error(E_FAIL, L"Install Python 3.11 or later and add it to PATH.");
    }
    return file;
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

    auto const location = Executable().parent_path();
    auto const runner = location / L"launch_phoenix_mica.py";
    auto const data = AppData();
    auto const log = data / L"launch.log";
    auto const python = Python();
    if (!std::filesystem::is_regular_file(runner)) {
        throw winrt::hresult_error(E_FAIL, L"The renderer scripts are missing from the application folder.");
    }
    std::filesystem::create_directories(data);
    auto command = Quoted(python) + L" -X utf8 -u " + Quoted(runner) +
                   L" --launch --watch-profile --profile " + Quoted(data / L"profile.json");

    PROCESS_INFORMATION process{};
    {
        SECURITY_ATTRIBUTES inheritable{ sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
        auto const output = CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                        &inheritable, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (output == INVALID_HANDLE_VALUE) winrt::throw_last_error();
        winrt::handle outputHandle{ output };
        auto const input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                       &inheritable, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (input == INVALID_HANDLE_VALUE) winrt::throw_last_error();
        winrt::handle inputHandle{ input };
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = input;
        startup.hStdOutput = output;
        startup.hStdError = output;
        if (!CreateProcessW(python.c_str(), command.data(), nullptr, nullptr, TRUE,
                            CREATE_NO_WINDOW, nullptr, location.c_str(), &startup, &process)) {
            winrt::throw_last_error();
        }
    }
    winrt::handle child{ process.hProcess };
    winrt::handle thread{ process.hThread };
    if (WaitForSingleObject(child.get(), INFINITE) == WAIT_FAILED) winrt::throw_last_error();
    DWORD result{};
    if (!GetExitCodeProcess(child.get(), &result)) winrt::throw_last_error();
    if (result != 0) {
        auto const message = L"The renderer stopped. Log: " + log.native() + L"\n\n" + Tail(log);
        throw winrt::hresult_error(E_FAIL, message);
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
