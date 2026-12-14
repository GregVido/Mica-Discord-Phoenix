#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <array>
#include <vector>

namespace mica {

enum class DiscordChannel { Stable, Canary, Ptb, Development };
inline constexpr std::array DiscordChannels{DiscordChannel::Stable, DiscordChannel::Canary,
                                             DiscordChannel::Ptb, DiscordChannel::Development};

std::wstring_view ChannelLabel(DiscordChannel channel);
enum class ClientState { Closed, Open, Applying, Active, WindowOnly, Electron };
struct DiscordClient {
    DiscordChannel channel;
    std::filesystem::path launcher;
    std::wstring build;
    bool configured;
    ClientState state;
    bool visible;
    bool operator==(DiscordClient const&) const = default;
};

std::vector<DiscordClient> ScanClients();
void OpenDiscord(DiscordChannel channel);
void ConfigureDiscord(DiscordChannel channel, bool enable);
DiscordChannel SelectedChannel();
bool DirectLaunchEnabled();
void SetDirectLaunch(bool enabled);
void EnsureDiscordMonitor();
int WatchDiscord();

std::filesystem::path AppData();
std::filesystem::path Executable();
void Launch();
int RunDiscord();
bool SessionActive();
void OpenDataFolder();
void OpenFile(std::filesystem::path const& file, wchar_t const* arguments = nullptr);
void CreateShortcuts();
bool StartAtSignIn();
void SetStartAtSignIn(bool enabled);
bool UsesDiscordShortcut();
void RedirectDiscordShortcut(bool enabled);
void RefreshShortcuts();
void RemoveShortcuts();

}
