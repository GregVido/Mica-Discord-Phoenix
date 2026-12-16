#pragma once

#include "Profile.h"

#include <memory>
#include <span>

namespace mica {

inline constexpr size_t MaxBackgroundBytes = 16 * 1024 * 1024;
struct BackgroundPixels {
    uint32_t width{}, height{};
    std::vector<uint8_t> bgra;
};

class BackgroundFrames {
public:
    explicit BackgroundFrames(std::filesystem::path const& path);
    ~BackgroundFrames();
    BackgroundFrames(BackgroundFrames const&) = delete;
    BackgroundFrames& operator=(BackgroundFrames const&) = delete;

    BackgroundPixels const& Pixels() const;
    uint32_t DelayMs() const;
    bool Animated() const;
    void Advance();

private:
    struct State;
    std::unique_ptr<State> state;
};

bool HasBackground(BackgroundStyle const& style) noexcept;
std::vector<uint8_t> ReadBackgroundBytes(std::filesystem::path const& path);
std::filesystem::path BackgroundAssetPath(std::filesystem::path const& directory, BackgroundStyle const& style);
BackgroundStyle StoreBackground(std::filesystem::path const& directory, std::span<uint8_t const> bytes);

}
