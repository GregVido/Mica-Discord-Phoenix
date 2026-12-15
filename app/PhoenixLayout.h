#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

namespace mica {

struct PhoenixLayout {
    uint32_t timestamp{};
    uint32_t imageSize{};
    uint32_t windowEntry{};
    uint32_t withoutFrameHost{};
    uint32_t draw{};
    uint32_t prepare{};
    uint32_t restore{};
    uint32_t rendererWindowOffset{};
    uint32_t sceneQuadsOffset{};
    uint32_t frameHostOffset{};
    bool HasPalette() const { return draw && prepare && restore && rendererWindowOffset && sceneQuadsOffset; }
};

size_t FindUniquePattern(std::span<const uint8_t> bytes, std::string_view pattern);
PhoenixLayout FindPhoenixLayout(std::filesystem::path const& path);

}
