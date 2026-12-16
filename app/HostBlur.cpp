#include "HostBlur.h"

#include <DispatcherQueue.h>
#include <d2d1effects.h>
#include <dwmapi.h>
#include <windows.graphics.effects.interop.h>
#include <windows.ui.composition.interop.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.Graphics.Effects.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Composition.Desktop.h>

#include <algorithm>
#include <cmath>
#include <string_view>

#pragma comment(lib, "CoreMessaging.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "dxguid.lib")

namespace mica {
namespace {

using namespace winrt;
using namespace winrt::Windows::Graphics::Effects;
using namespace winrt::Windows::UI::Composition;
namespace effects = ABI::Windows::Graphics::Effects;
namespace desktop = ABI::Windows::UI::Composition::Desktop;
namespace foundation = winrt::Windows::Foundation;
namespace systemApi = winrt::Windows::System;

// Reuse the worker's queue between surfaces. A controller borrowed from
// another component is never shut down here.
thread_local systemApi::DispatcherQueueController ownedQueue{nullptr};

void EnsureQueue()
{
    if (ownedQueue || systemApi::DispatcherQueue::GetForCurrentThread()) return;
    DispatcherQueueOptions options{sizeof(DispatcherQueueOptions), DQTYPE_THREAD_CURRENT, DQTAT_COM_NONE};
    check_hresult(CreateDispatcherQueueController(options, reinterpret_cast<PDISPATCHERQUEUECONTROLLER*>(put_abi(ownedQueue))));
}

constexpr auto SourceName = L"Backdrop";
constexpr auto AmountPath = L"Blur.BlurAmount";

// Describe the built-in Direct2D effect to Windows.UI.Composition. Each
// brush can then adjust its strength without recompiling the effect graph.
struct GaussianBlur : implements<GaussianBlur, IGraphicsEffect, IGraphicsEffectSource, effects::IGraphicsEffectD2D1Interop> {
    hstring name{L"Blur"};
    IGraphicsEffectSource input{CompositionEffectSourceParameter(SourceName)};

    hstring Name() const { return name; }
    void Name(hstring const& value) { name = value; }

    HRESULT __stdcall GetEffectId(GUID* id) noexcept final
    {
        if (!id) return E_POINTER;
        *id = CLSID_D2D1GaussianBlur;
        return S_OK;
    }

    HRESULT __stdcall GetNamedPropertyMapping(LPCWSTR property, UINT* index,
                                              effects::GRAPHICS_EFFECT_PROPERTY_MAPPING* mapping) noexcept final
    {
        if (!property || !index || !mapping) return E_POINTER;
        std::wstring_view const key(property);
        if (key == L"BlurAmount") *index = D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION;
        else if (key == L"Optimization") *index = D2D1_GAUSSIANBLUR_PROP_OPTIMIZATION;
        else if (key == L"BorderMode") *index = D2D1_GAUSSIANBLUR_PROP_BORDER_MODE;
        else return E_INVALIDARG;
        *mapping = effects::GRAPHICS_EFFECT_PROPERTY_MAPPING_DIRECT;
        return S_OK;
    }

    HRESULT __stdcall GetPropertyCount(UINT* count) noexcept final
    {
        if (!count) return E_POINTER;
        *count = 3;
        return S_OK;
    }

    HRESULT __stdcall GetProperty(UINT index, ABI::Windows::Foundation::IPropertyValue** value) noexcept final
    {
        if (!value) return E_POINTER;
        *value = nullptr;
        try {
            foundation::IInspectable property{nullptr};
            switch (index) {
            case D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION:
                property = foundation::PropertyValue::CreateSingle(1.f);
                break;
            case D2D1_GAUSSIANBLUR_PROP_OPTIMIZATION:
                property = foundation::PropertyValue::CreateUInt32(D2D1_GAUSSIANBLUR_OPTIMIZATION_BALANCED);
                break;
            case D2D1_GAUSSIANBLUR_PROP_BORDER_MODE:
                property = foundation::PropertyValue::CreateUInt32(D2D1_BORDER_MODE_HARD);
                break;
            default:
                return E_INVALIDARG;
            }
            auto result = property.as<foundation::IPropertyValue>();
            *value = reinterpret_cast<ABI::Windows::Foundation::IPropertyValue*>(detach_abi(result));
            return S_OK;
        } catch (...) { return to_hresult(); }
    }

    HRESULT __stdcall GetSourceCount(UINT* count) noexcept final
    {
        if (!count) return E_POINTER;
        *count = 1;
        return S_OK;
    }

    HRESULT __stdcall GetSource(UINT index, effects::IGraphicsEffectSource** source) noexcept final
    {
        if (!source) return E_POINTER;
        *source = nullptr;
        if (index) return E_INVALIDARG;
        auto result = input;
        *source = reinterpret_cast<effects::IGraphicsEffectSource*>(detach_abi(result));
        return S_OK;
    }
};

bool OwnedChild(HWND window)
{
    return window && GetWindowThreadProcessId(window, nullptr) == GetCurrentThreadId() &&
           (GetWindowLongPtrW(window, GWL_STYLE) & WS_CHILD);
}

struct AreaBrush {
    CompositionEffectBrush brush{nullptr};
    uint32_t strength{};
};

struct Slot {
    SpriteVisual visual;
    BlurRegion region{AreaCount, {}, 0};
};

}

struct HostBlur::State {
    HWND child;
    HWND owner{};
    Compositor compositor{nullptr};
    Desktop::DesktopWindowTarget target{nullptr};
    ContainerVisual root{nullptr};
    CompositionBackdropBrush backdrop{nullptr};
    CompositionEffectFactory factory{nullptr};
    std::array<AreaBrush, AreaCount> brushes;
    std::vector<Slot> slots;

    explicit State(HWND window) : child(window)
    {
        if (!OwnedChild(child)) throw_hresult(E_INVALIDARG);
        EnsureQueue();
        compositor = Compositor();
        auto interop = compositor.as<desktop::ICompositorDesktopInterop>();
        check_hresult(interop->CreateDesktopWindowTarget(child, TRUE,
            reinterpret_cast<desktop::IDesktopWindowTarget**>(put_abi(target))));
        root = compositor.CreateContainerVisual();
        root.RelativeSizeAdjustment({1.f, 1.f});
        target.Root(root);
        factory = compositor.CreateEffectFactory(make<GaussianBlur>(), {AmountPath});
        check_hresult(factory.ExtendedError());

        // DWM only accepts this attribute on the top-level window. The
        // composition target and all visuals still belong to our child.
        owner = GetAncestor(child, GA_ROOT);
        if (!owner || owner == child) throw_hresult(E_INVALIDARG);
        BOOL enabled = TRUE;
        check_hresult(DwmSetWindowAttribute(owner, DWMWA_USE_HOSTBACKDROPBRUSH, &enabled, sizeof(enabled)));
        try {
            backdrop = compositor.CreateHostBackdropBrush();
        } catch (...) {
            DisableBackdrop();
            throw;
        }
    }

    void DisableBackdrop() const noexcept
    {
        if (!OwnedChild(child) || GetAncestor(child, GA_ROOT) != owner) return;
        BOOL enabled = FALSE;
        DwmSetWindowAttribute(owner, DWMWA_USE_HOSTBACKDROPBRUSH, &enabled, sizeof(enabled));
    }

    ~State()
    {
        try { target.Close(); } catch (...) {}
        try { compositor.Close(); } catch (...) {}
        DisableBackdrop();
    }

    void Update(std::span<BlurRegion const> regions, std::array<uint32_t, AreaCount> const& strengths)
    {
        size_t active{};
        for (auto const& region : regions) {
            auto const index = static_cast<size_t>(region.area);
            if (index >= AreaCount || !strengths[index]) continue;
            auto const& b = region.bounds;
            if (!(b.width > 0 && b.height > 0) || !std::isfinite(b.x) || !std::isfinite(b.y) ||
                !std::isfinite(b.width) || !std::isfinite(b.height) || !std::isfinite(region.radius)) continue;

            auto& area = brushes[index];
            if (!area.brush) {
                area.brush = factory.CreateBrush();
                area.brush.SetSourceParameter(SourceName, backdrop);
            }
            auto const strength = std::min(strengths[index], 40u);
            if (strength != area.strength) {
                area.brush.Properties().InsertScalar(AmountPath, static_cast<float>(strength));
                area.strength = strength;
            }

            // Keep the visual order supplied by the scene. Moving a popup
            // only changes its offset. A slider edit only touches its brush.
            if (active == slots.size()) {
                slots.push_back({compositor.CreateSpriteVisual()});
                root.Children().InsertAtTop(slots.back().visual);
            }
            auto& slot = slots[active++];
            if (slot.region == region) continue;
            auto const& old = slot.region.bounds;
            if (slot.region.area != region.area) slot.visual.Brush(area.brush);
            if (old.x != b.x || old.y != b.y) slot.visual.Offset({b.x, b.y, 0});
            if (old.width != b.width || old.height != b.height || slot.region.radius != region.radius) {
                slot.visual.Size({b.width, b.height});
                float const radius = std::clamp(region.radius, 0.f, std::min(b.width, b.height) * .5f);
                if (radius > 0) {
                    foundation::Numerics::float2 const corner{radius, radius};
                    slot.visual.Clip(compositor.CreateRectangleClip(0, 0, b.width, b.height, corner, corner, corner, corner));
                } else {
                    slot.visual.Clip(nullptr);
                }
            }
            slot.region = region;
        }
        while (slots.size() > active) {
            root.Children().Remove(slots.back().visual);
            slots.pop_back();
        }
    }
};

HostBlur::HostBlur(HWND child) : state(std::make_unique<State>(child)) {}
HostBlur::~HostBlur() = default;

void HostBlur::Update(std::span<BlurRegion const> regions, std::array<uint32_t, AreaCount> const& strengths)
{
    state->Update(regions, strengths);
}

void HostBlur::ShutdownForCurrentThread() noexcept
{
    if (!ownedQueue) return;
    // Called after the last surface has closed. Waiting for completion here
    // would prevent this same thread from dispatching the shutdown work.
    try { (void)ownedQueue.ShutdownQueueAsync(); } catch (...) {}
    ownedQueue = nullptr;
}

}
