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

void DecodeBackground(std::span<uint8_t const> bytes, BackgroundPixels* output)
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
    } else {
        throw winrt::hresult_error(E_INVALIDARG, L"Choose a JPG, PNG or BMP background.");
    }

    winrt::com_ptr<IStream> stream;
    stream.attach(SHCreateMemStream(bytes.data(), static_cast<UINT>(bytes.size())));
    if (!stream) winrt::throw_hresult(E_OUTOFMEMORY);
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    winrt::check_hresult(CoCreateInstance(decoderId, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(decoder.put())));
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    UINT width{}, height{};
    if (FAILED(decoder->Initialize(stream.get(), WICDecodeMetadataCacheOnDemand)) ||
        FAILED(decoder->GetFrame(0, frame.put())) || FAILED(frame->GetSize(&width, &height))) {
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
        return;
    }

    // Validate every row before importing, without retaining a full-size bitmap.
    auto const rows = std::min(height, 64u);
    std::vector<uint8_t> pixels(stride * rows);
    for (UINT y = 0; y < height; y += rows) {
        WICRect region{0, static_cast<INT>(y), static_cast<INT>(width), static_cast<INT>(std::min(rows, height - y))};
        if (FAILED(source->CopyPixels(&region, stride, static_cast<UINT>(pixels.size()), pixels.data()))) {
            throw winrt::hresult_error(E_INVALIDARG, L"The background image is damaged or incomplete.");
        }
    }
}

}

BackgroundPixels LoadBackgroundPixels(std::filesystem::path const& path)
{
    BackgroundPixels result;
    DecodeBackground(ReadBackgroundBytes(path), &result);
    return result;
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
