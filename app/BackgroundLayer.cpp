#include "BackgroundLayer.h"
#include "BackgroundAsset.h"
#include "Launcher.h"

#include <d3d11.h>
#include <dcomp.h>
#include <winrt/base.h>

#include <atomic>
#include <mutex>
#include <thread>

namespace mica {
namespace {

using winrt::check_hresult;
using winrt::com_ptr;

struct Request {
    HWND owner{};
    BackgroundStyle style{};
    bool operator==(Request const&) const = default;
};

// Phoenix draws its foreground on the upper DirectComposition layer. A
// disabled child sits below that layer and inherits clipping, movement,
// minimization and stacking from the client. It cannot receive clicks.
class Surface {
public:
    explicit Surface(HWND parent) : owner(parent)
    {
        HRESULT result = E_FAIL;
        for (auto const driver : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
            result = D3D11CreateDevice(nullptr, driver, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                       nullptr, 0, D3D11_SDK_VERSION, gpu.put(), nullptr, context.put());
            if (SUCCEEDED(result)) break;
        }
        check_hresult(result);
        check_hresult(DCompositionCreateDevice(gpu.as<IDXGIDevice>().get(), IID_PPV_ARGS(device.put())));
        check_hresult(device->CreateVisual(visual.put()));
        check_hresult(device->CreateEffectGroup(opacity.put()));
        check_hresult(visual->SetEffect(opacity.get()));
        check_hresult(visual->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_LINEAR));
        SetThreadDpiAwarenessContext(GetWindowDpiAwarenessContext(owner));
        child = CreateWindowExW(WS_EX_TRANSPARENT | WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE | WS_EX_NOPARENTNOTIFY,
                                L"STATIC", L"", WS_CHILD | WS_DISABLED, 0, 0, 1, 1, owner, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
        if (!child) winrt::throw_last_error();
    }

    ~Surface()
    {
        if (GetWindowThreadProcessId(child, nullptr) == GetCurrentThreadId()) DestroyWindow(child);
    }

    bool Current(HWND parent)
    {
        if (owner != parent || !IsWindow(child) || GetParent(child) != parent) return false;
        auto const now = GetTickCount64();
        if (now < nextHealthCheck) return true;
        nextHealthCheck = now + 1000;
        BOOL valid{};
        return SUCCEEDED(device->CheckDeviceState(&valid)) && valid && SUCCEEDED(gpu->GetDeviceRemovedReason());
    }

    void Update(BackgroundStyle const& style)
    {
        if (!target) {
            check_hresult(device->CreateTargetForHwnd(child, TRUE, target.put()));
            check_hresult(target->SetRoot(visual.get()));
        }
        RECT area{};
        if (!GetClientRect(owner, &area) || area.right <= 0 || area.bottom <= 0 || IsIconic(owner)) return;
        bool const resized = width != area.right || height != area.bottom;
        bool const changed = style.asset != current.asset;
        if (!resized && current == style) return;
        if (changed) Upload(LoadBackgroundPixels(BackgroundAssetPath(AppData() / L"backgrounds", style)));
        if (resized || changed) {
            auto const fit = CenterBackground(static_cast<float>(imageWidth), static_cast<float>(imageHeight),
                                              static_cast<float>(area.right), static_cast<float>(area.bottom));
            D2D_MATRIX_3X2_F transform{};
            transform._11 = transform._22 = fit.scale;
            transform._31 = fit.x;
            transform._32 = fit.y;
            check_hresult(visual->SetTransform(transform));
        }
        check_hresult(opacity->SetOpacity(std::min(style.opacity, 100u) / 100.f));
        check_hresult(device->Commit());
        if (resized && !SetWindowPos(child, HWND_BOTTOM, 0, 0, area.right, area.bottom,
                                     SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW)) winrt::throw_last_error();
        width = area.right;
        height = area.bottom;
        current = style;
    }

private:
    // Upload once per selection. Resizing and opacity edits only update
    // compositor properties, without decoding or copying the photo again.
    void Upload(BackgroundPixels const& image)
    {
        com_ptr<IDCompositionSurface> surface;
        check_hresult(device->CreateSurface(image.width, image.height, DXGI_FORMAT_B8G8R8A8_UNORM,
                                             DXGI_ALPHA_MODE_PREMULTIPLIED, surface.put()));
        POINT origin{};
        com_ptr<IDXGISurface> destination;
        check_hresult(surface->BeginDraw(nullptr, IID_PPV_ARGS(destination.put()), &origin));
        auto const x = static_cast<UINT>(origin.x), y = static_cast<UINT>(origin.y);
        D3D11_BOX const box{x, y, 0, x + image.width, y + image.height, 1};
        context->UpdateSubresource(destination.as<ID3D11Texture2D>().get(), 0, &box,
                                   image.bgra.data(), image.width * 4, 0);
        destination = nullptr;
        check_hresult(surface->EndDraw());
        check_hresult(visual->SetContent(surface.get()));
        imageWidth = image.width;
        imageHeight = image.height;
    }

    HWND owner{}, child{};
    ULONGLONG nextHealthCheck{};
    LONG width{}, height{};
    UINT imageWidth{}, imageHeight{};
    BackgroundStyle current;
    com_ptr<ID3D11Device> gpu;
    com_ptr<ID3D11DeviceContext> context;
    com_ptr<IDCompositionDevice> device;
    com_ptr<IDCompositionTarget> target;
    com_ptr<IDCompositionVisual> visual;
    com_ptr<IDCompositionEffectGroup> opacity;
};

}

struct BackgroundLayer::State {
    // The thread that owns the child must pump messages. Never wait for a
    // window callback, image decode or GPU upload on the rendering thread.
    winrt::handle wake{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    std::mutex mutex;
    Request latest;
    std::atomic_bool failed{}, stopped{};
    std::jthread worker;

    State()
    {
        if (!wake) winrt::throw_last_error();
        worker = std::jthread([this](std::stop_token stop) {
            try { winrt::init_apartment(); }
            catch (...) { stopped = true; return; }
            try { Run(stop); }
            catch (...) { stopped = true; }
            winrt::uninit_apartment();
        });
    }

    ~State()
    {
        worker.request_stop();
        SetEvent(wake.get());
    }

    void Run(std::stop_token stop)
    {
        std::optional<Surface> surface;
        auto const event = wake.get();
        Request rejected;
        ULONGLONG retry{};
        while (!stop.stop_requested()) {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
            Request next;
            {
                std::scoped_lock lock(mutex);
                next = latest;
            }
            if (!next.owner || !IsWindow(next.owner)) {
                surface.reset();
                rejected = {};
            } else if (rejected != next || GetTickCount64() >= retry) {
                try {
                    if (!surface || !surface->Current(next.owner)) surface.emplace(next.owner);
                    surface->Update(next.style);
                    rejected = {};
                } catch (...) {
                    surface.reset();
                    if (rejected != next) failed = true;
                    rejected = next;
                    retry = GetTickCount64() + 5000;
                }
            }
            DWORD const wait = surface ? 32 : (rejected.owner ? 5000 : INFINITE);
            if (MsgWaitForMultipleObjectsEx(1, &event, wait, QS_ALLINPUT,
                                            MWMO_INPUTAVAILABLE) == WAIT_FAILED) winrt::throw_last_error();
        }
    }
};

BackgroundLayer::BackgroundLayer() = default;
BackgroundLayer::~BackgroundLayer() = default;

void BackgroundLayer::Update(HWND owner, BackgroundStyle const& style)
{
    Request const next = owner && style.opacity && HasBackground(style) ? Request{owner, style} : Request{};
    if (state && state->stopped) {
        state.reset();
        startupError = true;
        retryAfter = GetTickCount64() + 5000;
    }
    if (!state) {
        if (!next.owner || GetTickCount64() < retryAfter) return;
        try { state = std::make_unique<State>(); }
        catch (...) {
            startupError = true;
            retryAfter = GetTickCount64() + 5000;
            return;
        }
    }
    {
        std::scoped_lock lock(state->mutex);
        if (state->latest == next) return;
        state->latest = next;
    }
    SetEvent(state->wake.get());
}

bool BackgroundLayer::TakeError()
{
    if (!startupError) return state && state->failed.exchange(false);
    startupError = false;
    return true;
}

}
