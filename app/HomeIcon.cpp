#include "HomeIcon.h"

#include <objidl.h>
#include <gdiplus.h>
#include <shlwapi.h>
#include <winrt/base.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <optional>
#include <utility>

namespace mica {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

class Image {
public:
    explicit Image(std::span<uint8_t const> data)
    {
        static struct Runtime {
            ULONG_PTR token{};
            Runtime()
            {
                Gdiplus::GdiplusStartupInput input;
                input.SuppressExternalCodecs = TRUE;
                if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) {
                    throw winrt::hresult_error(E_FAIL, L"Windows could not start the image decoder.");
                }
            }
            ~Runtime() { Gdiplus::GdiplusShutdown(token); }
        } runtime;
        stream.attach(SHCreateMemStream(data.data(), static_cast<UINT>(data.size())));
        if (!stream) winrt::throw_hresult(E_OUTOFMEMORY);
        bitmap.reset(Gdiplus::Bitmap::FromStream(stream.get()));
        GUID format{};
        if (!bitmap || bitmap->GetLastStatus() != Gdiplus::Ok ||
            bitmap->GetRawFormat(&format) != Gdiplus::Ok ||
            (format != Gdiplus::ImageFormatPNG && format != Gdiplus::ImageFormatJPEG &&
             format != Gdiplus::ImageFormatGIF && format != Gdiplus::ImageFormatBMP)) {
            throw winrt::hresult_error(E_INVALIDARG, L"Choose a JPG, PNG, GIF or BMP image.");
        }
        auto const width = bitmap->GetWidth();
        auto const height = bitmap->GetHeight();
        if (!width || !height || width > 4096 || height > 4096 || uint64_t(width) * height > 8000000) {
            throw winrt::hresult_error(E_INVALIDARG, L"The image is too large to use as an icon.");
        }
        if (format != Gdiplus::ImageFormatGIF) return;
        auto const count = bitmap->GetFrameCount(&Gdiplus::FrameDimensionTime);
        if (!count || count > 480 || uint64_t(width) * height * count > 96000000) {
            throw winrt::hresult_error(E_INVALIDARG, L"Choose a shorter or smaller animated GIF.");
        }
        delays.resize(count, 100ms);
        auto const size = bitmap->GetPropertyItemSize(PropertyTagFrameDelay);
        if (size >= sizeof(Gdiplus::PropertyItem) && size <= 8192) {
            std::vector<uint64_t> buffer((size + 7) / 8);
            auto* property = reinterpret_cast<Gdiplus::PropertyItem*>(buffer.data());
            if (bitmap->GetPropertyItem(PropertyTagFrameDelay, size, property) == Gdiplus::Ok &&
                property->type == PropertyTagTypeLong && property->length / sizeof(UINT) >= count && property->value) {
                for (UINT i = 0; i < count; ++i) {
                    UINT value{};
                    std::memcpy(&value, static_cast<uint8_t const*>(property->value) + i * sizeof(value), sizeof(value));
                    delays[i] = std::chrono::milliseconds(std::clamp(value, 3u, 6000u) * 10);
                }
            }
        }
    }

    bool Advance(Clock::time_point now, bool animate)
    {
        if (!animate || delays.size() <= 1) return false;
        if (next == Clock::time_point{}) next = now + delays[index];
        if (now < next) return false;
        index = (index + 1) % static_cast<UINT>(delays.size());
        next = now + delays[index];
        if (bitmap->SelectActiveFrame(&Gdiplus::FrameDimensionTime, index) != Gdiplus::Ok)
            winrt::throw_hresult(E_FAIL);
        return true;
    }

    bool Animated() const { return delays.size() > 1; }
    Gdiplus::Bitmap& Bitmap() const { return *bitmap; }
private:
    winrt::com_ptr<IStream> stream;
    std::unique_ptr<Gdiplus::Bitmap> bitmap;
    std::vector<std::chrono::milliseconds> delays;
    UINT index{};
    Clock::time_point next{};
};

using HomePixels = std::array<uint32_t, HomeImageSide * HomeImageSide>;

bool ScaleHomeImage(Gdiplus::Bitmap& source, HomePixels& pixels)
{
    constexpr int side = static_cast<int>(HomeImageSide);
    auto const width = static_cast<float>(source.GetWidth());
    auto const height = static_cast<float>(source.GetHeight());
    auto const scale = side / std::max(width, height);
    Gdiplus::RectF target((side - width * scale) / 2, (side - height * scale) / 2,
                          width * scale, height * scale);
    {
        Gdiplus::Bitmap canvas(side, side, side * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(pixels.data()));
        Gdiplus::Graphics graphics(&canvas);
        graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        Gdiplus::ImageAttributes edges;
        edges.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
        if (graphics.DrawImage(&source, target, 0.f, 0.f, width, height, Gdiplus::UnitPixel, &edges) != Gdiplus::Ok)
            return false;
    }

    // Soften the four outer corners in premultiplied space. A GDI+ clip
    // would leave a staircase around the small tile.
    constexpr int radius = 6;
    for (int y = 0; y < radius; ++y) {
        for (int x = 0; x < radius; ++x) {
            float const dx = radius - x - .5f, dy = radius - y - .5f;
            float const coverage = std::clamp(radius + .5f - std::sqrt(dx * dx + dy * dy), 0.f, 1.f);
            if (coverage == 1) continue;
            for (int row : {y, side - 1 - y}) {
                for (int column : {x, side - 1 - x}) {
                    auto& pixel = pixels[row * side + column];
                    uint32_t result{};
                    for (int shift = 0; shift < 32; shift += 8)
                        result |= static_cast<uint32_t>(((pixel >> shift) & 255) * coverage + .5f) << shift;
                    pixel = result;
                }
            }
        }
    }
    return true;
}

}

bool ValidIconAsset(std::wstring_view id)
{
    return id.size() == HomeIconStyle{}.asset.size() && id.find_first_not_of(L"0123456789abcdef") == std::wstring_view::npos;
}

std::vector<uint8_t> ReadIconBytes(std::filesystem::path const& path)
{
    std::error_code error;
    auto const size = std::filesystem::file_size(path, error);
    if (error || !size || size > MaxIconBytes) {
        throw winrt::hresult_error(E_INVALIDARG, L"Choose an image file no larger than 2 MB.");
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    std::ifstream input(path, std::ios::binary);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw winrt::hresult_error(E_FAIL, L"The icon file could not be read.");
    }
    return bytes;
}

std::filesystem::path IconAssetPath(std::filesystem::path const& directory, HomeIconStyle const& icon)
{
    std::wstring const id(icon.asset.begin(), icon.asset.end());
    if (directory.empty() || !ValidIconAsset(id)) throw winrt::hresult_error(E_INVALIDARG, L"The icon attachment is missing.");
    return directory / (id + L".img");
}

HomeIconStyle StoreIcon(std::filesystem::path const& directory, std::span<uint8_t const> bytes)
{
    if (directory.empty() || bytes.empty() || bytes.size() > MaxIconBytes) {
        throw winrt::hresult_error(E_INVALIDARG, L"Choose an image file no larger than 2 MB.");
    }
    Image validated(bytes);
    GUID guid{};
    winrt::check_hresult(CoCreateGuid(&guid));
    wchar_t text[39]{};
    StringFromGUID2(guid, text, static_cast<int>(std::size(text)));
    std::wstring id(text);
    std::erase_if(id, [](wchar_t ch) { return ch == L'{' || ch == L'}' || ch == L'-'; });
    std::ranges::transform(id, id.begin(), [](wchar_t ch) {
        return ch >= L'A' && ch <= L'F' ? static_cast<wchar_t>(ch + L'a' - L'A') : ch;
    });
    if (!ValidIconAsset(id)) winrt::throw_hresult(E_FAIL);
    HomeIconStyle icon;
    icon.mode = HomeIconMode::Image;
    std::ranges::copy(id, icon.asset.begin());
    std::filesystem::create_directories(directory);
    auto const path = IconAssetPath(directory, icon);
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<char const*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    output.close();
    if (!output) {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        throw winrt::hresult_error(E_FAIL, L"The icon could not be saved in the theme library.");
    }
    return icon;
}

struct HomeImageFrames::State {
    std::filesystem::path assets, flame;
    HomeIconMode mode{HomeIconMode::Discord};
    std::array<wchar_t, 32> asset{};
    std::optional<Image> image;
    std::optional<HomePixels> pixels;
    Clock::time_point retryAt{};
};

HomeImageFrames::HomeImageFrames(std::filesystem::path assets, std::filesystem::path flame)
    : state(std::make_unique<State>())
{
    state->assets = std::move(assets);
    state->flame = std::move(flame);
}

HomeImageFrames::~HomeImageFrames() = default;

bool HomeImageFrames::Update(HomeIconStyle const& icon, Clock::time_point now, bool animate)
{
    bool const visible = state->pixels.has_value();
    if (icon.mode == HomeIconMode::Discord || (icon.mode == HomeIconMode::Flame && state->flame.empty())) {
        state->mode = HomeIconMode::Discord;
        state->asset = {};
        state->image.reset();
        state->pixels.reset();
        return visible;
    }
    // Every import gets a fresh asset ID. A palette change should neither
    // reload a file nor restart a playing GIF.
    if (icon.mode != state->mode || icon.asset != state->asset) {
        state->mode = icon.mode;
        state->asset = icon.asset;
        state->image.reset();
        state->pixels.reset();
        state->retryAt = {};
    }

    // Keep the last complete frame of this asset while the decoder recovers.
    // The regular update loop also retries missing files when animation is off.
    auto const retry = [&] {
        state->image.reset();
        state->retryAt = now + 5s;
        return visible && !state->pixels;
    };
    try {
        if (!state->image) {
            if (now < state->retryAt) return false;
            auto const path = icon.mode == HomeIconMode::Flame ? state->flame : IconAssetPath(state->assets, icon);
            state->image.emplace(ReadIconBytes(path));
            state->image->Advance(now, animate);
        } else if (!state->image->Advance(now, animate)) {
            return false;
        }
    } catch (winrt::hresult_error const&) { return retry(); }
    catch (std::exception const&) { return retry(); }

    HomePixels next{};
    if (!ScaleHomeImage(state->image->Bitmap(), next)) return retry();
    if (state->pixels && *state->pixels == next) return false;
    state->pixels = next;
    return true;
}

std::span<uint32_t const> HomeImageFrames::Pixels() const
{
    if (!state->pixels) return {};
    return *state->pixels;
}

bool HomeImageFrames::Animated() const
{
    return state->image && state->image->Animated();
}

}
