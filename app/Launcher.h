#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <array>

namespace mica {

enum class DiscordChannel { Stable, Canary, Ptb, Development };
inline constexpr std::array DiscordChannels{DiscordChannel::Stable, DiscordChannel::Canary,
                                             DiscordChannel::Ptb, DiscordChannel::Development};

std::wstring_view ChannelLabel(DiscordChannel channel);
std::wstring ChannelAvailability(DiscordChannel channel);
DiscordChannel SelectedChannel();
void SelectChannel(DiscordChannel channel);
bool DirectLaunchEnabled();
void SetDirectLaunch(bool enabled);
int WatchDiscord();

std::filesystem::path AppData();
std::filesystem::path Executable();
void Launch();
int RunDiscord();
bool SessionActive();
std::wstring SessionStatus();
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
