#include "HomeIcon.h"

#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shlwapi.h>
#include <uiautomation.h>
#include <winrt/base.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <fstream>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace mica {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr auto OverlayClass = L"MicaDiscordPhoenix.HomeIcon";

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
        return bitmap->SelectActiveFrame(&Gdiplus::FrameDimensionTime, index) == Gdiplus::Ok;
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

struct Request {
    HWND owner{};
    HomeIconStyle icon;
    uint32_t background{};
    bool operator==(Request const&) const = default;
};

struct ClientGeometry {
    RECT bounds{};
    UINT dpi{};

    bool operator==(ClientGeometry const& other) const
    {
        return dpi == other.dpi && EqualRect(&bounds, &other.bounds);
    }
};

std::optional<ClientGeometry> GetClientGeometry(HWND owner)
{
    RECT box{};
    POINT origin{};
    if (!GetClientRect(owner, &box) || !ClientToScreen(owner, &origin)) return {};
    OffsetRect(&box, origin.x, origin.y);
    return ClientGeometry{box, GetDpiForWindow(owner)};
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

HWND CreateOverlay(HWND owner)
{
    auto const module = GetModuleHandleW(nullptr);
    WNDCLASSW type{};
    type.lpfnWndProc = WindowProc;
    type.hInstance = module;
    type.lpszClassName = OverlayClass;
    if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return nullptr;
    return CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                           OverlayClass, nullptr, WS_POPUP, 0, 0, 0, 0, owner, nullptr, module, nullptr);
}

struct HomeButton {
    RECT row, image;
};

std::optional<HomeButton> FindHomeButton(IUIAutomation& automation, HWND owner, ClientGeometry const& client)
{
    winrt::com_ptr<IUIAutomationElement> root, home;
    if (FAILED(automation.ElementFromHandle(owner, root.put())) || !root) return {};
    VARIANT id{};
    id.vt = VT_BSTR;
    id.bstrVal = SysAllocString(L"rail-home");
    if (!id.bstrVal) return {};
    winrt::com_ptr<IUIAutomationCondition> match;
    auto const result = automation.CreatePropertyCondition(UIA_AutomationIdPropertyId, id, match.put());
    VariantClear(&id);
    if (FAILED(result) || !match || FAILED(root->FindFirst(TreeScope_Descendants, match.get(), home.put())) || !home) return {};
    BOOL offscreen{};
    CONTROLTYPEID type{};
    RECT bounds{};
    if (FAILED(home->get_CurrentIsOffscreen(&offscreen)) || offscreen ||
        FAILED(home->get_CurrentControlType(&type)) || type != UIA_TreeItemControlTypeId ||
        FAILED(home->get_CurrentBoundingRectangle(&bounds))) return {};
    auto const height = bounds.bottom - bounds.top;
    auto const width = bounds.right - bounds.left;
    if (height < 16 || height > 220 || width < height || width > height * 3) return {};
    if (bounds.left < client.bounds.left || bounds.right > client.bounds.right ||
        bounds.top < client.bounds.top || bounds.bottom > client.bounds.bottom) return {};
    auto const inset = (width - height) / 2;
    POINT const center{bounds.left + width / 2, bounds.top + height / 2};
    // In-window menus and sheets can cover this row without changing its accessible bounds.
    winrt::com_ptr<IUIAutomationElement> hit;
    BOOL matches{};
    if (FAILED(automation.ElementFromPoint(center, hit.put())) || !hit ||
        FAILED(automation.CompareElements(hit.get(), home.get(), &matches)) || !matches) return {};
    return HomeButton{bounds, {bounds.left + inset, bounds.top, bounds.left + inset + height, bounds.bottom}};
}

bool Available(HWND owner)
{
    DWORD cloaked{};
    DwmGetWindowAttribute(owner, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    return IsWindowVisible(owner) && !IsIconic(owner) && !cloaked;
}

bool NativeInteraction(HWND owner, ClientGeometry const& geometry, std::optional<HomeButton> const& home)
{
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    auto const thread = GetWindowThreadProcessId(owner, nullptr);
    if (thread && GetGUIThreadInfo(thread, &info) &&
        (info.flags & (GUI_INMOVESIZE | GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE))) return true;

    auto const mouseDown = (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000;
    if (!mouseDown) return false;
    POINT cursor{};
    if (!GetCursorPos(&cursor) || GetAncestor(WindowFromPoint(cursor), GA_ROOT) != owner) return false;
    auto rail = geometry.bounds;
    rail.right = home ? home->row.right : rail.left + MulDiv(72, geometry.dpi, 96);
    if (home) rail.top = home->row.top;
    return PtInRect(&rail, cursor);
}

// UI Automation can wait on Phoenix's UI thread. Keep that work off the thread that hides the image.
class HomeButtonProbe {
public:
    struct Scan {
        HWND owner;
        ClientGeometry client;
        uint64_t revision;
    };

    struct Result {
        uint64_t revision;
        std::optional<HomeButton> home;
        Clock::time_point checked;
    };

    HomeButtonProbe() : worker([this](std::stop_token stop) {
        try { Run(stop); }
        catch (winrt::hresult_error const&) { }
        catch (std::exception const&) { }
    }) {}

    void Submit(Scan scan)
    {
        std::scoped_lock lock(mutex);
        pending = scan;
        wake.notify_one();
    }

    std::optional<Result> Take()
    {
        std::scoped_lock lock(mutex);
        return std::exchange(result, std::nullopt);
    }

private:
    void Run(std::stop_token stop)
    {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        winrt::init_apartment();
        struct Apartment {
            ~Apartment() { winrt::uninit_apartment(); }
        } apartment;
        auto automation = winrt::create_instance<IUIAutomation>(CLSID_CUIAutomation8, CLSCTX_INPROC_SERVER);
        if (auto timed = automation.try_as<IUIAutomation2>()) {
            timed->put_ConnectionTimeout(150);
            timed->put_TransactionTimeout(175);
        }

        for (;;) {
            std::optional<Scan> scan;
            {
                std::unique_lock lock(mutex);
                if (!wake.wait(lock, stop, [this] { return pending.has_value(); }) || stop.stop_requested()) return;
                scan = std::exchange(pending, std::nullopt);
            }
            auto const button = GetClientGeometry(scan->owner) == scan->client ?
                                FindHomeButton(*automation, scan->owner, scan->client) : std::nullopt;
            auto const stillCurrent = GetClientGeometry(scan->owner) == scan->client;
            std::scoped_lock lock(mutex);
            result = Result{scan->revision, stillCurrent ? button : std::nullopt, Clock::now()};
        }
    }

    std::mutex mutex;
    std::condition_variable_any wake;
    std::optional<Scan> pending;
    std::optional<Result> result;
    std::jthread worker;
};

bool Uncovered(HWND owner, HWND overlay, RECT box)
{
    auto const offset = (box.right - box.left) / 4;
    for (auto point : {POINT{box.left + offset, box.top + offset},
                       POINT{box.right - offset, box.top + offset},
                       POINT{box.left + offset, box.bottom - offset},
                       POINT{box.right - offset, box.bottom - offset}}) {
        auto const hit = WindowFromPoint(point);
        if (hit != overlay && GetAncestor(hit, GA_ROOT) != owner) return false;
    }
    return true;
}

Gdiplus::Color RgbColor(uint32_t rgb)
{
    return Gdiplus::Color(255, static_cast<BYTE>(rgb >> 16), static_cast<BYTE>(rgb >> 8), static_cast<BYTE>(rgb));
}

bool DrawIcon(HWND window, RECT box, Image& image, Request const& request)
{
    auto const side = box.right - box.left;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = side;
    info.bmiHeader.biHeight = -side;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* pixels{};
    auto const dc = CreateCompatibleDC(nullptr);
    if (!dc) return false;
    auto const dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!dib) { DeleteDC(dc); return false; }
    auto const selected = SelectObject(dc, dib);
    auto const release = [dc, dib, selected](void*) {
        SelectObject(dc, selected);
        DeleteObject(dib);
        DeleteDC(dc);
    };
    std::unique_ptr<void, decltype(release)> surface(pixels, release);

    Gdiplus::Bitmap canvas(side, side, side * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(pixels));
    Gdiplus::Graphics graphics(&canvas);
    graphics.Clear(Gdiplus::Color(0, 0, 0, 0));
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    float const edge = static_cast<float>(side);
    float const diameter = edge * .48f;
    Gdiplus::GraphicsPath tile;
    tile.AddArc(0.f, 0.f, diameter, diameter, 180.f, 90.f);
    tile.AddArc(edge - diameter, 0.f, diameter, diameter, 270.f, 90.f);
    tile.AddArc(edge - diameter, edge - diameter, diameter, diameter, 0.f, 90.f);
    tile.AddArc(0.f, edge - diameter, diameter, diameter, 90.f, 90.f);
    tile.CloseFigure();
    Gdiplus::SolidBrush fill(RgbColor(request.background));
    graphics.FillPath(&fill, &tile);

    auto& bitmap = image.Bitmap();
    auto const width = bitmap.GetWidth();
    auto const height = bitmap.GetHeight();
    auto const flame = request.icon.mode == HomeIconMode::Flame;
    auto const scale = edge * (flame ? 1.f : .91f) / static_cast<float>(std::max(width, height));
    Gdiplus::RectF target((edge - width * scale) / 2, (edge - height * scale) / 2, width * scale, height * scale);
    Gdiplus::ImageAttributes appearance;
    if (flame) {
        auto const rgb = RgbColor(request.icon.rgb);
        float const red = rgb.GetR() / 255.f;
        float const green = rgb.GetG() / 255.f;
        float const blue = rgb.GetB() / 255.f;
        // Transfer the flame's luminance to the theme hue and retain its bright core.
        Gdiplus::ColorMatrix tint{{
            {(.4f + .55f * red) * .28f, (.4f + .55f * green) * .28f, (.4f + .55f * blue) * .28f, 0, 0},
            {(.4f + .55f * red) * .62f, (.4f + .55f * green) * .62f, (.4f + .55f * blue) * .62f, 0, 0},
            {(.4f + .55f * red) * .10f, (.4f + .55f * green) * .10f, (.4f + .55f * blue) * .10f, 0, 0},
            {0, 0, 0, 1, 0}, {.20f * red, .20f * green, .20f * blue, 0, 1},
        }};
        appearance.SetColorMatrix(&tint);
    }
    graphics.SetClip(&tile);
    auto const painted = graphics.DrawImage(&bitmap, target, 0.f, 0.f, static_cast<float>(width),
                                             static_cast<float>(height), Gdiplus::UnitPixel, &appearance);
    graphics.Flush(Gdiplus::FlushIntentionSync);
    POINT position{box.left, box.top};
    SIZE size{side, side};
    POINT source{};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    bool const done = painted == Gdiplus::Ok &&
                      UpdateLayeredWindow(window, nullptr, &position, &size, dc, &source, 0, &blend, ULW_ALPHA);
    return done;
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
    std::filesystem::path assets;
    std::array<wchar_t, 32> asset{};
    std::optional<Image> image;
    HomePixels pixels{};
};

HomeImageFrames::HomeImageFrames(std::filesystem::path assets) : state(std::make_unique<State>())
{
    state->assets = std::move(assets);
}

HomeImageFrames::~HomeImageFrames() = default;

bool HomeImageFrames::Update(HomeIconStyle const& icon, Clock::time_point now, bool animate)
{
    bool const visible = state->image.has_value();
    if (icon.mode != HomeIconMode::Image) {
        state->asset = {};
        state->image.reset();
        return visible;
    }
    // Every import gets a fresh asset ID. A palette change should neither
    // reload a file nor restart a playing GIF.
    if (icon.asset != state->asset) {
        state->asset = icon.asset;
        state->image.reset();
        try {
            state->image.emplace(ReadIconBytes(IconAssetPath(state->assets, icon)));
        } catch (winrt::hresult_error const&) { return visible; }
        catch (std::exception const&) { return visible; }
        state->image->Advance(now, animate);
    } else if (!state->image || !state->image->Advance(now, animate)) {
        return false;
    }

    HomePixels next{};
    if (!ScaleHomeImage(state->image->Bitmap(), next)) {
        state->image.reset();
        return visible;
    }
    if (visible && state->pixels == next) return false;
    state->pixels = next;
    return true;
}

std::span<uint32_t const> HomeImageFrames::Pixels() const
{
    if (!state->image) return {};
    return state->pixels;
}

bool HomeImageFrames::Animated() const
{
    return state->image && state->image->Animated();
}

struct HomeIconOverlay::State {
    std::filesystem::path assets, flame;
    std::mutex mutex;
    Request requested;
    winrt::handle wake{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    std::jthread worker;

    void Run(std::stop_token stop)
    {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        HomeButtonProbe probe;
        auto animate = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0);
        std::stop_callback stopped(stop, [this] { SetEvent(wake.get()); });
        struct Popup {
            HWND hwnd{};
            ~Popup() { if (hwnd) DestroyWindow(hwnd); }
        } popup;
        Request current;
        std::unique_ptr<Image> image;
        std::optional<HomeButton> anchor;
        std::optional<ClientGeometry> geometry;
        uint64_t revision{};
        bool interacting{};
        RECT painted{};
        bool visible{};
        auto nextScan = Clock::time_point{};
        auto lastVerified = Clock::time_point{};

        while (!stop.stop_requested()) {
            Request next;
            {
                std::scoped_lock lock(mutex);
                next = requested;
            }
            auto const changed = next != current;
            bool const changedOwner = next.owner != current.owner;
            bool const changedImage = next.icon != current.icon;
            if (changedOwner || next.icon.mode == HomeIconMode::Discord) {
                if (popup.hwnd) DestroyWindow(std::exchange(popup.hwnd, nullptr));
                visible = false;
            }
            current = next;
            if (changedImage) {
                image.reset();
                if (current.icon.mode != HomeIconMode::Discord) {
                    try {
                        auto const path = current.icon.mode == HomeIconMode::Flame ?
                                          flame : IconAssetPath(assets, current.icon);
                        image = std::make_unique<Image>(ReadIconBytes(path));
                    } catch (std::exception const&) { }
                    catch (winrt::hresult_error const&) { }
                }
            }

            auto const now = Clock::now();
            auto const nextGeometry = image && current.owner && Available(current.owner) ?
                                      GetClientGeometry(current.owner) : std::nullopt;
            auto const busy = nextGeometry && NativeInteraction(current.owner, *nextGeometry,
                                                                nextGeometry == geometry ? anchor : std::nullopt);
            if (changedOwner || nextGeometry != geometry || busy != interacting) {
                ++revision;
                anchor.reset();
                nextScan = now + 120ms;
            }
            geometry = nextGeometry;
            interacting = busy;

            if (auto result = probe.Take(); result && result->revision == revision) {
                anchor = result->home;
                lastVerified = result->checked;
            }
            if (geometry && !interacting && now >= nextScan) {
                probe.Submit({current.owner, *geometry, revision});
                nextScan = now + 135ms;
            }
            bool canShow = geometry && !interacting && anchor && now < lastVerified + 450ms &&
                           Uncovered(current.owner, popup.hwnd, anchor->image);

            if (canShow && !popup.hwnd) popup.hwnd = CreateOverlay(current.owner);
            if (canShow && popup.hwnd) {
                auto const box = anchor->image;
                auto const advanced = image->Advance(now, animate != FALSE);
                if (changed || advanced || !visible || !EqualRect(&box, &painted)) {
                    if (DrawIcon(popup.hwnd, box, *image, current)) {
                        if (!visible) ShowWindow(popup.hwnd, SW_SHOWNOACTIVATE);
                        visible = true;
                        painted = box;
                    } else canShow = false;
                }
            }
            if (!canShow && visible) {
                ShowWindow(popup.hwnd, SW_HIDE);
                visible = false;
            }
            auto const interval = image && current.owner ? 15u : INFINITE;
            HANDLE event = wake.get();
            if (MsgWaitForMultipleObjectsEx(1, &event, interval, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_OBJECT_0 + 1) {
                MSG message;
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
            }
        }
    }
};

HomeIconOverlay::HomeIconOverlay(std::filesystem::path assets, std::filesystem::path flame)
    : state(std::make_unique<State>())
{
    state->assets = std::move(assets);
    state->flame = std::move(flame);
}

HomeIconOverlay::~HomeIconOverlay() = default;

void HomeIconOverlay::Update(HWND owner, HomeIconStyle const& icon, uint32_t background)
{
    if (!state->wake || (!state->worker.joinable() && icon.mode == HomeIconMode::Discord)) return;
    Request const request{owner, icon, background};
    {
        std::scoped_lock lock(state->mutex);
        if (state->requested == request) return;
        state->requested = request;
    }
    if (!state->worker.joinable()) {
        state->worker = std::jthread([state = state.get()](std::stop_token stop) {
            try { state->Run(stop); }
            catch (winrt::hresult_error const&) {}
            catch (std::exception const&) {}
        });
    } else SetEvent(state->wake.get());
}

}
