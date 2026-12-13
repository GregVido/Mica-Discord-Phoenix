// ==WindhawkMod==
// @id              mica-discord-phoenix
// @name            Mica Discord Phoenix
// @description     Acrylic, Mica and per-area background colors for Discord Phoenix
// @version         0.3.1
// @include         *\phoenix-2.0.101321\Discord.exe
// @architecture    x86-64
// @compilerOptions -ldwmapi -ldxgi
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Mica Discord Phoenix

Adds a system backdrop and independent background colors and opacity to the
native x64 Phoenix build 2.0.101321. Use Discord's default dark appearance.
Start Phoenix again after enabling or disabling the mod. Acrylic shows a
blurred view behind the window. Mica and Mica Alt use the Windows wallpaper.

Choose **Graphite**, **Ember**, **Glacier**, or **High contrast** in Palette
preset. Choose **Custom** to use your individual color and opacity settings.
You can change the backdrop and HDR protection independently.

Automatic HDR protection uses an opaque renderer on an HDR output to keep
text readable. Use Solid when you want the same protection on every display.
When Phoenix starts on HDR, restart it on SDR to enable the backdrop there.
The experimental HDR option keeps translucency and may wash out text.

The settings target backgrounds by rendered area. Discord continues to
choose text, link, icon, avatar, and attachment colors. Build checks prevent
the hooks from running against an unknown Phoenix or DirectComposition binary.

## Backdrop previews

[preview-gallery-start]: # "Preview gallery begins"

**Acrylic**

![Acrylic backdrop in Phoenix with the desktop visible around the window](https://raw.githubusercontent.com/GregVido/Mica-Discord-Phoenix/main/assets/preview-acrylic.jpg)

**Mica**

![Mica backdrop in Phoenix with the desktop visible around the window](https://raw.githubusercontent.com/GregVido/Mica-Discord-Phoenix/main/assets/preview-mica.jpg)

**Mica Alt**

![Mica Alt backdrop in Phoenix with the desktop visible around the window](https://raw.githubusercontent.com/GregVido/Mica-Discord-Phoenix/main/assets/preview-mica-alt.jpg)

[preview-gallery-end]: # "Preview gallery ends"
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- backdrop: acrylic
  $name: Windows backdrop
  $options:
    - acrylic: Acrylic
    - mica: Mica
    - mica-alt: Mica Alt
    - solid: Solid
- hdrPolicy: auto
  $name: HDR text protection
  $options:
    - auto: Automatic (opaque on HDR)
    - solid: Always use opaque rendering
    - experimental: Allow translucency on HDR
- palettePreset: custom
  $name: Palette preset
  $description: Choose Custom to use the individual color and opacity settings.
  $options:
    - custom: Custom
    - graphite: Graphite
    - ember: Ember
    - glacier: Glacier
    - high_contrast: High contrast
- WindowColor: "#17131B"
  $name: Window base color
  #! $format: colorRgb
- WindowAlpha: 28
  $name: Window base opacity (%)
  #! $min: 0
  #! $max: 100
  #! $format: slider
- TitleColor: "#211923"
  $name: Title bar color
  #! $format: colorRgb
- TitleAlpha: 48
  $name: Title bar opacity (%)
  #! $min: 0
  #! $max: 100
  #! $format: slider
- ServersColor: "#1D1620"
  $name: Server rail color
  #! $format: colorRgb
- ServersAlpha: 46
  $name: Server rail opacity (%)
  #! $min: 0
  #! $max: 100
  #! $format: slider
- ChannelsColor: "#211923"
  $name: Channel and DM list color
  #! $format: colorRgb
- ChannelsAlpha: 48
  $name: Channel and DM list opacity (%)
  #! $min: 0
  #! $max: 100
  #! $format: slider
- ChatColor: "#241B26"
  $name: Main content color
  #! $format: colorRgb
- ChatAlpha: 52
  $name: Main content opacity (%)
  #! $min: 0
  #! $max: 100
  #! $format: slider
- MembersColor: "#211923"
  $name: Member and profile sidebar color
  #! $format: colorRgb
- MembersAlpha: 60
  $name: Member and profile sidebar opacity (%)
  #! $min: 0
  #! $max: 100
  #! $format: slider
- ComposerColor: "#302435"
  $name: Message composer color
  #! $format: colorRgb
- ComposerAlpha: 80
  $name: Message composer opacity (%)
  #! $min: 0
  #! $max: 100
  #! $format: slider
- AccountColor: "#2C2231"
  $name: Account and voice controls color
  #! $format: colorRgb
- AccountAlpha: 76
  $name: Account and voice controls opacity (%)
  #! $min: 0
  #! $max: 100
  #! $format: slider
- ControlsColor: "#382A3B"
  $name: Cards and controls color
  #! $format: colorRgb
- ControlsAlpha: 88
  $name: Cards and controls opacity (%)
  #! $min: 0
  #! $max: 100
  #! $format: slider
*/
// ==/WindhawkModSettings==

#include <windows.h>
#include <dwmapi.h>
#include <dxgi1_6.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {

constexpr wchar_t kManagedWindow[] = L"MicaDiscordPhoenix.Managed.1";
constexpr wchar_t kRenderedWindow[] = L"MicaDiscordPhoenix.Rendered.1";
constexpr wchar_t kSolidWindow[] = L"MicaDiscordPhoenix.Solid.2";
constexpr DWORD kBackdropAttribute = 38;
constexpr DWORD kDarkModeAttribute = 20;
constexpr UINT kRefreshFrame = SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE |
                               SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE |
                               SWP_ASYNCWINDOWPOS;

const BYTE* discordImage;
HANDLE stopEvent;
HANDLE backdropThread;
enum class HdrPolicy { Automatic, Solid, Experimental };
std::atomic<HdrPolicy> hdrPolicy{HdrPolicy::Automatic};
std::atomic<int> selectedBackdrop{3};

struct Color {
    float hue;
    float saturation;
    float lightness;
    float alpha;
};

struct Rect {
    float x;
    float y;
    float width;
    float height;
};

struct Quad {
    uint32_t order;
    uint32_t borderStyle;
    Rect bounds;
    Rect clip;
    uint32_t tag;
    uint32_t colorSpace;
    Color color;
    BYTE tail[0x60];
};
static_assert(sizeof(Quad) == 0xA0 && offsetof(Quad, color) == 0x30);

enum Area { Window, Title, Servers, Channels, Chat, Members, Composer, Account, Controls, AreaCount };
struct AreaStyle {
    Color color;
    bool useColor;
};
using Palette = std::array<AreaStyle, AreaCount>;
Palette palette;
std::mutex paletteMutex;

using CreateFrameHost = uintptr_t* (*)(uintptr_t* output, HWND window);
using SetCompositionRoot = HRESULT (*)(void* target, void* visual);
using DrawFrame = uintptr_t (*)(void* renderer, void* scene, uint8_t appearance);
using PrepareScene = void* (*)(void* output, void* renderer, void* scene,
                              uint8_t appearance);

CreateFrameHost createFrameHost;
SetCompositionRoot setCompositionRoot;
DrawFrame drawFrame;
PrepareScene prepareScene;

template <typename T>
T& Field(void* address, size_t offset) {
    return *reinterpret_cast<T*>(static_cast<BYTE*>(address) + offset);
}

bool IsSupportedImage(const BYTE* image, DWORD timestamp, DWORD size) {
    if (!image)
        return false;
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        return false;
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image + dos->e_lfanew);
    return nt->Signature == IMAGE_NT_SIGNATURE &&
           nt->FileHeader.TimeDateStamp == timestamp &&
           nt->OptionalHeader.SizeOfImage == size;
}

template <typename Interface>
struct ComPtr {
    Interface* ptr = nullptr;
    ~ComPtr() {
        if (ptr)
            ptr->Release();
    }
    Interface* operator->() const { return ptr; }
};

bool IsHdrOutput(HWND window) {
    HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory.ptr))))
        return false;
    for (UINT adapterIndex = 0;; ++adapterIndex) {
        ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(adapterIndex, &adapter.ptr)))
            break;
        for (UINT outputIndex = 0;; ++outputIndex) {
            ComPtr<IDXGIOutput> output;
            if (FAILED(adapter->EnumOutputs(outputIndex, &output.ptr)))
                break;
            DXGI_OUTPUT_DESC desc{};
            if (FAILED(output->GetDesc(&desc)) || desc.Monitor != monitor)
                continue;
            ComPtr<IDXGIOutput6> advancedOutput;
            DXGI_OUTPUT_DESC1 advancedDesc{};
            return SUCCEEDED(output->QueryInterface(IID_PPV_ARGS(&advancedOutput.ptr))) &&
                   SUCCEEDED(advancedOutput->GetDesc1(&advancedDesc)) &&
                   advancedDesc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
        }
    }
    return false;
}

bool ProtectHdr(HWND window) {
    const auto policy = hdrPolicy.load();
    return policy == HdrPolicy::Solid ||
           (policy == HdrPolicy::Automatic && IsHdrOutput(window));
}

bool IsDarkSurface(const Quad& quad) {
    return quad.tag == 0 && quad.color.alpha > 0.02f &&
           quad.color.saturation >= 0.0f && quad.color.saturation <= 0.28f &&
           quad.color.lightness >= 0.0f && quad.color.lightness < 0.23f;
}

bool IsWindowQuad(const Quad& quad, const Rect& window) {
    const Rect& bounds = quad.bounds;
    return std::abs(bounds.x) < 1 && std::abs(bounds.y) < 1 &&
           std::abs(bounds.width - window.width) < 1 &&
           std::abs(bounds.height - window.height) < 1 &&
           std::abs(quad.clip.width - bounds.width) < 1 &&
           std::abs(quad.clip.height - bounds.height) < 1 &&
           quad.color.alpha == 1;
}

Area Classify(const Rect& bounds, const Rect& window, float railWidth,
              float navigationRight, float titleHeight, float scale) {
    const float right = bounds.x + bounds.width;
    const float bottom = bounds.y + bounds.height;
    const bool tall = bounds.height > window.height * 0.40f;
    if (bounds.width <= 8 * scale || bounds.height <= 5 * scale)
        return AreaCount;
    if (bounds.y < titleHeight && right > window.width * 0.85f &&
        bounds.width > window.width * 0.65f && bounds.height <= titleHeight * 1.15f)
        return Title;
    if (bottom >= window.height - 18 * scale && !tall) {
        if (bounds.x >= navigationRight - 4 * scale &&
            bounds.width >= 160 * scale && bounds.height >= 28 * scale)
            return Composer;
        if (bounds.x < railWidth && bounds.width >= 150 * scale &&
            bounds.height >= 35 * scale)
            return Account;
    }
    if (tall) {
        if (right <= railWidth + 3 * scale)
            return Servers;
        if (bounds.x < railWidth + 4 * scale && right <= navigationRight + 3 * scale)
            return Channels;
        if (bounds.x > navigationRight + 8 * scale && right >= window.width - 4 * scale &&
            bounds.width <= 360 * scale)
            return Members;
        if (bounds.x >= navigationRight - 5 * scale)
            return Chat;
    }
    if (bounds.x >= navigationRight - 5 * scale && bounds.width > 145 * scale &&
        bounds.y <= titleHeight + 58 * scale && bounds.height <= 58 * scale)
        return Title;
    if (bounds.width >= 32 * scale && bounds.height >= 20 * scale)
        return Controls;
    return AreaCount;
}

struct RestoreQuads {
    struct Edit {
        Quad* address;
        Quad previous;
    };
    std::vector<Edit> edits;
    ~RestoreQuads() {
        for (const auto& edit : edits)
            *edit.address = edit.previous;
    }

    void Set(Quad& quad, const AreaStyle& style, const Rect* area = nullptr) {
        edits.push_back({&quad, quad});
        if (area)
            quad.bounds = quad.clip = *area;
        Color color = style.color;
        if (!style.useColor) {
            color.hue = quad.color.hue;
            color.saturation = quad.color.saturation;
            color.lightness = quad.color.lightness;
        }
        quad.color = color;
    }
};

void ApplyPalette(Quad* quads, size_t count, HWND window, RestoreQuads& saved) {
    if (!quads || !count || count > 0x1000)
        return;
    const float scale = std::max(GetDpiForWindow(window), 96u) / 96.0f;
    const Rect size = quads[0].bounds;
    if (size.width < 320 * scale || size.height < 210 * scale ||
        !IsDarkSurface(quads[0]) || !IsWindowQuad(quads[0], size))
        return;

    Palette styles;
    {
        std::scoped_lock lock(paletteMutex);
        styles = palette;
    }

    float railWidth = 72 * scale;
    float navigationRight = railWidth + 220 * scale;
    float titleHeight = 32 * scale;
    for (size_t i = 1; i < count; ++i) {
        const auto& bounds = quads[i].bounds;
        if (IsDarkSurface(quads[i]) && bounds.x >= 40 * scale &&
            bounds.x <= 112 * scale && bounds.y <= 55 * scale &&
            bounds.width >= 135 * scale && bounds.width <= 440 * scale &&
            bounds.height >= size.height * 0.57f) {
            railWidth = bounds.x;
            navigationRight = bounds.x + bounds.width;
            titleHeight = std::clamp(bounds.y, 26 * scale, 42 * scale);
            break;
        }
    }

    const Rect title{0, 0, size.width, titleHeight};
    const Rect servers{0, titleHeight, railWidth, size.height - titleHeight};
    const bool splitRoot = count >= 3 && IsWindowQuad(quads[1], size) &&
                           IsWindowQuad(quads[2], size) && IsDarkSurface(quads[1]) &&
                           IsDarkSurface(quads[2]) && quads[1].order == quads[0].order &&
                           quads[2].order == quads[0].order;
    unsigned rootCopies = 0;
    saved.edits.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        Quad& quad = quads[i];
        if (!IsDarkSurface(quad))
            continue;
        if (IsWindowQuad(quad, size)) {
            if (splitRoot && i == 1)
                saved.Set(quad, styles[Title], &title);
            else if (splitRoot && i == 2)
                saved.Set(quad, styles[Servers], &servers);
            else if (rootCopies++ == 0)
                saved.Set(quad, styles[Window]);
            else {
                AreaStyle transparent = styles[Window];
                transparent.color.alpha = 0;
                saved.Set(quad, transparent);
            }
            continue;
        }
        Area area = Classify(quad.bounds, size, railWidth, navigationRight,
                             titleHeight, scale);
        if (area != AreaCount)
            saved.Set(quad, styles[area]);
    }
}

template <typename Function, size_t N>
bool Hook(const BYTE* image, size_t rva, const BYTE (&expected)[N],
          Function replacement, Function* original) {
    auto* entry = const_cast<BYTE*>(image + rva);
    if (std::memcmp(entry, expected, N) != 0) {
        Wh_Log(L"Unexpected instructions at RVA 0x%zx", rva);
        return false;
    }
    return Wh_SetFunctionHook(entry, reinterpret_cast<void*>(replacement),
                              reinterpret_cast<void**>(original));
}

uintptr_t* CreateFrameHostHook(uintptr_t* output, HWND window) {
    // This return address is the GPUI renderer constructor's call site.
    if (__builtin_return_address(0) == discordImage + 0xEE29152) {
        wchar_t name[32];
        if (GetClassNameW(window, name, ARRAYSIZE(name)) &&
            std::wstring_view(name) == L"Zed::Window" && !ProtectHdr(window) &&
            SetPropW(window, kManagedWindow, reinterpret_cast<HANDLE>(1))) {
            *output = UINTPTR_MAX;
            return output;
        }
    }
    return createFrameHost(output, window);
}

HRESULT SetCompositionRootHook(void* target, void* visual) {
    HWND window = Field<HWND>(target, 0x10);
    BOOL topmost = Field<BOOL>(target, 0x18);
    if (window && !topmost && GetPropW(window, kManagedWindow))
        visual = nullptr;
    return setCompositionRoot(target, visual);
}

uintptr_t DrawFrameHook(void* renderer, void* scene, uint8_t appearance) {
    HWND window = Field<HWND>(renderer, 0x1540);
    if (window && GetPropW(window, kManagedWindow)) {
        appearance = GetPropW(window, kSolidWindow) ? 0 : 2;
        if (!GetPropW(window, kRenderedWindow))
            SetPropW(window, kRenderedWindow, reinterpret_cast<HANDLE>(1));
    }
    return drawFrame(renderer, scene, appearance);
}

void* PrepareSceneHook(void* output, void* renderer, void* scene, uint8_t appearance) {
    HWND window = Field<HWND>(renderer, 0x1540);
    RestoreQuads saved;
    if (scene && window && GetPropW(window, kRenderedWindow)) {
        if (GetPropW(window, kSolidWindow))
            appearance = 0;
        else {
            try {
                ApplyPalette(Field<Quad*>(scene, 0x6C8), Field<size_t>(scene, 0x6D0),
                             window, saved);
            } catch (const std::bad_alloc&) {
                // Reserve happens before any scene edits.
            }
        }
    }
    return prepareScene(output, renderer, scene, appearance);
}

struct OriginalFrame {
    LONG_PTR caption = 0;
    int darkMode = 0;
    int backdrop = 0;
    int appliedBackdrop = 0;
    bool extended = false;
};

using WindowFrames = std::unordered_map<HWND, OriginalFrame>;

void RestoreFrame(HWND window, const OriginalFrame& original) {
    const MARGINS margins{};
    DwmExtendFrameIntoClientArea(window, &margins);
    DwmSetWindowAttribute(window, kDarkModeAttribute, &original.darkMode,
                          sizeof(original.darkMode));
    LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
    SetWindowLongPtrW(window, GWL_STYLE, style | original.caption);
    SetWindowPos(window, nullptr, 0, 0, 0, 0, kRefreshFrame);
}

BOOL CALLBACK ApplyBackdrop(HWND window, LPARAM data) {
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid != GetCurrentProcessId() || !GetPropW(window, kRenderedWindow))
        return TRUE;

    auto& frames = *reinterpret_cast<WindowFrames*>(data);
    auto [iterator, inserted] = frames.try_emplace(window);
    OriginalFrame& original = iterator->second;
    int backdrop = selectedBackdrop.load();
    const bool solid = backdrop == 1 || ProtectHdr(window);
    if (solid) {
        SetPropW(window, kSolidWindow, reinterpret_cast<HANDLE>(1));
        backdrop = 1;
    } else {
        RemovePropW(window, kSolidWindow);
    }

    if (inserted) {
        DwmGetWindowAttribute(window, kDarkModeAttribute, &original.darkMode,
                              sizeof(original.darkMode));
        DwmGetWindowAttribute(window, kBackdropAttribute, &original.backdrop,
                              sizeof(original.backdrop));

        original.caption = GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION;
    }

    if (solid && original.extended) {
        RestoreFrame(window, original);
        original.extended = false;
    }
    if (!solid && !original.extended) {
        // GPUI already draws these controls. Suppress the native duplicates.
        LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
        SetWindowLongPtrW(window, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_CAPTION));
        SetWindowPos(window, nullptr, 0, 0, 0, 0, kRefreshFrame);
        const MARGINS fullClient{-1, -1, -1, -1};
        HRESULT result = DwmExtendFrameIntoClientArea(window, &fullClient);
        if (FAILED(result)) {
            Wh_Log(L"DwmExtendFrameIntoClientArea failed: 0x%08lx", result);
            RestoreFrame(window, original);
            return TRUE;
        }
        int dark = 1;
        DwmSetWindowAttribute(window, kDarkModeAttribute, &dark, sizeof(dark));
        original.extended = true;
    }
    if (original.appliedBackdrop != backdrop) {
        HRESULT result = DwmSetWindowAttribute(window, kBackdropAttribute, &backdrop,
                                               sizeof(backdrop));
        if (SUCCEEDED(result))
            original.appliedBackdrop = backdrop;
        Wh_Log(L"Backdrop %d for %p: 0x%08lx", backdrop, window, result);
    }
    return TRUE;
}

DWORD WINAPI BackdropWorker(void*) {
    WindowFrames frames;
    do {
        for (auto entry = frames.begin(); entry != frames.end();) {
            if (!GetPropW(entry->first, kRenderedWindow))
                entry = frames.erase(entry);
            else
                ++entry;
        }
        EnumWindows(ApplyBackdrop, reinterpret_cast<LPARAM>(&frames));
    } while (WaitForSingleObject(stopEvent, 500) == WAIT_TIMEOUT);

    for (const auto& [window, original] : frames) {
        if (!GetPropW(window, kRenderedWindow))
            continue;
        if (original.extended)
            RestoreFrame(window, original);
        DwmSetWindowAttribute(window, kBackdropAttribute, &original.backdrop,
                              sizeof(original.backdrop));
        RemovePropW(window, kSolidWindow);
    }
    return 0;
}

BOOL CALLBACK RemoveWindowProperties(HWND window, LPARAM) {
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid == GetCurrentProcessId()) {
        RemovePropW(window, kRenderedWindow);
        RemovePropW(window, kManagedWindow);
        RemovePropW(window, kSolidWindow);
    }
    return TRUE;
}

AreaStyle MakeStyle(unsigned rgb, int alpha, bool useColor = true) {
    const float red = ((rgb >> 16) & 255) / 255.0f;
    const float green = ((rgb >> 8) & 255) / 255.0f;
    const float blue = (rgb & 255) / 255.0f;
    const float max = std::max({red, green, blue});
    const float min = std::min({red, green, blue});
    const float chroma = max - min;
    const float lightness = (max + min) * 0.5f;
    float hue = 0.0f;
    float saturation = 0.0f;
    if (chroma > 0) {
        saturation = chroma / (1 - std::abs(2 * lightness - 1));
        if (max == red)
            hue = (green - blue) / chroma;
        else if (max == green)
            hue = (blue - red) / chroma + 2;
        else
            hue = (red - green) / chroma + 4;
        hue = (hue < 0 ? hue + 6 : hue) / 6;
    }
    return {{hue, saturation, lightness, alpha / 100.0f}, useColor};
}

std::optional<unsigned> ParseRgb(std::wstring_view color) {
    if (color.starts_with(L'#'))
        color.remove_prefix(1);
    if (color.size() != 6)
        return std::nullopt;
    unsigned rgb = 0;
    for (wchar_t character : color) {
        if (character >= L'0' && character <= L'9')
            rgb = rgb * 16 + (character - L'0');
        else if (character >= L'a' && character <= L'f')
            rgb = rgb * 16 + (character - L'a' + 10);
        else if (character >= L'A' && character <= L'F')
            rgb = rgb * 16 + (character - L'A' + 10);
        else
            return std::nullopt;
    }
    return rgb;
}

AreaStyle ReadStyle(const wchar_t* name) {
    const std::wstring prefix(name);
    const int alpha = std::clamp(Wh_GetIntSetting((prefix + L"Alpha").c_str()), 0, 100);
    PCWSTR stored = Wh_GetStringSetting((prefix + L"Color").c_str());
    const auto rgb = ParseRgb(stored ? stored : L"");
    if (stored)
        Wh_FreeStringSetting(stored);
    return MakeStyle(rgb.value_or(0), alpha, rgb.has_value());
}

struct PresetStyle {
    unsigned rgb;
    int opacity;
};

std::optional<std::array<PresetStyle, AreaCount>> Preset(std::wstring_view name) {
    if (name == L"graphite") {
        return std::array{
            PresetStyle{0x14171D, 32},
            PresetStyle{0x1C2028, 55},
            PresetStyle{0x171B22, 52},
            PresetStyle{0x20242B, 56},
            PresetStyle{0x22262F, 58},
            PresetStyle{0x20252F, 64},
            PresetStyle{0x2B313D, 82},
            PresetStyle{0x29313A, 76},
            PresetStyle{0x343B48, 88},
        };
    }
    if (name == L"ember") {
        return std::array{
            PresetStyle{0x1B1319, 34},
            PresetStyle{0x3B2326, 61},
            PresetStyle{0x352026, 57},
            PresetStyle{0x302024, 59},
            PresetStyle{0x321D24, 58},
            PresetStyle{0x35232A, 64},
            PresetStyle{0x4A2B31, 85},
            PresetStyle{0x43262D, 79},
            PresetStyle{0x513338, 88},
        };
    }
    if (name == L"glacier") {
        return std::array{
            PresetStyle{0x111C2A, 28},
            PresetStyle{0x20364C, 55},
            PresetStyle{0x162B40, 50},
            PresetStyle{0x1B3046, 54},
            PresetStyle{0x162941, 50},
            PresetStyle{0x223A52, 61},
            PresetStyle{0x233B56, 80},
            PresetStyle{0x22354D, 75},
            PresetStyle{0x2C4664, 85},
        };
    }
    if (name == L"high_contrast") {
        return std::array{
            PresetStyle{0x101117, 60},
            PresetStyle{0x161921, 79},
            PresetStyle{0x13161E, 79},
            PresetStyle{0x171922, 83},
            PresetStyle{0x181A22, 86},
            PresetStyle{0x181B25, 88},
            PresetStyle{0x222631, 94},
            PresetStyle{0x212530, 93},
            PresetStyle{0x272D3A, 96},
        };
    }
    return std::nullopt;
}

}  // namespace

void Wh_ModSettingsChanged() {
    const auto backdrop = Wh_GetStringSetting(L"backdrop");
    const std::wstring_view material = backdrop ? backdrop : L"";
    selectedBackdrop.store(material == L"mica" ? 2 : material == L"mica-alt" ? 4 :
                           material == L"solid" ? 1 : 3);
    if (backdrop)
        Wh_FreeStringSetting(backdrop);
    const auto protection = Wh_GetStringSetting(L"hdrPolicy");
    const std::wstring_view policy = protection ? protection : L"";
    hdrPolicy.store(policy == L"solid" ? HdrPolicy::Solid :
                    policy == L"experimental" ? HdrPolicy::Experimental : HdrPolicy::Automatic);
    if (protection)
        Wh_FreeStringSetting(protection);

    constexpr std::array names{L"Window", L"Title", L"Servers", L"Channels",
                               L"Chat", L"Members", L"Composer", L"Account", L"Controls"};
    PCWSTR presetName = Wh_GetStringSetting(L"palettePreset");
    const auto preset = Preset(presetName ? presetName : L"");
    if (presetName)
        Wh_FreeStringSetting(presetName);
    Palette nextPalette;
    for (size_t i = 0; i < names.size(); ++i) {
        nextPalette[i] = preset ? MakeStyle((*preset)[i].rgb, (*preset)[i].opacity)
                                : ReadStyle(names[i]);
    }
    std::scoped_lock lock(paletteMutex);
    palette = nextPalette;
}

BOOL Wh_ModInit() {
    wchar_t path[32768];
    DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    constexpr wchar_t suffix[] = L"\\phoenix-2.0.101321\\Discord.exe";
    constexpr size_t suffixLength = ARRAYSIZE(suffix) - 1;
    if (length < suffixLength || length == ARRAYSIZE(path) ||
        _wcsicmp(path + length - suffixLength, suffix) != 0) {
        return FALSE;
    }

    discordImage = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
    auto* composition = reinterpret_cast<const BYTE*>(GetModuleHandleW(L"dcomp.dll"));
    if (!IsSupportedImage(discordImage, 0x8BA1FA0C, 0x1DF38000) ||
        !IsSupportedImage(composition, 0x4F79DF5A, 0x226000)) {
        Wh_Log(L"Unsupported Phoenix or DirectComposition build");
        return FALSE;
    }

    const BYTE frameHost[]{0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41,
                           0x54, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0xA8};
    const BYTE root[]{0x48, 0x8B, 0x49, 0x20, 0x4C, 0x8B, 0xC2, 0x48,
                      0x83, 0xC1, 0x08, 0xBA, 0x34, 0x00, 0x00, 0x00};
    const BYTE draw[]{0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41,
                      0x54, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x68};
    const BYTE prepare[]{0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41,
                         0x54, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x78};
    const BYTE call[]{0xE8, 0x9E, 0x04, 0xFC, 0xFF, 0x48, 0x83, 0xBD,
                      0x10, 0x03, 0x00, 0x00, 0xFF};
    if (std::memcmp(discordImage + 0xEE2914D, call, sizeof(call)) != 0 ||
        !Hook(discordImage, 0xEDE95F0, frameHost, CreateFrameHostHook, &createFrameHost) ||
        !Hook(composition, 0xD8A00, root, SetCompositionRootHook, &setCompositionRoot) ||
        !Hook(discordImage, 0xEDCD330, draw, DrawFrameHook, &drawFrame) ||
        !Hook(discordImage, 0xEDF3FB0, prepare, PrepareSceneHook, &prepareScene)) {
        return FALSE;
    }

    Wh_ModSettingsChanged();
    stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    return stopEvent != nullptr;
}

void Wh_ModAfterInit() {
    backdropThread = CreateThread(nullptr, 0, BackdropWorker, nullptr, 0, nullptr);
    if (!backdropThread)
        Wh_Log(L"Could not start the backdrop worker");
}

void Wh_ModBeforeUninit() {
    if (backdropThread) {
        SetEvent(stopEvent);
        WaitForSingleObject(backdropThread, INFINITE);
        CloseHandle(backdropThread);
    }
    CloseHandle(stopEvent);
}

void Wh_ModUninit() {
    EnumWindows(RemoveWindowProperties, 0);
}
