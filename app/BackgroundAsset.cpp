#include "BackgroundAsset.h"
#include "HomeIcon.h"

#include <shlwapi.h>
#include <wincodec.h>
#include <winrt/base.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <fstream>

namespace mica {
namespace {

winrt::com_ptr<IWICBitmapDecoder> OpenDecoder(std::span<uint8_t const> bytes, CLSID const& id)
{
    winrt::com_ptr<IStream> stream;
    stream.attach(SHCreateMemStream(bytes.data(), static_cast<UINT>(bytes.size())));
    if (!stream) winrt::throw_hresult(E_OUTOFMEMORY);
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    winrt::check_hresult(CoCreateInstance(id, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(decoder.put())));
    if (FAILED(decoder->Initialize(stream.get(), WICDecodeMetadataCacheOnDemand))) {
        throw winrt::hresult_error(E_INVALIDARG, L"Windows could not open this background image.");
    }
    return decoder;
}

// Keep the temporary conversion buffer small, including when validating
// an entire animation at import time.
template<typename Consume>
void ReadRows(IWICBitmapSource& source, UINT width, UINT height, std::vector<uint8_t>& pixels, Consume consume)
{
    auto const stride = width * 4;
    auto const rows = std::min(height, 64u);
    pixels.resize(stride * rows);
    for (UINT y = 0; y < height; y += rows) {
        auto const count = std::min(rows, height - y);
        WICRect region{0, static_cast<INT>(y), static_cast<INT>(width), static_cast<INT>(count)};
        if (FAILED(source.CopyPixels(&region, stride, count * stride, pixels.data()))) {
            throw winrt::hresult_error(E_INVALIDARG, L"The background image is damaged or incomplete.");
        }
        for (UINT row = 0; row < count; ++row) consume(y + row, pixels.data() + row * stride);
    }
}

[[noreturn]] void DamagedGif()
{
    throw winrt::hresult_error(E_INVALIDARG, L"The GIF background is damaged or incomplete.");
}

struct GifFrame {
    UINT left{}, top{}, width{}, height{};
    uint32_t delay{100};
    uint8_t disposal{};
    bool transparent{};
};

struct Gif {
    UINT width{}, height{};
    std::array<uint8_t, 4> background{};
    std::vector<GifFrame> frames;
    size_t index{};
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    std::vector<uint8_t> scratch, previous;

    explicit Gif(std::span<uint8_t const> bytes)
    {
        Inspect(bytes);
        decoder = OpenDecoder(bytes, CLSID_WICGifDecoder);
        UINT count{};
        if (FAILED(decoder->GetFrameCount(&count)) || count != frames.size()) DamagedGif();
    }

    // Bound the logical canvas, frame count and work per loop before WIC
    // sees the stream. Retain only the placement and timing of each patch.
    void Inspect(std::span<uint8_t const> bytes)
    {
        auto const take = [&](size_t n) {
            if (n > bytes.size()) DamagedGif();
            auto const block = bytes.first(n);
            bytes = bytes.subspan(n);
            return block;
        };
        auto const word = [](std::span<uint8_t const> block, size_t i) -> UINT {
            return block[i] | (UINT(block[i + 1]) << 8);
        };
        auto const palette = [&](uint8_t flags) {
            return take(flags & 0x80 ? (6u << (flags & 7)) : 0u);
        };
        auto const blocks = [&] {
            while (auto n = take(1)[0]) take(n);
        };
        auto const screen = take(13);
        width = word(screen, 6);
        height = word(screen, 8);
        if (!width || !height) DamagedGif();
        if (width > 8192 || height > 8192 || uint64_t(width) * height > 9000000) {
            throw winrt::hresult_error(E_INVALIDARG, L"Choose a GIF up to 9 megapixels and 8,192 pixels per side.");
        }
        auto const global = palette(screen[10]);
        auto const color = 3u * screen[11];
        if (color + 2 < global.size()) background = {global[color + 2], global[color + 1], global[color], 255};
        uint64_t work{};
        GifFrame frame;
        for (;;) {
            auto const record = take(1)[0];
            if (record == 0x3B) {
                if (frames.empty()) DamagedGif();
                return;
            }
            if (record == 0x21) {
                if (take(1)[0] == 0xF9) {
                    auto const control = take(6);
                    if (control[0] != 4 || control[5] != 0) DamagedGif();
                    frame.disposal = static_cast<uint8_t>((control[1] >> 2) & 7);
                    if (frame.disposal > 3) DamagedGif();
                    frame.transparent = (control[1] & 1) != 0;
                    auto const delay = word(control, 2);
                    frame.delay = delay ? std::max(delay * 10u, 20u) : 100u;
                } else {
                    blocks(); // Comments and application extensions, including finite loop counts.
                }
                continue;
            }
            if (record != 0x2C) DamagedGif();
            auto const image = take(9);
            frame.left = word(image, 0);
            frame.top = word(image, 2);
            frame.width = word(image, 4);
            frame.height = word(image, 6);
            if (!frame.width || !frame.height || frame.left + frame.width > width ||
                frame.top + frame.height > height) DamagedGif();
            work += uint64_t(frame.width) * frame.height;
            if (frames.size() >= 1024 || work > 512000000) {
                throw winrt::hresult_error(E_INVALIDARG, L"Choose a shorter or smaller animated GIF background.");
            }
            if (palette(image[8]).empty() && global.empty()) DamagedGif();
            auto const codeSize = take(1)[0];
            if (codeSize < 2 || codeSize > 8 || bytes.empty() || !bytes.front()) DamagedGif();
            blocks();
            frames.push_back(frame);
            frame = {};
        }
    }

    void Clear(BackgroundPixels& pixels, GifFrame const& area) const
    {
        // Transparent GIFs expose the backdrop. Opaque GIFs can specify a
        // logical background color from their global palette.
        auto const color = area.transparent ? std::array<uint8_t, 4>{} : background;
        for (UINT y = 0; y < area.height; ++y) {
            auto row = pixels.bgra.data() + ((area.top + y) * width + area.left) * 4;
            if (!color[3]) std::memset(row, 0, area.width * 4);
            else for (UINT x = 0; x < area.width; ++x) std::memcpy(row + x * 4, color.data(), 4);
        }
    }

    void Snapshot(BackgroundPixels& pixels, GifFrame const& area, bool restore)
    {
        auto const stride = area.width * 4;
        if (!restore) previous.resize(stride * area.height);
        else if (previous.size() != stride * area.height) DamagedGif();
        for (UINT y = 0; y < area.height; ++y) {
            auto row = pixels.bgra.data() + ((area.top + y) * width + area.left) * 4;
            auto saved = previous.data() + y * stride;
            if (restore) std::memcpy(row, saved, stride);
            else std::memcpy(saved, row, stride);
        }
    }

    void Decode(size_t next, BackgroundPixels* pixels)
    {
        auto const& area = frames[next];
        winrt::com_ptr<IWICBitmapFrameDecode> frame;
        UINT w{}, h{};
        if (FAILED(decoder->GetFrame(static_cast<UINT>(next), frame.put())) || FAILED(frame->GetSize(&w, &h)) ||
            w != area.width || h != area.height) DamagedGif();
        winrt::com_ptr<IWICBitmapSource> source;
        winrt::check_hresult(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA, frame.get(), source.put()));

        if (pixels) {
            if (!next) {
                pixels->width = width;
                pixels->height = height;
                pixels->bgra.resize(width * height * 4);
                GifFrame canvas{0, 0, width, height};
                canvas.transparent = area.transparent;
                Clear(*pixels, canvas);
            } else {
                auto const& last = frames[index];
                if (last.disposal == 2) Clear(*pixels, last);
                if (last.disposal == 3) Snapshot(*pixels, last, true);
            }
            if (area.disposal == 3 && next + 1 < frames.size()) Snapshot(*pixels, area, false);
        }
        index = next; // The disposal snapshot already belongs to this frame.
        ReadRows(*source.get(), w, h, scratch, [&](UINT y, uint8_t const* row) {
            if (!pixels) return;
            auto dst = pixels->bgra.data() + ((area.top + y) * width + area.left) * 4;
            if (!area.transparent) std::memcpy(dst, row, w * 4);
            else for (UINT x = 0; x < w * 4; x += 4) {
                // GIF alpha is binary. Transparent pixels retain the prior canvas.
                if (row[x + 3]) std::memcpy(dst + x, row + x, 4);
            }
        });
    }
};

std::unique_ptr<Gif> DecodeBackground(std::span<uint8_t const> bytes, BackgroundPixels* output)
{
    // Choose a built-in decoder from the file signature, including for
    // pictures embedded in a theme with no original filename.
    CLSID decoderId{};
    if (bytes.size() >= 8 && !std::memcmp(bytes.data(), "\x89PNG\r\n\x1a\n", 8)) {
        decoderId = CLSID_WICPngDecoder;
    } else if (bytes.size() >= 3 && !std::memcmp(bytes.data(), "\xff\xd8\xff", 3)) {
        decoderId = CLSID_WICJpegDecoder;
    } else if (bytes.size() >= 14 && bytes[0] == 'B' && bytes[1] == 'M') {
        decoderId = CLSID_WICBmpDecoder;
        uint32_t length{};
        std::memcpy(&length, bytes.data() + 2, sizeof(length));
        if (length > bytes.size()) throw winrt::hresult_error(E_INVALIDARG, L"The BMP file is incomplete.");
    } else if (bytes.size() >= 6 && (!std::memcmp(bytes.data(), "GIF87a", 6) || !std::memcmp(bytes.data(), "GIF89a", 6))) {
        auto gif = std::make_unique<Gif>(bytes);
        if (output) {
            gif->Decode(0, output);
            if (gif->frames.size() > 1) return gif;
        } else {
            for (size_t i = 0; i < gif->frames.size(); ++i) gif->Decode(i, nullptr);
        }
        return {};
    } else {
        throw winrt::hresult_error(E_INVALIDARG, L"Choose a JPG, PNG, GIF or BMP background.");
    }

    auto decoder = OpenDecoder(bytes, decoderId);
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    UINT width{}, height{};
    if (FAILED(decoder->GetFrame(0, frame.put())) || FAILED(frame->GetSize(&width, &height))) {
        throw winrt::hresult_error(E_INVALIDARG, L"Windows could not open this background image.");
    }
    if (!width || !height || width > 16384 || height > 16384 || uint64_t(width) * height > 40000000) {
        throw winrt::hresult_error(E_INVALIDARG, L"Choose a background up to 40 megapixels and 16,384 pixels per side.");
    }

    winrt::com_ptr<IWICBitmapSource> source;
    winrt::check_hresult(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA, frame.get(), source.put()));
    auto const stride = width * 4;
    if (output) {
        output->width = width;
        output->height = height;
        output->bgra.resize(stride * height);
        winrt::check_hresult(source->CopyPixels(nullptr, stride, stride * height, output->bgra.data()));
        return {};
    }

    // Validate every row before importing, without retaining a full-size bitmap.
    std::vector<uint8_t> pixels;
    ReadRows(*source.get(), width, height, pixels, [](UINT, uint8_t const*) {});
    return {};
}

}

struct BackgroundFrames::State {
    BackgroundPixels pixels;
    std::unique_ptr<Gif> animation;
};

BackgroundFrames::BackgroundFrames(std::filesystem::path const& path) : state(std::make_unique<State>())
{
    state->animation = DecodeBackground(ReadBackgroundBytes(path), &state->pixels);
}

BackgroundFrames::~BackgroundFrames() = default;

BackgroundPixels const& BackgroundFrames::Pixels() const { return state->pixels; }
bool BackgroundFrames::Animated() const { return state->animation != nullptr; }

uint32_t BackgroundFrames::DelayMs() const
{
    auto const& gif = state->animation;
    return gif ? gif->frames[gif->index].delay : 0;
}

void BackgroundFrames::Advance()
{
    auto& gif = state->animation;
    if (gif) gif->Decode((gif->index + 1) % gif->frames.size(), &state->pixels);
}

bool HasBackground(BackgroundStyle const& style) noexcept
{
    return ValidIconAsset({style.asset.data(), style.asset.size()});
}

std::vector<uint8_t> ReadBackgroundBytes(std::filesystem::path const& path)
{
    std::error_code error;
    auto const size = std::filesystem::file_size(path, error);
    if (error || !size || size > MaxBackgroundBytes) {
        throw winrt::hresult_error(E_INVALIDARG, L"Choose an available background image no larger than 16 MB.");
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    std::ifstream input(path, std::ios::binary);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw winrt::hresult_error(E_FAIL, L"The background image could not be read.");
    }
    return bytes;
}

std::filesystem::path BackgroundAssetPath(std::filesystem::path const& directory, BackgroundStyle const& style)
{
    if (directory.empty() || !HasBackground(style)) {
        throw winrt::hresult_error(E_INVALIDARG, L"The background image is missing.");
    }
    return directory / (std::wstring(style.asset.begin(), style.asset.end()) + L".img");
}

BackgroundStyle StoreBackground(std::filesystem::path const& directory, std::span<uint8_t const> bytes)
{
    if (directory.empty() || bytes.empty() || bytes.size() > MaxBackgroundBytes) {
        throw winrt::hresult_error(E_INVALIDARG, L"Choose a background image no larger than 16 MB.");
    }
    DecodeBackground(bytes, nullptr);
    BackgroundStyle style;
    GUID id{};
    winrt::check_hresult(CoCreateGuid(&id));
    constexpr auto hex = L"0123456789abcdef";
    auto next = style.asset.begin();
    for (auto byte : std::bit_cast<std::array<uint8_t, 16>>(id)) {
        *next++ = hex[byte >> 4];
        *next++ = hex[byte & 15];
    }
    std::filesystem::create_directories(directory);
    auto const path = BackgroundAssetPath(directory, style);
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<char const*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    output.close();
    if (!output) {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        throw winrt::hresult_error(E_FAIL, L"The background image could not be saved in the theme library.");
    }
    return style;
}

}
