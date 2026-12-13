#pragma once

#include <filesystem>

namespace mica {

std::filesystem::path AppData();
std::filesystem::path Executable();
void Launch();
int RunDiscord();
void CreateShortcuts();
bool StartAtSignIn();
void SetStartAtSignIn(bool enabled);
bool UsesDiscordShortcut();
void RedirectDiscordShortcut(bool enabled);

}
