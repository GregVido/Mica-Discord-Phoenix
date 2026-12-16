#pragma once

#include "PhoenixScene.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace mica {

struct FrostGrid {
    uint32_t cols{}, rows{};
    // Row-major RGB samples at every shared corner, (cols + 1) by (rows + 1).
    std::vector<uint32_t> rgb;
};

// The input is a tightly packed, downsampled PBGRA view of the entire window.
// Both rectangles and the Gaussian standard deviation use full window pixels.
FrostGrid FrostColors(std::span<uint8_t const> bgra, uint32_t width, uint32_t height,
                      SceneRect window, SceneRect card, uint32_t blur, uint32_t fallbackRgb, size_t maxCells);

}
