#pragma once

#include "Profile.h"

#include <windows.h>
#include <span>

namespace mica {

inline constexpr size_t MaxIconBytes = 2 * 1024 * 1024;
bool ValidIconAsset(std::wstring_view id);
std::vector<uint8_t> ReadIconBytes(std::filesystem::path const& path);
std::filesystem::path IconAssetPath(std::filesystem::path const& directory, HomeIconStyle const& icon);
HomeIconStyle StoreIcon(std::filesystem::path const& directory, std::span<uint8_t const> bytes);

class HomeIconOverlay {
public:
    HomeIconOverlay(std::filesystem::path assets, std::filesystem::path flame);
    ~HomeIconOverlay();
    void Update(HWND owner, HomeIconStyle const& icon, uint32_t background);
private:
    struct State;
    std::unique_ptr<State> state;
};

}
