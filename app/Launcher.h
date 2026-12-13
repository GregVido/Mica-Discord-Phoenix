#pragma once

#include <filesystem>
#include <string>

namespace mica {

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
