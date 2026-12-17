#pragma once

#include "Profile.h"
#include <winrt/Microsoft.UI.Composition.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.UI.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mica::ui {

inline winrt::Microsoft::UI::Xaml::Media::Brush FillBrush(
    PaletteEntry const& style, double width, double height, bool showOpacity)
{
    using namespace winrt::Microsoft::UI::Xaml::Media;
    auto const opacity = showOpacity ? (std::min)(style.opacity, 100u) : 100u;
    auto const color = [alpha = static_cast<uint8_t>((opacity * 255 + 50) / 100)](uint32_t rgb) {
        return winrt::Windows::UI::Color{
            alpha, static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb)};
    };
    auto const addStops = [&](auto const& stops) {
        GradientStop first, last;
        first.Color(color(style.rgb));
        first.Offset(0);
        last.Color(color(style.rgbB));
        last.Offset(1);
        stops.Append(first);
        stops.Append(last);
    };

    if (style.mode == FillMode::Linear) {
        // Project the rectangle onto the CSS direction so the two extreme corners
        // reach A and B even when the preview is much wider than it is tall.
        double const radians = (style.angle % 360) * std::numbers::pi / 180;
        double const dx = std::sin(radians), dy = -std::cos(radians);
        double const cx = (std::max)(1.0, width) * 0.5, cy = (std::max)(1.0, height) * 0.5;
        double const span = cx * std::abs(dx) + cy * std::abs(dy);
        LinearGradientBrush brush;
        brush.MappingMode(BrushMappingMode::Absolute);
        brush.StartPoint({static_cast<float>(cx - span * dx), static_cast<float>(cy - span * dy)});
        brush.EndPoint({static_cast<float>(cx + span * dx), static_cast<float>(cy + span * dy)});
        brush.ColorInterpolationMode(ColorInterpolationMode::SRgbLinearInterpolation);
        addStops(brush.GradientStops());
        return brush;
    }
    if (style.mode == FillMode::Radial) {
        RadialGradientBrush brush;
        brush.MappingMode(BrushMappingMode::RelativeToBoundingBox);
        brush.Center({0.5f, 0.5f});
        brush.GradientOrigin({0.5f, 0.5f});
        brush.RadiusX(0.5);
        brush.RadiusY(0.5);
        brush.InterpolationSpace(winrt::Microsoft::UI::Composition::CompositionColorSpace::Rgb);
        addStops(brush.GradientStops());
        return brush;
    }
    return SolidColorBrush(color(style.rgb));
}

inline winrt::Microsoft::UI::Xaml::Media::Brush CheckerBrush(int width, int height)
{
    using namespace winrt::Microsoft::UI::Xaml::Media;
    width = std::clamp(width, 1, 4096);
    height = std::clamp(height, 1, 4096);
    Imaging::WriteableBitmap bitmap(width, height);
    auto const buffer = bitmap.PixelBuffer();
    auto* pixel = reinterpret_cast<uint32_t*>(buffer.data());
    constexpr int tile = 8;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            *pixel++ = ((x / tile + y / tile) & 1) ? 0xFF2B2530u : 0xFF19161Fu;
        }
    }
    bitmap.Invalidate();
    ImageBrush brush;
    brush.ImageSource(bitmap);
    brush.Stretch(Stretch::Fill);
    return brush;
}

} // namespace mica::ui
