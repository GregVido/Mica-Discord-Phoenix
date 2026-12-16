#include "BackgroundLayer.h"
#include "BackgroundAsset.h"
#include "HostBlur.h"
#include "Launcher.h"

#include <d3d11.h>
#include <dcomp.h>
#include <winrt/base.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <thread>

namespace mica {
namespace {

using winrt::check_hresult;
using winrt::com_ptr;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct Request {
    HWND owner{};
    BackgroundStyle style{};
    std::array<uint32_t, AreaCount> strengths{};
    std::vector<BlurRegion> regions;
    bool operator==(Request const&) const = default;
};

// A sampling request must not create a wallpaper surface or depend on one.
struct CaptureTarget {
    HWND window{};
    DWORD pid{};
    bool operator==(CaptureTarget const&) const = default;

    bool Foreground() const
    {
        DWORD actual{};
        return window && window == GetForegroundWindow() && GetWindowThreadProcessId(window, &actual) &&
               actual == pid && IsWindowVisible(window) && !IsIconic(window);
    }
};

CaptureTarget CaptureFor(HWND owner, DWORD pid, Profile const& profile, std::span<BlurRegion const> regions)
{
    if (!owner || !pid || !profile.captureForProfileBlur || !profile.surfaceBlur[ProfileCard]) return {};
    for (auto const& region : regions) if (region.area == ProfileCard) return {};
    return {owner, pid};
}

struct CaptureWorker {
    std::optional<ProfileBackdrop> reader;
    uint64_t generation{};
    ULONGLONG nextPoll{};
    bool rejected{};
};

Request BuildRequest(HWND owner, Profile const& profile, std::span<BlurRegion const> regions)
{
    Request result;
    if (!owner) return result;
    bool const picture = profile.background.opacity && HasBackground(profile.background);
    if (picture) result.style = profile.background;
    // Paint broad surfaces first and put the profile above overlapping
    // controls. Avoid creating a compositor node for every repeated clip.
    constexpr std::array order{WindowBase, Servers, Channels, Chat, Members, TitleBar,
                               Account, Composer, Shadows, Controls, ProfileCard};
    for (auto area : order) {
        if (!profile.surfaceBlur[area]) continue;
        size_t const first = result.regions.size();
        for (auto const& region : regions) {
            if (region.area != area) continue;
            auto const& b = region.bounds;
            if (!(b.width > 0 && b.height > 0)) continue;
            if (std::find(result.regions.begin() + first, result.regions.end(), region) != result.regions.end()) continue;
            result.strengths[area] = std::min(profile.surfaceBlur[area], 40u);
            result.regions.push_back(region);
            // Bound the visual tree on unusually dense lists. Every other
            // surface, in particular the profile above it, has its own budget.
            if (result.regions.size() - first == (area == Controls ? 96 : 16)) break;
        }
    }
    if (picture || !result.regions.empty()) result.owner = owner;
    return result;
}

// Each patch reads the same texture as the wallpaper, including GIF frame
// updates. The inner clip leaves room for the Gaussian kernel. Only the
// rounded outer clip determines which pixels are visible on the panel.
class Patch {
public:
    Patch(IDCompositionDevice* device, IDCompositionVisual* parent)
    {
        check_hresult(device->CreateVisual(mask.put()));
        check_hresult(device->CreateVisual(filter.put()));
        check_hresult(device->CreateVisual(input.put()));
        check_hresult(device->CreateVisual(texture.put()));
        check_hresult(device->CreateRectangleClip(clip.put()));
        check_hresult(mask->SetClip(clip.get()));
        check_hresult(texture->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_LINEAR));
        check_hresult(input->AddVisual(texture.get(), FALSE, nullptr));
        check_hresult(filter->AddVisual(input.get(), FALSE, nullptr));
        check_hresult(mask->AddVisual(filter.get(), FALSE, nullptr));
        com_ptr<IDCompositionDevice3> effects;
        check_hresult(device->QueryInterface(IID_PPV_ARGS(effects.put())));
        check_hresult(effects->CreateGaussianBlurEffect(blur.put()));
        check_hresult(blur->SetBorderMode(D2D1_BORDER_MODE_HARD));
        check_hresult(filter->SetEffect(blur.get()));
        // With a null reference, FALSE puts the new child on top of all
        // siblings. The unfiltered wallpaper must remain below every patch.
        check_hresult(parent->AddVisual(mask.get(), FALSE, nullptr));
    }

    void Detach(IDCompositionVisual* parent) { check_hresult(parent->RemoveVisual(mask.get())); }

    void Update(BlurRegion const& region, float amount, D2D_RECT_F viewport, IDCompositionSurface* surface,
                D2D_MATRIX_3X2_F const& transform)
    {
        auto const& b = region.bounds;
        check_hresult(clip->SetLeft(b.x));
        check_hresult(clip->SetTop(b.y));
        check_hresult(clip->SetRight(b.x + b.width));
        check_hresult(clip->SetBottom(b.y + b.height));
        float const r = region.radius;
        check_hresult(clip->SetTopLeftRadiusX(r));
        check_hresult(clip->SetTopLeftRadiusY(r));
        check_hresult(clip->SetBottomLeftRadiusX(r));
        check_hresult(clip->SetBottomLeftRadiusY(r));
        check_hresult(clip->SetTopRightRadiusX(r));
        check_hresult(clip->SetTopRightRadiusY(r));
        check_hresult(clip->SetBottomRightRadiusX(r));
        check_hresult(clip->SetBottomRightRadiusY(r));
        auto const pad = std::ceil(3.f * amount);
        D2D_RECT_F const source{std::max(0.f, b.x - pad), std::max(0.f, b.y - pad),
                                std::min(viewport.right, b.x + b.width + pad),
                                std::min(viewport.bottom, b.y + b.height + pad)};
        check_hresult(input->SetClip(source));
        check_hresult(texture->SetContent(surface));
        check_hresult(texture->SetTransform(transform));
        check_hresult(blur->SetStandardDeviation(amount));
    }

private:
    com_ptr<IDCompositionVisual> mask, filter, input, texture;
    com_ptr<IDCompositionRectangleClip> clip;
    com_ptr<IDCompositionGaussianBlurEffect> blur;
};

// Phoenix draws its foreground on the upper DirectComposition layer. A
// disabled child sits below that layer and inherits clipping, movement,
// minimization and stacking from the client. It cannot receive clicks.
class Surface {
public:
    explicit Surface(HWND parent, bool image) : owner(parent)
    {
        if (image) InitializePicture();
        SetThreadDpiAwarenessContext(GetWindowDpiAwarenessContext(owner));
        child = CreateWindowExW(WS_EX_TRANSPARENT | WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE | WS_EX_NOPARENTNOTIFY,
                                L"STATIC", L"", WS_CHILD | WS_DISABLED, 0, 0, 1, 1, owner, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
        if (!child) winrt::throw_last_error();
    }

    void InitializePicture()
    {
        HRESULT result = E_FAIL;
        for (auto const driver : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
            result = D3D11CreateDevice(nullptr, driver, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                       nullptr, 0, D3D11_SDK_VERSION, gpu.put(), nullptr, context.put());
            if (SUCCEEDED(result)) break;
        }
        check_hresult(result);
        check_hresult(DCompositionCreateDevice3(gpu.as<IDXGIDevice>().get(), IID_PPV_ARGS(device.put())));
        check_hresult(device->CreateVisual(root.put()));
        check_hresult(device->CreateVisual(base.put()));
        check_hresult(device->CreateVisual(viewport.put()));
        check_hresult(device->CreateVisual(visual.put()));
        check_hresult(root->AddVisual(base.get(), FALSE, nullptr));
        check_hresult(base->AddVisual(viewport.get(), FALSE, nullptr));
        check_hresult(viewport->AddVisual(visual.get(), FALSE, nullptr));
        check_hresult(device->CreateEffectGroup(opacity.put()));
        check_hresult(root->SetEffect(opacity.get()));
        check_hresult(visual->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_LINEAR));
    }

    ~Surface()
    {
        host.reset();
        if (GetWindowThreadProcessId(child, nullptr) == GetCurrentThreadId()) DestroyWindow(child);
    }

    bool Current(HWND parent, bool image)
    {
        if (owner != parent || !IsWindow(child) || GetParent(child) != parent) return false;
        if (image != static_cast<bool>(device)) return false;
        if (!image) return true;
        auto const now = GetTickCount64();
        if (now < nextHealthCheck) return true;
        nextHealthCheck = now + 1000;
        BOOL valid{};
        return SUCCEEDED(device->CheckDeviceState(&valid)) && valid && SUCCEEDED(gpu->GetDeviceRemovedReason());
    }

    DWORD Update(Request const& request)
    {
        auto const& style = request.style;
        if (device && !target) {
            check_hresult(device->CreateTargetForHwnd(child, TRUE, target.put()));
            check_hresult(target->SetRoot(root.get()));
        }
        RECT area{};
        if (!IsWindowVisible(owner) || IsIconic(owner) || !GetClientRect(owner, &area) ||
            area.right <= 0 || area.bottom <= 0) return 150;
        bool const resized = width != area.right || height != area.bottom;
        bool const changed = style.asset != current.style.asset;
        bool const frameDue = frames && Clock::now() >= nextFrame;
        bool const edited = resized || current != request;
        if (!edited && !frameDue) return NextWake();
        if (device) {
            UpdatePicture(request, area, changed, edited, frameDue);
        } else {
            if (!host) host.emplace(child);
            host->Update(request.regions, request.strengths);
        }
        if (resized && !SetWindowPos(child, HWND_BOTTOM, 0, 0, area.right, area.bottom,
                                     SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW)) winrt::throw_last_error();
        width = area.right;
        height = area.bottom;
        if (edited) current = request;
        return NextWake();
    }

private:
    void UpdatePicture(Request const& request, RECT area, bool changed, bool edited, bool frameDue)
    {
        auto const& style = request.style;
        if (changed) {
            frames.emplace(BackgroundAssetPath(AppData() / L"backgrounds", style));
            Upload(frames->Pixels());
            if (frames->Animated()) nextFrame = Clock::now() + std::chrono::milliseconds(frames->DelayMs());
            else frames.reset();
        } else if (frameDue) {
            frames->Advance();
            Upload(frames->Pixels());
            auto const delay = std::chrono::milliseconds(frames->DelayMs());
            nextFrame += delay;
            // After a minimize or a slow frame, resume without a burst of uploads.
            if (auto now = Clock::now(); nextFrame <= now) nextFrame = now + delay;
        }
        if (edited) {
            D2D_RECT_F const clip{0, 0, static_cast<float>(area.right), static_cast<float>(area.bottom)};
            check_hresult(viewport->SetClip(clip));
            auto const fit = CenterBackground(static_cast<float>(imageWidth), static_cast<float>(imageHeight),
                                              static_cast<float>(area.right), static_cast<float>(area.bottom), style);
            D2D_MATRIX_3X2_F transform{};
            transform._11 = transform._22 = fit.scale;
            transform._31 = fit.x;
            transform._32 = fit.y;
            check_hresult(visual->SetTransform(transform));
            check_hresult(opacity->SetOpacity(std::min(style.opacity, 100u) / 100.f));

            auto const global = std::hypot(static_cast<float>(style.blur), static_cast<float>(request.strengths[WindowBase]));
            if (global > 0) {
                if (!blur) {
                    check_hresult(device.as<IDCompositionDevice3>()->CreateGaussianBlurEffect(blur.put()));
                    check_hresult(blur->SetBorderMode(D2D1_BORDER_MODE_HARD));
                }
                check_hresult(blur->SetStandardDeviation(global));
                check_hresult(base->SetEffect(blur.get()));
            } else if (blur) {
                check_hresult(base->SetEffect(nullptr));
            }
            size_t index{};
            for (auto const& region : request.regions) {
                if (region.area == WindowBase) continue;
                if (index == patches.size()) patches.emplace_back(device.get(), root.get());
                auto const strength = static_cast<float>(request.strengths[region.area]);
                patches[index++].Update(region, std::hypot(global, strength), clip, surface.get(), transform);
            }
            while (patches.size() > index) {
                patches.back().Detach(root.get());
                patches.pop_back();
            }
        }
        check_hresult(device->Commit());
    }

    DWORD NextWake() const
    {
        if (!frames) return 32;
        auto const remaining = std::chrono::ceil<std::chrono::milliseconds>(nextFrame - Clock::now());
        return static_cast<DWORD>(std::clamp(remaining, 1ms, 32ms).count());
    }

    // Keep one GPU surface across frames. No uploads are needed for slider edits.
    void Upload(BackgroundPixels const& image)
    {
        bool const allocate = !surface || image.width != imageWidth || image.height != imageHeight;
        if (allocate) {
            surface = nullptr;
            check_hresult(device->CreateSurface(image.width, image.height, DXGI_FORMAT_B8G8R8A8_UNORM,
                                                 DXGI_ALPHA_MODE_PREMULTIPLIED, surface.put()));
        }
        POINT origin{};
        com_ptr<IDXGISurface> destination;
        check_hresult(surface->BeginDraw(nullptr, IID_PPV_ARGS(destination.put()), &origin));
        auto const x = static_cast<UINT>(origin.x), y = static_cast<UINT>(origin.y);
        D3D11_BOX const box{x, y, 0, x + image.width, y + image.height, 1};
        context->UpdateSubresource(destination.as<ID3D11Texture2D>().get(), 0, &box,
                                   image.bgra.data(), image.width * 4, 0);
        destination = nullptr;
        check_hresult(surface->EndDraw());
        if (allocate) check_hresult(visual->SetContent(surface.get()));
        imageWidth = image.width;
        imageHeight = image.height;
    }

    HWND owner{}, child{};
    ULONGLONG nextHealthCheck{};
    LONG width{}, height{};
    UINT imageWidth{}, imageHeight{};
    Request current;
    std::optional<HostBlur> host;
    std::optional<BackgroundFrames> frames;
    Clock::time_point nextFrame{};
    com_ptr<ID3D11Device> gpu;
    com_ptr<ID3D11DeviceContext> context;
    com_ptr<IDCompositionDevice> device;
    com_ptr<IDCompositionTarget> target;
    com_ptr<IDCompositionVisual> root, base, viewport, visual;
    std::vector<Patch> patches;
    com_ptr<IDCompositionSurface> surface;
    com_ptr<IDCompositionGaussianBlurEffect> blur;
    com_ptr<IDCompositionEffectGroup> opacity;
};

}

struct BackgroundLayer::State {
    // The thread that owns the child must pump messages. Never wait for a
    // window callback, image decode or GPU upload on the rendering thread.
    winrt::handle wake{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    std::mutex mutex;
    Request latest;
    CaptureTarget requested, active;
    uint64_t generation{};
    std::shared_ptr<BackdropSample const> sample, candidate;
    std::atomic_bool failed{}, captureFailed{}, stopped{};
    std::jthread worker;

    State()
    {
        if (!wake) winrt::throw_last_error();
        worker = std::jthread([this](std::stop_token stop) {
            try { winrt::init_apartment(); }
            catch (...) { stopped = true; return; }
            try { Run(stop); }
            catch (...) { stopped = true; }
            HostBlur::ShutdownForCurrentThread();
            winrt::uninit_apartment();
        });
    }

    ~State()
    {
        worker.request_stop();
        SetEvent(wake.get());
    }

    // Called with mutex held. Invalidate synchronously, including a rapid
    // disable/re-enable that the worker could otherwise coalesce into one
    // request. No WGC or GPU work takes place under this lock.
    bool RefreshCapture(CaptureTarget target)
    {
        auto const foreground = target.Foreground() ? target : CaptureTarget{};
        if (requested == target && active == foreground) return false;
        requested = target;
        active = foreground;
        ++generation;
        sample.reset();
        candidate.reset();
        captureFailed = false;
        return true;
    }

    DWORD PollCapture(CaptureWorker& capture, std::stop_token stop)
    {
        CaptureTarget target;
        uint64_t ticket{};
        bool watching{};
        {
            std::scoped_lock lock(mutex);
            RefreshCapture(requested);
            target = active;
            ticket = generation;
            watching = requested.window != nullptr;
        }
        if (capture.generation != ticket) {
            capture.reader.reset();
            capture.generation = ticket;
            capture.nextPoll = 0;
            capture.rejected = false;
        }
        constexpr DWORD interval = 60;
        if (!target.window || stop.stop_requested()) return watching ? interval : INFINITE;
        auto const now = GetTickCount64();
        if (now < capture.nextPoll) return static_cast<DWORD>(std::min<ULONGLONG>(interval, capture.nextPoll - now));

        auto const current = [&] {
            std::scoped_lock lock(mutex);
            RefreshCapture(requested);
            return ticket == generation && !stop.stop_requested();
        };
        try {
            if (!capture.reader) {
                // Closing an old WGC session can take time. Recheck before
                // opening another one, then again before polling it.
                if (!current()) return 0;
                SetThreadDpiAwarenessContext(GetWindowDpiAwarenessContext(target.window));
                capture.reader.emplace(target.window, target.pid);
            }
            if (!current()) return 0;
            capture.reader->Poll();
            auto next = capture.reader->Latest();
            {
                std::scoped_lock lock(mutex);
                RefreshCapture(requested);
                if (ticket != generation || stop.stop_requested()) return 0;
                // Phoenix animates a profile for a fraction of a second
                // before its final layout can be identified. Hold back the
                // candidate so the banner cannot bleed into its own blur.
                if (!next || (candidate && (candidate->clientWidth != next->clientWidth ||
                                             candidate->clientHeight != next->clientHeight))) {
                    sample.reset();
                    candidate.reset();
                }
                if (candidate && GetTickCount64() - candidate->sampledAt >= 250)
                    sample = std::move(candidate);
                if (!candidate && next != sample) candidate = std::move(next);
            }
            capture.rejected = false;
            capture.nextPoll = GetTickCount64() + interval;
        } catch (...) {
            capture.reader.reset();
            std::scoped_lock lock(mutex);
            RefreshCapture(requested);
            if (ticket != generation) return 0;
            sample.reset();
            candidate.reset();
            if (!capture.rejected) captureFailed = true;
            capture.rejected = true;
            capture.nextPoll = GetTickCount64() + 5000;
        }
        return interval;
    }

    void Run(std::stop_token stop)
    {
        std::optional<Surface> surface;
        CaptureWorker capture;
        auto const event = wake.get();
        Request rejected;
        ULONGLONG retry{};
        while (!stop.stop_requested()) {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
            auto const captureWait = PollCapture(capture, stop);
            if (stop.stop_requested()) break;
            if (!captureWait) {
                capture.reader.reset(); // Request changed during graphics work.
                continue;
            }
            Request next;
            {
                std::scoped_lock lock(mutex);
                next = latest;
            }
            DWORD wait = INFINITE;
            if (!next.owner || !IsWindow(next.owner)) {
                surface.reset();
                rejected = {};
            } else if (rejected == next && GetTickCount64() < retry) {
                wait = 5000;
            } else {
                try {
                    bool const image = HasBackground(next.style);
                    if (!surface || !surface->Current(next.owner, image)) surface.emplace(next.owner, image);
                    wait = surface->Update(next);
                    rejected = {};
                } catch (...) {
                    surface.reset();
                    if (rejected != next) failed = true;
                    rejected = next;
                    retry = GetTickCount64() + 5000;
                    wait = 5000;
                }
            }
            if (MsgWaitForMultipleObjectsEx(1, &event, std::min(wait, captureWait), QS_ALLINPUT,
                                            MWMO_INPUTAVAILABLE) == WAIT_FAILED) winrt::throw_last_error();
        }
    }
};

BackgroundLayer::BackgroundLayer() = default;
BackgroundLayer::~BackgroundLayer() = default;

void BackgroundLayer::Update(HWND owner, Profile const& profile, std::span<BlurRegion const> regions, DWORD pid)
{
    auto const capture = CaptureFor(owner, pid, profile, regions);
    auto next = BuildRequest(owner, profile, regions);
    if (state && state->stopped) {
        state.reset();
        startupError = next.owner != nullptr;
        captureStartupError = capture.window != nullptr;
        retryAfter = GetTickCount64() + 5000;
    }
    if (!state) {
        if ((!next.owner && !capture.window) || GetTickCount64() < retryAfter) return;
        try { state = std::make_unique<State>(); }
        catch (...) {
            startupError = next.owner != nullptr;
            captureStartupError = capture.window != nullptr;
            retryAfter = GetTickCount64() + 5000;
            return;
        }
    }
    {
        std::scoped_lock lock(state->mutex);
        bool const changed = state->RefreshCapture(capture);
        if (!changed && state->latest == next) return;
        state->latest = std::move(next);
    }
    SetEvent(state->wake.get());
}

std::shared_ptr<BackdropSample const> BackgroundLayer::Sample() const
{
    if (!state || state->stopped) return {};
    std::scoped_lock lock(state->mutex);
    if (state->RefreshCapture(state->requested)) SetEvent(state->wake.get());
    return state->sample;
}

bool BackgroundLayer::TakeCaptureError()
{
    if (!captureStartupError) return state && state->captureFailed.exchange(false);
    captureStartupError = false;
    return true;
}

bool BackgroundLayer::TakeError()
{
    if (!startupError) return state && state->failed.exchange(false);
    startupError = false;
    return true;
}

}
