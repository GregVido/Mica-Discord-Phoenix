#include "Frost.h"

#include <algorithm>
#include <cmath>

namespace mica {
namespace {

struct Rgb {
    double r, g, b;
};

bool Valid(SceneRect rect)
{
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) && rect.width > 0 && rect.height > 0;
}

std::vector<double> Gaussian(double sigma)
{
    // A downsampled image normally needs much less than the editor's 40 px maximum.
    sigma = std::min(sigma, 64.0);
    auto const radius = static_cast<int>(std::ceil(3 * sigma));
    std::vector<double> kernel(2 * radius + 1);
    double sum = 0;
    for (int i = -radius; i <= radius; ++i) {
        auto const weight = std::exp(-0.5 * i * i / (sigma * sigma));
        kernel[i + radius] = weight;
        sum += weight;
    }
    for (auto& weight : kernel) weight /= sum;
    return kernel;
}

template <typename Read>
Rgb Sample(double position, uint32_t extent, std::span<double const> kernel, Read read)
{
    int const last = static_cast<int>(extent) - 1;
    auto const point = std::clamp(position - 0.5, 0.0, static_cast<double>(last));
    auto const base = static_cast<int>(point);
    auto const fraction = point - base;
    auto const count = static_cast<int>(kernel.size());
    // Blend the two neighboring kernels to interpolate blurred pixel centers
    // without computing or retaining a second image.
    Rgb result{};
    double previous = 0;
    for (int i = 0; i <= count; ++i) {
        auto const next = i < count ? kernel[i] : 0.0;
        auto const weight = next + fraction * (previous - next);
        auto const pixel = read(std::clamp(base + i - count / 2, 0, last));
        result.r += weight * pixel.r;
        result.g += weight * pixel.g;
        result.b += weight * pixel.b;
        previous = next;
    }
    return result;
}

uint32_t Pack(Rgb color)
{
    auto const byte = [](double value) { return static_cast<uint32_t>(std::clamp(std::lround(value), 0L, 255L)); };
    return (byte(color.r) << 16) | (byte(color.g) << 8) | byte(color.b);
}

}

FrostGrid FrostColors(std::span<uint8_t const> bgra, uint32_t width, uint32_t height,
                      SceneRect window, SceneRect card, uint32_t blur, uint32_t fallbackRgb, size_t maxCells)
{
    // ProfileBackdrop supplies mip 3 of at most 16,384 px per side and 40 MP.
    if (!blur || !maxCells || !width || !height || width > 2048 || height > 2048 ||
        width * height > 625000 || bgra.size() < 4 * width * height || !Valid(window) || !Valid(card)) return {};

    auto const budget = static_cast<uint32_t>(std::min<size_t>(maxCells, 4096));
    auto const pitch = std::max(10.0, std::sqrt(double(card.width) * card.height / budget));
    auto const cells = [pitch](double length) {
        return static_cast<uint32_t>(std::clamp(std::round(length / pitch), 1.0, 128.0));
    };
    FrostGrid grid;
    grid.cols = std::min(cells(card.width), budget);
    grid.rows = std::min(cells(card.height), budget);
    if (grid.cols * grid.rows > budget) {
        if (grid.cols > grid.rows) grid.cols = budget / grid.rows;
        else grid.rows = budget / grid.cols;
    }
    auto const stride = grid.cols + 1;
    grid.rgb.resize(stride * (grid.rows + 1));

    auto const sx = double(width) / window.width, sy = double(height) / window.height;
    auto const horizontal = Gaussian(blur * sx), vertical = Gaussian(blur * sy);
    auto const channel = [fallbackRgb](int shift) { return ((fallbackRgb >> shift) & 255) / 255.0; };
    Rgb const fallback{channel(16), channel(8), channel(0)};

    // Only the horizontal pass for one grid column is needed at a time.
    std::vector<Rgb> column(height);
    for (uint32_t x = 0; x <= grid.cols; ++x) {
        auto const u = (double(card.x) - window.x + double(x) * card.width / grid.cols) * sx;
        for (uint32_t row = 0; row < height; ++row) {
            column[row] = Sample(u, width, horizontal, [&](int ix) {
                auto const* p = bgra.data() + 4 * (row * width + ix);
                auto const missing = 255 - p[3];
                return Rgb{std::min(p[2], p[3]) + missing * fallback.r,
                           std::min(p[1], p[3]) + missing * fallback.g,
                           std::min(p[0], p[3]) + missing * fallback.b};
            });
        }
        for (uint32_t y = 0; y <= grid.rows; ++y) {
            auto const v = (double(card.y) - window.y + double(y) * card.height / grid.rows) * sy;
            auto const color = Sample(v, height, vertical, [&](int iy) { return column[iy]; });
            grid.rgb[y * stride + x] = Pack(color);
        }
    }
    return grid;
}

}
