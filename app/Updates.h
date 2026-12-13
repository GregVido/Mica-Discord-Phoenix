#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace mica {

struct Update {
    std::wstring tag;
    std::wstring digest;
    uint32_t size;
};

std::optional<Update> CheckForUpdate();
std::filesystem::path DownloadUpdate(Update const& update);

}
