#include "PhoenixRenderer.h"
#include "BackgroundLayer.h"
#include "Frost.h"
#include "ProfileBackdrop.h"
#include "HomeIcon.h"
#include "Launcher.h"
#include "PhoenixLayout.h"
#include "PhoenixScene.h"
#include "WindowRepaint.h"

#include <windows.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <dxgi1_6.h>
#include <winrt/base.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <cwctype>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace mica {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr uint32_t CompositionHwnd = 0x10;
constexpr uint32_t CompositionTopmost = 0x18;

template <typename T>
bool Read(HANDLE process, uintptr_t address, T& result)
{
    SIZE_T size{};
    return ReadProcessMemory(process, reinterpret_cast<void const*>(address), &result, sizeof(result), &size) &&
           size == sizeof(result);
}

template <typename T>
bool Write(HANDLE process, uintptr_t address, T const& value)
{
    SIZE_T size{};
    return WriteProcessMemory(process, reinterpret_cast<void*>(address), &value, sizeof(value), &size) &&
           size == sizeof(value);
}

struct ScopedWindow {
    HWND handle{};
    ~ScopedWindow() { if (handle) DestroyWindow(handle); }
};

struct CompositionProbe {
    uint32_t setRootRva{};
    std::array<uint8_t, 16> entry{};
};

CompositionProbe ProbeComposition()
{
    // The documented COM vtable supplies the entry point even when Windows relocates its implementation.
    ScopedWindow window{CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1,
                                       nullptr, nullptr, GetModuleHandleW(nullptr), nullptr)};
    winrt::com_ptr<IDCompositionDesktopDevice> device;
    winrt::com_ptr<IDCompositionTarget> lower, upper;
    if (!window.handle || FAILED(DCompositionCreateDevice2(nullptr, IID_PPV_ARGS(device.put()))) ||
        FAILED(device->CreateTargetForHwnd(window.handle, FALSE, lower.put())) ||
        FAILED(device->CreateTargetForHwnd(window.handle, TRUE, upper.put()))) return {};

    auto const local = GetCurrentProcess();
    auto const lowerObject = reinterpret_cast<uintptr_t>(lower.get());
    auto const upperObject = reinterpret_cast<uintptr_t>(upper.get());
    HWND lowerWindow{}, upperWindow{};
    BOOL lowerTopmost{}, upperTopmost{};
    uintptr_t table{}, entry{};
    if (!Read(local, lowerObject + CompositionHwnd, lowerWindow) || lowerWindow != window.handle ||
        !Read(local, upperObject + CompositionHwnd, upperWindow) || upperWindow != window.handle ||
        !Read(local, lowerObject + CompositionTopmost, lowerTopmost) || lowerTopmost ||
        !Read(local, upperObject + CompositionTopmost, upperTopmost) || upperTopmost != TRUE ||
        !Read(local, lowerObject, table) || !Read(local, table + 3 * sizeof(uintptr_t), entry)) return {};

    HMODULE const dcomp = GetModuleHandleW(L"dcomp.dll");
    HMODULE module{};
    if (!dcomp || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                      reinterpret_cast<wchar_t const*>(entry), &module) || module != dcomp) return {};
    CompositionProbe probe;
    auto const rva = entry - reinterpret_cast<uintptr_t>(dcomp);
    if (rva > UINT32_MAX || !Read(local, entry, probe.entry)) return {};
    probe.setRootRva = static_cast<uint32_t>(rva);
    return probe;
}

bool IsHdr(HWND window)
{
    auto const monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    winrt::com_ptr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.put())))) return true;
    for (UINT i = 0;; ++i) {
        winrt::com_ptr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(i, adapter.put()))) break;
        for (UINT j = 0;; ++j) {
            winrt::com_ptr<IDXGIOutput> output;
            if (FAILED(adapter->EnumOutputs(j, output.put()))) break;
            DXGI_OUTPUT_DESC base{};
            if (FAILED(output->GetDesc(&base)) || base.Monitor != monitor) continue;
            auto const advanced = output.try_as<IDXGIOutput6>();
            DXGI_OUTPUT_DESC1 description{};
            if (!advanced || FAILED(advanced->GetDesc1(&description))) return true;
            return description.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
        }
    }
    return true;
}

struct Backdrop {
    Material material{Material::Solid};
    bool keepVisible{};
    bool foreground{};
    bool operator==(Backdrop const&) const = default;
};

Backdrop DescribeBackdrop(HWND window, Material material, bool keepVisible)
{
    keepVisible = keepVisible && material != Material::Solid;
    return {material, keepVisible, keepVisible && GetForegroundWindow() == window};
}

bool SetBackdrop(HWND window, Backdrop backdrop, Backdrop const* previous, bool extend)
{
    if (extend) {
        MARGINS const margins{-1, -1, -1, -1};
        winrt::check_hresult(DwmExtendFrameIntoClientArea(window, &margins));
        auto const style = GetWindowLongPtrW(window, GWL_STYLE);
        SetLastError(0);
        if (!SetWindowLongPtrW(window, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_CAPTION)) && GetLastError()) {
            winrt::throw_last_error();
        }
        if (!SetWindowPos(window, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE |
                          SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS)) winrt::throw_last_error();
        BOOL const dark = TRUE;
        DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    }
    if (!previous || previous->material != backdrop.material) {
        auto const value = static_cast<DWM_SYSTEMBACKDROP_TYPE>(backdrop.material);
        winrt::check_hresult(DwmSetWindowAttribute(window, DWMWA_SYSTEMBACKDROP_TYPE, &value, sizeof(value)));
    }
    if (!backdrop.keepVisible && (!previous || !previous->keepVisible)) return true;
    // WM_NCACTIVATE updates only the frame's appearance. Input focus stays with the current app.
    auto const active = backdrop.keepVisible || GetForegroundWindow() == window;
    return SendMessageTimeoutW(window, WM_NCACTIVATE, active, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 250, nullptr) != 0;
}

bool SetFrameStyle(HWND window, FrameStyle const& frame)
{
    COLORREF border = DWMWA_COLOR_DEFAULT;
    if (frame.border == BorderMode::Hidden) border = DWMWA_COLOR_NONE;
    if (frame.border == BorderMode::Custom) {
        border = RGB((frame.borderRgb >> 16) & 255, (frame.borderRgb >> 8) & 255, frame.borderRgb & 255);
    }

    auto corners = DWMWCP_DEFAULT;
    switch (frame.corners) {
    case CornerMode::Square: corners = DWMWCP_DONOTROUND; break;
    case CornerMode::Small: corners = DWMWCP_ROUNDSMALL; break;
    case CornerMode::Rounded: corners = DWMWCP_ROUND; break;
    default: break;
    }
    auto const borderResult = DwmSetWindowAttribute(window, DWMWA_BORDER_COLOR, &border, sizeof(border));
    auto const cornerResult = DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    return SUCCEEDED(borderResult) && SUCCEEDED(cornerResult);
}

// Some window APIs send synchronous messages. The debug loop must be able to resume
// the target while such a window operation is in progress.
class WindowEffects {
public:
    struct Result { HWND window; Backdrop backdrop; bool success; bool appearanceAccepted; };
    void SetPreviewBlocked(bool blocked) { previewBlocked = blocked; }
    bool TakeDeferredPreview() { return previewDeferred.exchange(false); }

    void Submit(HWND window, std::optional<Backdrop> backdrop, PaintRequest repaint, std::optional<FrameStyle> frame = {})
    {
        {
            std::scoped_lock lock(mutex);
            if (!pending || pending->window != window) pending = Work{window};
            if (backdrop) pending->backdrop = backdrop;
            if (frame) pending->frame = frame;
            pending->repaint = std::max(pending->repaint, repaint);
        }
        ready.notify_one();
    }

    std::optional<Result> TakeResult()
    {
        std::scoped_lock lock(mutex);
        return std::exchange(result, std::nullopt);
    }

    HWND TakeFrameError()
    {
        std::scoped_lock lock(mutex);
        return std::exchange(frameError, nullptr);
    }

private:
    struct Work {
        HWND window;
        std::optional<Backdrop> backdrop;
        std::optional<FrameStyle> frame;
        PaintRequest repaint{};
    };

    void Run(std::stop_token stop)
    {
        HWND extended{};
        Backdrop current;
        for (;;) {
            std::unique_lock lock(mutex);
            if (!ready.wait(lock, stop, [this] { return pending.has_value(); }) || stop.stop_requested()) return;
            auto const job = *pending;
            pending.reset();
            lock.unlock();
            if (!IsWindow(job.window)) continue;
            std::optional<Result> finished;
            if (job.backdrop) {
                try {
                    auto const sameWindow = job.window == extended;
                    auto const accepted = SetBackdrop(job.window, *job.backdrop, sameWindow ? &current : nullptr, !sameWindow);
                    extended = job.window;
                    current = *job.backdrop;
                    finished = Result{job.window, *job.backdrop, true, accepted};
                } catch (winrt::hresult_error const&) {
                    finished = Result{job.window, *job.backdrop, false, false};
                }
            }
            auto const frameRejected = job.frame && !SetFrameStyle(job.window, *job.frame);
            if (!RequestRepaint(job.window, job.repaint, previewBlocked) && job.repaint == PaintRequest::Preview)
                previewDeferred = true;
            if (finished || frameRejected) {
                lock.lock();
                if (finished) result = finished;
                if (frameRejected) frameError = job.window;
            }
        }
    }

    std::mutex mutex;
    std::condition_variable_any ready;
    std::optional<Work> pending;
    std::optional<Result> result;
    std::atomic_bool previewBlocked{};
    std::atomic_bool previewDeferred{};
    HWND frameError{};
    std::jthread thread{[this](std::stop_token stop) { Run(stop); }};
};

bool IsPhoenixWindow(HWND window)
{
    wchar_t name[32]{};
    return GetClassNameW(window, name, static_cast<int>(std::size(name))) && std::wstring_view(name) == L"Zed::Window";
}

struct WindowSearch { DWORD pid; HWND window{}; bool phoenix{}; };

BOOL CALLBACK FindWindowForPid(HWND window, LPARAM parameter)
{
    auto& search = *reinterpret_cast<WindowSearch*>(parameter);
    DWORD pid{};
    GetWindowThreadProcessId(window, &pid);
    if (pid != search.pid || !IsWindowVisible(window) || GetWindow(window, GW_OWNER)) return TRUE;
    if (search.phoenix && !IsPhoenixWindow(window)) return TRUE;
    search.window = window;
    return FALSE;
}

PROCESS_INFORMATION Start(std::filesystem::path const& executable, DWORD flags)
{
    auto command = L"\"" + executable.native() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, flags,
                        nullptr, executable.parent_path().c_str(), &startup, &process)) winrt::throw_last_error();
    return process;
}

void RunWindowOnly(DWORD pid, HANDLE process, Profile profile, LiveProfile& live, RenderStatus const& status)
{
    status(L"Window effects only · Native surfaces are unavailable for this Discord installation.");
    HWND previous{};
    Backdrop current;
    std::optional<FrameStyle> currentFrame;
    while (WaitForSingleObject(process, 150) == WAIT_TIMEOUT) {
        if (auto changed = live.Read()) profile = *changed;
        WindowSearch search{pid};
        EnumWindows(FindWindowForPid, reinterpret_cast<LPARAM>(&search));
        if (!search.window) continue;
        auto const material = profile.hdr == HdrPolicy::Solid || (profile.hdr == HdrPolicy::Automatic && IsHdr(search.window))
                            ? Material::Solid : profile.material;
        auto const backdrop = DescribeBackdrop(search.window, material, profile.keepBackdropInBackground);
        if (search.window != previous || current != backdrop) {
            try {
                if (!SetBackdrop(search.window, backdrop, search.window == previous ? &current : nullptr, false)) {
                    status(L"Window effects only · Windows rejected the background setting.", RenderPhase::WindowOnly);
                } else {
                    status(L"Window effects only · Native surfaces are unavailable for this Discord installation.", RenderPhase::WindowOnly);
                }
            }
            catch (winrt::hresult_error const&) { status(L"Phoenix opened with its default appearance. Windows rejected the backdrop."); }
            currentFrame.reset();
            previous = search.window;
            current = backdrop;
        }
        if (currentFrame != profile.frame) {
            currentFrame = profile.frame;
            if (!SetFrameStyle(search.window, profile.frame)) {
                status(L"Windows did not apply the window border or corners.");
            }
        }
    }
}

enum class Point { Window, LowerRoot, Draw, Prepare, Restore };

struct Breakpoint { Point point{}; uintptr_t address{}; };

struct PaintList {
    uintptr_t address;
    size_t length;
    bool operator==(PaintList const&) const = default;
};

constexpr size_t MaxSceneQuads = 4096;

// All paints are local copies. Only the read-only view is selected for
// preparation. Neither the original storage nor textures are changed.
template <class Paint, size_t Limit>
struct PaintSurface {
    static constexpr size_t Capacity = Limit;
    static constexpr DWORD Bytes = Capacity * sizeof(Paint);

    winrt::handle mapping;
    Paint* pixels{};
    void* view{};
    HANDLE client{};
    uintptr_t activeList{};
    PaintList original{}, frame{};

    ~PaintSurface()
    {
        if (pixels) UnmapViewOfFile(pixels);
        if (view && !activeList) UnmapViewOfFile2(client, view, 0);
    }

    bool Prepare(HANDLE process, uintptr_t list, PaintList source, std::span<Paint const> painted)
    {
        if (activeList || painted.size() < source.length || painted.size() > Capacity) return false;
        if (!mapping) {
            client = process;
            mapping.attach(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, Bytes, nullptr));
            if (!mapping) return false;
            pixels = static_cast<Paint*>(MapViewOfFile(mapping.get(), FILE_MAP_WRITE, 0, 0, Bytes));
            if (pixels) view = MapViewOfFile2(mapping.get(), client, 0, nullptr, Bytes, 0, PAGE_READONLY);
        }
        if (!view) return false;
        std::memcpy(pixels, painted.data(), painted.size_bytes());
        original = source;
        frame = {reinterpret_cast<uintptr_t>(view), painted.size()};
        if (!Write(client, list, frame)) return false;
        activeList = list;
        return true;
    }

    void Restore() noexcept
    {
        PaintList current{};
        if (!activeList || !Read(client, activeList, current)) return;
        if (current == frame && !Write(client, activeList, original)) return;
        if (current == frame || current.address != frame.address) activeList = 0;
    }
};

constexpr size_t MaxGlassQuads = 2200;
using HomeImageSurface = PaintSurface<SceneQuad, MaxSceneQuads + MaxGlassQuads + MaxGradientQuads + HomeImageSide * HomeImageSide>;
using ArtworkSurface = PaintSurface<SceneBitmap, 1024>;
using BubbleSurface = PaintSurface<SceneQuad, 256>;
using ArrowSurface = PaintSurface<SceneSymbol, 1024>;

struct SceneVector {
    size_t capacity;
    PaintList items;

    constexpr bool Valid(size_t limit, size_t reservedLimit = 0) const
    {
        return items.length && items.length <= limit && items.length <= capacity &&
               capacity <= (reservedLimit ? reservedLimit : limit) &&
               items.address >= 0x10000 && items.address % alignof(uint32_t) == 0;
    }
};
static_assert(sizeof(SceneVector) == 24);

// Phoenix may keep storage from an earlier image-heavy scene for the entire
// session. Only the live entries are copied into the artwork surface.
constexpr size_t MaxArtworkReservation = 65536;
static_assert(SceneVector{2048, {0x10000, 72}}.Valid(ArtworkSurface::Capacity, MaxArtworkReservation));
static_assert(!SceneVector{2048, {0x10000, 1025}}.Valid(ArtworkSurface::Capacity, MaxArtworkReservation));

template<class T>
bool ReadPaints(HANDLE process, PaintList list, std::vector<T>& paints)
{
    paints.resize(list.length);
    auto const bytes = paints.size() * sizeof(T);
    SIZE_T read{};
    return ReadProcessMemory(process, reinterpret_cast<void const*>(list.address),
                             paints.data(), bytes, &read) && read == bytes;
}

// A card must never sample itself. Retain the last reduced window image
// from before it opened, then discard it when the card or permission ends.
struct CardGlass {
    std::shared_ptr<BackdropSample const> frozen;
    std::vector<SceneQuad> cells;
    BlurRegion previous{};
    uint32_t strength{}, fallback{}, order{};
    bool open{};

    void Paint(std::vector<SceneQuad>& scene, std::span<BlurRegion const> regions,
               Profile const& profile, BackgroundLayer const& background)
    {
        auto const card = std::ranges::find(regions, ProfileCard, &BlurRegion::area);
        auto const amount = profile.surfaceBlur[ProfileCard];
        if (card == regions.end() || !profile.captureForProfileBlur || !amount) {
            if (open) *this = {};
            return;
        }
        if (!open) {
            open = true;
            auto image = background.Sample();
            // Windows can stop delivering frames while a context menu is
            // stationary. Losing focus, changing windows or revoking consent
            // already invalidates this generation of samples immediately.
            if (image && GetTickCount64() - image->sampledAt < 15000) frozen = std::move(image);
        }
        if (!frozen) return;
        auto const bounds = scene.front().bounds;
        if (std::abs(bounds.width - frozen->clientWidth) > 2 || std::abs(bounds.height - frozen->clientHeight) > 2) {
            frozen.reset();
            cells.clear();
            return;
        }
        if (!card->source || card->source >= scene.size()) return;
        auto const available = MaxGlassQuads;
        auto const tint = profile.palette[Chat].rgb;
        auto const layer = scene[card->source].order;
        if (strength != amount || *card != previous || cells.size() > available || fallback != tint || order != layer) {
            auto const grid = FrostColors(frozen->bgra, frozen->width, frozen->height, bounds, card->bounds,
                                          amount, tint, available);
            cells = ProfileGlass(grid, *card, layer);
            previous = *card;
            strength = amount;
            order = layer;
            fallback = tint;
        }
        scene.insert(scene.begin() + card->source, cells.begin(), cells.end());
    }
};

class SceneSession {
public:
    SceneSession(PhoenixLayout layout, CompositionProbe probe, PROCESS_INFORMATION child,
                 Profile const& initial, LiveProfile& live, RenderStatus const& status, HandoffRecovery* handoff = nullptr)
        : layout(layout), probe(probe), process(child.hProcess), initialThread(child.hThread), pid(child.dwProcessId),
          profile(initial), startProfile(initial), live(live), status(status), handoff(handoff) {}

    void Run()
    {
        status(L"Starting Discord Phoenix with the native renderer…");
        DEBUG_EVENT event{};
        while (true) {
            if (!WaitForDebugEventEx(&event, 50)) {
                if (GetLastError() != ERROR_SEM_TIMEOUT) winrt::throw_last_error();
                Refresh();
                continue;
            }
            DWORD result = DBG_CONTINUE;
            bool const finished = event.dwDebugEventCode == EXIT_PROCESS_DEBUG_EVENT;
            try { result = Handle(event); }
            catch (...) {
                ClearRegisters();
                Restore();
                ContinueDebugEvent(event.dwProcessId, event.dwThreadId, DBG_CONTINUE);
                DebugActiveProcessStop(pid);
                throw;
            }
            if (!ContinueDebugEvent(event.dwProcessId, event.dwThreadId, result)) winrt::throw_last_error();
            if (finished) return;
            Refresh();
        }
    }

private:
    DWORD Handle(DEBUG_EVENT const& event)
    {
        switch (event.dwDebugEventCode) {
        case CREATE_PROCESS_DEBUG_EVENT: {
            winrt::handle image{event.u.CreateProcessInfo.hFile};
            base = reinterpret_cast<uintptr_t>(event.u.CreateProcessInfo.lpBaseOfImage);
            IMAGE_DOS_HEADER dos{};
            IMAGE_NT_HEADERS64 nt{};
            if (!Read(process.get(), base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
                !Read(process.get(), base + dos.e_lfanew, nt) || nt.Signature != IMAGE_NT_SIGNATURE ||
                nt.FileHeader.TimeDateStamp != layout.timestamp || nt.OptionalHeader.SizeOfImage != layout.imageSize) {
                throw winrt::hresult_error(E_FAIL, L"Discord updated during launch. Open the shortcut again.");
            }
            Configure(false);
            AddThread(event.dwThreadId);
            break;
        }
        case CREATE_THREAD_DEBUG_EVENT: AddThread(event.dwThreadId); break;
        case EXIT_THREAD_DEBUG_EVENT: threads.erase(event.dwThreadId); break;
        case LOAD_DLL_DEBUG_EVENT: LoadModule(event.u.LoadDll); break;
        case EXCEPTION_DEBUG_EVENT: return Exception(event.dwThreadId, event.u.Exception);
        default: break;
        }
        return DBG_CONTINUE;
    }

    void LoadModule(LOAD_DLL_DEBUG_INFO const& info)
    {
        winrt::handle file{info.hFile};
        if (!probe.setRootRva || !file) return;
        wchar_t name[1024]{};
        auto const length = GetFinalPathNameByHandleW(file.get(), name, static_cast<DWORD>(std::size(name)), 0);
        if (!length || length >= std::size(name) || _wcsicmp(std::filesystem::path(name).filename().c_str(), L"dcomp.dll") != 0) return;
        auto const candidate = reinterpret_cast<uintptr_t>(info.lpBaseOfDll) + probe.setRootRva;
        std::array<uint8_t, 16> entry{};
        if (Read(process.get(), candidate, entry) && entry == probe.entry) lowerRoot = candidate;
    }

    void Configure(bool waitingForComposition)
    {
        auto const next = waitingForComposition ? Breakpoint{Point::LowerRoot, lowerRoot}
            : Breakpoint{Point::Window, layout.windowEntry ? base + layout.windowEntry : 0};
        slots = {{next, {Point::Draw, base + layout.draw}, {Point::Prepare, base + layout.prepare}, {Point::Restore, base + layout.restore}}};
    }

    void UpdateThreadBreakpoints(bool waitingForComposition, DWORD caller)
    {
        Configure(waitingForComposition);
        for (auto const& [id, thread] : threads) if (id != caller) ConfigureThread(thread.get());
    }

    void SetRegisters(CONTEXT& context) const
    {
        context.Dr0 = slots[0].address;
        context.Dr1 = slots[1].address;
        context.Dr2 = slots[2].address;
        context.Dr3 = slots[3].address;
        context.Dr7 = 0;
        for (size_t i = 0; i < slots.size(); ++i) if (slots[i].address) context.Dr7 |= 1ull << (2 * i);
        context.Dr6 &= ~0xFull;
    }

    void ConfigureThread(HANDLE thread) const
    {
        CONTEXT context{};
        context.ContextFlags = CONTEXT_DEBUG_REGISTERS;
        if (!GetThreadContext(thread, &context)) winrt::throw_last_error();
        SetRegisters(context);
        if (!SetThreadContext(thread, &context)) winrt::throw_last_error();
    }

    void AddThread(DWORD id)
    {
        winrt::handle thread{OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, id)};
        if (!thread) winrt::throw_last_error();
        ConfigureThread(thread.get());
        threads.emplace(id, std::move(thread));
    }

    void ClearRegisters() noexcept
    {
        slots = {};
        for (auto const& [id, thread] : threads) {
            try { ConfigureThread(thread.get()); } catch (...) {}
        }
    }

    void RefreshWindowThread(HWND target) const
    {
        // A thread attached while Windows is starting it can lose its debug registers
        // when the loader restores its initial context. Rearm before requesting a frame.
        auto const id = GetWindowThreadProcessId(target, nullptr);
        auto const thread = threads.find(id);
        if (thread == threads.end()) return;
        auto const handle = thread->second.get();
        if (SuspendThread(handle) == static_cast<DWORD>(-1)) return;
        CONTEXT context{};
        context.ContextFlags = CONTEXT_DEBUG_REGISTERS;
        if (GetThreadContext(handle, &context)) {
            SetRegisters(context);
            SetThreadContext(handle, &context);
        }
        ResumeThread(handle);
    }

    DWORD Exception(DWORD id, EXCEPTION_DEBUG_INFO const& info)
    {
        auto const code = info.ExceptionRecord.ExceptionCode;
        if (code == EXCEPTION_BREAKPOINT && initialBreak) {
            initialBreak = false;
            // The attach handshake may restore the thread contexts reported at process creation.
            // Set the current breakpoints again while all threads are stopped at the initial break.
            for (auto const& [tid, thread] : threads) ConfigureThread(thread.get());
            return DBG_CONTINUE;
        }
        if (code != EXCEPTION_SINGLE_STEP || !info.dwFirstChance) return DBG_EXCEPTION_NOT_HANDLED;
        auto const thread = threads.find(id);
        auto const address = reinterpret_cast<uintptr_t>(info.ExceptionRecord.ExceptionAddress);
        auto const slot = std::ranges::find(slots, address, &Breakpoint::address);
        if (thread == threads.end() || slot == slots.end() || !address) return DBG_EXCEPTION_NOT_HANDLED;
        CONTEXT context{};
        context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER | CONTEXT_DEBUG_REGISTERS;
        if (!GetThreadContext(thread->second.get(), &context)) winrt::throw_last_error();
        auto const point = slot->point;
        switch (point) {
        case Point::Window: SelectWindow(context, id); break;
        case Point::LowerRoot: FilterRoot(context, id); break;
        case Point::Draw: Draw(context); break;
        case Point::Prepare: Prepare(context, id); break;
        case Point::Restore: if (restoreThread == id) Restore(); break;
        }
        // Resume at the original instruction without triggering its execution breakpoint twice.
        context.EFlags |= 0x10000;
        SetRegisters(context);
        if (!SetThreadContext(thread->second.get(), &context)) winrt::throw_last_error();
        return DBG_CONTINUE;
    }

    bool PhoenixWindow(HWND candidate) const
    {
        DWORD owner{};
        return candidate && GetWindowThreadProcessId(candidate, &owner) && owner == pid &&
               IsPhoenixWindow(candidate);
    }

    bool TrackWindow(HWND candidate, bool initializing = false)
    {
        if (window && candidate == window && IsWindow(window)) return true;
        if (!PhoenixWindow(candidate) || GetWindow(candidate, GW_OWNER) ||
            (IsWindowVisible(window) && (colored || (!initializing && !IsWindowVisible(candidate))))) return false;
        if (window) background.Update(nullptr, profile, {}, 0);
        window = candidate;
        homeTile.reset();
        homeKey = {};
        homeRecovery = {};
        blurRegions.clear();
        glass = {};
        overlays = {};
        refreshPending = false;
        effects.SetPreviewBlocked(false);
        renderer = 0;
        requested.reset();
        requestedFrame.reset();
        hdrProtected = profile.hdr == HdrPolicy::Automatic && IsHdr(window);
        translucent = lowerHidden = colored = framed = backdropFailed = false;
        renderedRevision = announcedRevision = 0;
        return true;
    }

    void SelectWindow(CONTEXT& context, DWORD caller)
    {
        ++windowCalls;
        auto const candidate = reinterpret_cast<HWND>(context.Rdi);
        if (!TrackWindow(candidate, true)) return;
        translucent = lowerRoot && profile.material != Material::Solid && profile.hdr != HdrPolicy::Solid && !hdrProtected;
        if (translucent) {
            auto const stackField = context.Rbp + layout.frameHostOffset;
            auto const empty = UINT64_MAX;
            if (!Write(process.get(), stackField, empty)) winrt::throw_last_error();
            context.Rip = base + layout.withoutFrameHost;
        }
        UpdateThreadBreakpoints(translucent, caller);
    }

    void FilterRoot(CONTEXT& context, DWORD caller)
    {
        HWND target{};
        BOOL topmost{};
        if (translucent && Read(process.get(), context.Rcx + CompositionHwnd, target) && target == window &&
            Read(process.get(), context.Rcx + CompositionTopmost, topmost) && !topmost) {
            context.Rdx = 0;
            lowerHidden = true;
            // Look for any replacement window after the lower visual has been removed.
            UpdateThreadBreakpoints(false, caller);
        }
    }

    void Draw(CONTEXT& context)
    {
        ++drawCalls;
        HWND target{};
        if (!Read(process.get(), context.Rcx + layout.rendererWindowOffset, target)) return;
        if (!TrackWindow(target)) return;
        renderer = context.Rcx;
        if (translucent) context.R8 = 2;
    }

    void PaintArrows(uintptr_t sceneList, std::span<SceneRect const> bodies, ArrowSurface& surface)
    {
        if (bodies.empty()) return;
        auto const list = sceneList + 3 * sizeof(SceneVector);
        SceneVector icons{};
        if (!Read(process.get(), list - sizeof(size_t), icons) || !icons.Valid(ArrowSurface::Capacity) ||
            !ReadPaints(process.get(), icons.items, symbols) || !TintTooltipArrows(symbols, bodies, profile)) return;
        surface.Prepare(process.get(), list, icons.items, symbols);
    }

    // Each fading popup has its own scene until Phoenix promotes it to the
    // main list. An outgoing and incoming tooltip can be present together.
    bool PaintBubbles(uintptr_t scene)
    {
        if (!layout.layerOffset || !layout.layerStride) return false;
        SceneVector layers{};
        if (!Read(process.get(), scene + layout.layerOffset - sizeof(size_t), layers) ||
            !layers.Valid(64) || layers.items.length > bubbles.size()) return false;
        bool found{};
        for (size_t i = 0; i < layers.items.length; ++i) {
            auto const list = layers.items.address + i * layout.layerStride + layout.sceneQuadsOffset;
            SceneVector layer{};
            if (!Read(process.get(), list - sizeof(size_t), layer) || !layer.Valid(BubbleSurface::Capacity) ||
                layer.items.length < 5 || !ReadPaints(process.get(), layer.items, bubblePaints) ||
                !TintTooltipLayer(bubblePaints, profile)) continue;
            found = true;
            if (bubbles[i].Prepare(process.get(), list, layer.items, bubblePaints))
                PaintArrows(list, {&bubblePaints.front().bounds, 1}, arrows[i]);
        }
        return found;
    }

    std::optional<SceneRect> PaintHome(uintptr_t sceneList)
    {
        auto const pixels = homeImage.Pixels();
        if (pixels.empty() || !layout.layerOffset) return {};
        // GPUI orders the paint vectors as quads, paths, underlines,
        // monochrome, subpixel and finally polychrome artwork.
        auto const list = sceneList + 5 * sizeof(SceneVector);
        SceneVector art{};
        if (!Read(process.get(), list - sizeof(size_t), art) ||
            !art.Valid(ArtworkSurface::Capacity, MaxArtworkReservation) ||
            !ReadPaints(process.get(), art.items, artwork)) return {};
        auto const position = std::ranges::find_if(modified, [&](SceneQuad const& q) {
            return q.order > modified.front().order;
        }) - modified.begin();
        auto const before = modified.size();
        auto const tile = PaintNativeHome(modified, artwork, profile, pixels, &homeKey);
        if (!tile) return {};
        if (modified.size() <= HomeImageSurface::Capacity &&
            homeArtwork.Prepare(process.get(), list, art.items, artwork)) return tile;
        auto const first = modified.begin() + position;
        modified.erase(first, first + (modified.size() - before));
        return {};
    }

    void Prepare(CONTEXT const& context, DWORD id)
    {
        ++prepareCalls;
        if (!context.R8) return;
        if (context.Rdx != renderer || !IsWindow(window)) {
            HWND target{};
            if (!Read(process.get(), context.Rdx + layout.rendererWindowOffset, target) || !TrackWindow(target)) return;
            renderer = context.Rdx;
        }
        if (imageSurface.activeList || homeArtwork.activeList || rootArrows.activeList ||
            std::ranges::any_of(arrows, [](auto const& a) { return a.activeList; }) ||
            std::ranges::any_of(bubbles, [](auto const& b) { return b.activeList; })) return;
        PaintList list{};
        auto const sceneList = context.R8 + layout.sceneQuadsOffset;
        if (!Read(process.get(), sceneList, list) || !list.address || !list.length ||
            list.length > MaxSceneQuads || !ReadPaints(process.get(), list, modified)) return;
        auto const scale = std::max(GetDpiForWindow(window), 96u) / 96.0f;
        if (!TintScene(modified, profile, scale, !translucent || !lowerHidden, &overlays, &blurRegions,
                       layout.layerOffset != 0)) return;
        restoreThread = id;
        if (PaintBubbles(context.R8)) overlays.visible = overlays.transient = true;
        PaintArrows(sceneList, overlays.tooltipBodies, rootArrows);
        effects.SetPreviewBlocked(overlays.BlocksPreview());
        glass.Paint(modified, blurRegions, profile, background);
        bool const hadHome = homeTile.has_value();
        homeTile = PaintHome(sceneList);
        if (!imageSurface.Prepare(process.get(), sceneList, list, modified)) {
            Restore();
            homeTile.reset();
            homeRecovery.Observe(hadHome, false, Clock::now());
            return;
        }
        homeRecovery.Observe(hadHome, homeTile.has_value(), Clock::now());
        colored = true;
        renderedRevision = profileRevision;
    }

    void Restore() noexcept
    {
        imageSurface.Restore();
        homeArtwork.Restore();
        rootArrows.Restore();
        for (auto& arrow : arrows) arrow.Restore();
        for (auto& bubble : bubbles) bubble.Restore();
    }

    void RecoverHandoff(Clock::time_point now)
    {
        if (!handoff || now < nextRecoveryCheck) return;
        nextRecoveryCheck = now + 500ms;
        if (handoff->closing) {
            if (now >= closeDeadline) {
                // Discord Development can hide in the tray in response to WM_CLOSE.
                auto const quitInTray = std::exchange(handoff->quitInTray, {});
                if (quitInTray && handoff->canRestart() && quitInTray()) {
                    closeDeadline = now + 3s;
                    return;
                }
                handoff->closing = false;
                handoff = nullptr;
            }
            return;
        }
        bool const opaque = profile.material == Material::Solid || profile.hdr == HdrPolicy::Solid || hdrProtected;
        if (framed || (colored && (opaque || lowerHidden)) || backdropFailed || now >= started + 75s) {
            handoff = nullptr;
            return;
        }
        if (!handoff->canRestart()) return;
        WindowSearch visible{pid, nullptr, true};
        EnumWindows(FindWindowForPid, reinterpret_cast<LPARAM>(&visible));
        if (!visible.window || !PostMessageW(visible.window, WM_CLOSE, 0, 0)) return;
        handoff->closing = true;
        closeDeadline = now + 5s;
        status(L"Reopening Discord Phoenix to apply the saved look…");
    }

    void RefreshHome(Clock::time_point now)
    {
        if (!homeTile) {
            if (homeRecovery.Due(now) && !overlays.visible && IsWindowVisible(window) &&
                !IsIconic(window) && CanRefreshTiles(window))
                effects.Submit(window, std::nullopt, homeRecovery.Take(now));
            return;
        }
        if (now < nextHome) return;
        auto const custom = profile.homeIcon.mode == HomeIconMode::Image;
        if (custom && !homeImage.Animated()) return;
        nextHome = now + (custom ? 50ms : 100ms);
        if (now >= nextMotionCheck) {
            BOOL enabled = TRUE;
            SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
            animateHome = enabled != FALSE;
            nextMotionCheck = now + 2s;
        }
        // Let Discord own the frame during interactions. Native paints still
        // draw the flame, but the timer must not dismiss a popup or tooltip.
        if (!animateHome || !IsWindowVisible(window) || IsIconic(window) || overlays.visible ||
            !CanRefreshTiles(window)) return;
        POINT center{static_cast<LONG>(homeTile->x + homeTile->width * .5f),
                     static_cast<LONG>(homeTile->y + homeTile->height * .5f)};
        if (!ClientToScreen(window, &center) || GetAncestor(WindowFromPoint(center), GA_ROOT) != window) return;
        if (!homeImage.Update(profile.homeIcon, now, true)) return;
        effects.Submit(window, std::nullopt, PaintRequest::Animation);
    }

    void Refresh()
    {
        auto const now = Clock::now();
        if (now < nextRefresh) return;
        nextRefresh = now + 50ms;
        bool const first = colored && !reported;
        if (auto const change = live.Read(); change && *change != profile) {
            if (glass.open && (change->captureForProfileBlur != profile.captureForProfileBlur ||
                               change->surfaceBlur[ProfileCard] != profile.surfaceBlur[ProfileCard])) {
                // The in-scene frost uses cached tiles just like a tint.
                // The normal preview path defers this during menu interactions.
                refreshPending = true;
            }
            bool const redraw = change->palette != profile.palette || change->material != profile.material ||
                                change->homeIcon != profile.homeIcon ||
                                change->hdr != profile.hdr || change->protectChatText != profile.protectChatText;
            if (change->homeIcon != profile.homeIcon) {
                homeRecovery = {};
                homeTile.reset();
            }
            profile = *change;
            if (redraw) {
                ++profileRevision;
                refreshPending = true;
            }
        }
        RecoverHandoff(now);
        if (now >= started + 30s && !colored && !reported) {
            status(L"Waiting for a compatible Discord scene. Window setups: " + std::to_wstring(windowCalls) +
                   L" · Draw calls: " + std::to_wstring(drawCalls) + L" · Frame preparations: " + std::to_wstring(prepareCalls));
            reported = true;
        }
        if (!colored && now >= nextStartupPaint && startupPaints < 3) {
            WindowSearch visible{pid, nullptr, true};
            EnumWindows(FindWindowForPid, reinterpret_cast<LPARAM>(&visible));
            if (visible.window && !IsIconic(visible.window)) {
                RefreshWindowThread(visible.window);
                effects.Submit(visible.window, std::nullopt, PaintRequest::Frame);
                ++startupPaints;
            }
            nextStartupPaint = now + 650ms;
        }
        if (auto const failedWindow = effects.TakeFrameError(); failedWindow && failedWindow == window) {
            status(L"Windows did not apply the window border or corners.");
        }
        // Decode only outside the frame pass. Static pictures need no timer.
        bool const loaded = homeImage.Update(profile.homeIcon, now, false);
        if (glass.open && (!profile.captureForProfileBlur || !profile.surfaceBlur[ProfileCard] ||
                           !IsWindowVisible(window) || IsIconic(window))) glass = {};
        background.Update(translucent && lowerHidden && colored && IsWindow(window) ? window : nullptr, profile, blurRegions, pid);
        if (background.TakeCaptureError()) status(L"Discord window capture unavailable. Using background blur only.");
        if (background.TakeError()) status(L"Windows could not display the background or its blur effect.");
        if (!IsWindow(window)) return;
        refreshPending = effects.TakeDeferredPreview() || loaded || refreshPending;
        if (refreshPending && !overlays.BlocksPreview() && !IsIconic(window) && CanRefreshTiles(window)) {
            effects.Submit(window, std::nullopt, PaintRequest::Preview);
            refreshPending = false;
        } else {
            RefreshHome(now);
        }
        if (requestedFrame != profile.frame) {
            requestedFrame = profile.frame;
            effects.Submit(window, std::nullopt, PaintRequest::None, profile.frame);
        }
        if (!colored) return;

        bool const desiredSolid = profile.material == Material::Solid || profile.hdr == HdrPolicy::Solid;
        bool const startedSolid = startProfile.material == Material::Solid || startProfile.hdr == HdrPolicy::Solid;
        auto const material = desiredSolid == startedSolid ? profile.material : startProfile.material;
        auto const backdrop = DescribeBackdrop(window, material, profile.keepBackdropInBackground);
        auto completion = effects.TakeResult();
        if (completion && completion->window != window) completion.reset();
        if (completion) {
            if (completion->success) {
                framed = true;
                applied = completion->backdrop;
                backgroundAccepted = completion->appearanceAccepted;
            } else {
                backdropFailed = true;
                status(L"Windows rejected the backdrop. The native palette remains active.");
            }
        }
        if (translucent && lowerHidden && !backdropFailed && requested != backdrop) {
            requested = backdrop;
            effects.Submit(window, backdrop, PaintRequest::None, framed ? std::nullopt : std::optional{profile.frame});
        }
        bool const paletteApplied = renderedRevision != announcedRevision;
        if (paletteApplied && (desiredSolid != startedSolid || profile.hdr != startProfile.hdr)) {
            status(L"Palette updated. Reopen Discord to apply the new HDR or Solid mode.", RenderPhase::Native);
        } else if (first || (completion && completion->success) || paletteApplied) {
            if (framed) {
                auto label = std::wstring(MaterialName(applied.material));
                label.front() = static_cast<wchar_t>(towupper(label.front()));
                status(label + (!backgroundAccepted ? L" active · Windows rejected the background backdrop setting"
                    : applied.keepVisible ? L" active · Visible in the background"
                    : first ? L" active · Native renderer" : L" active · Live palette applied"), RenderPhase::Native);
            } else if (hdrProtected) {
                status(L"HDR protection active · Opaque palette", RenderPhase::Native);
            } else {
                status(L"Opaque palette active · Native renderer", translucent && !backdropFailed ? RenderPhase::Pending : RenderPhase::Native);
            }
        }
        reported = true;
        announcedRevision = renderedRevision;
    }

    PhoenixLayout layout;
    CompositionProbe probe;
    winrt::handle process, initialThread;
    DWORD pid;
    Profile profile, startProfile;
    LiveProfile& live;
    RenderStatus const& status;
    HandoffRecovery* handoff;
    WindowEffects effects;
    BackgroundLayer background;
    CardGlass glass;
    HomeImageFrames homeImage{AppData() / L"icons", Executable().parent_path() / L"logo-animated.gif"};
    ArtworkSurface homeArtwork;
    ArrowSurface rootArrows;
    std::array<BubbleSurface, 8> bubbles;
    std::array<ArrowSurface, 8> arrows;
    SceneOverlays overlays;
    std::vector<SceneSymbol> symbols;
    std::vector<SceneBitmap> artwork;
    HomeImageSurface imageSurface;
    uintptr_t base{}, lowerRoot{}, renderer{};
    DWORD restoreThread{};
    HWND window{};
    std::array<Breakpoint, 4> slots{};
    std::unordered_map<DWORD, winrt::handle> threads;
    std::vector<SceneQuad> modified, bubblePaints;
    std::vector<BlurRegion> blurRegions;
    uint64_t profileRevision{1}, renderedRevision{}, announcedRevision{};
    Backdrop applied;
    std::optional<Backdrop> requested;
    std::optional<FrameStyle> requestedFrame;
    std::optional<SceneRect> homeTile;
    HomeArtworkKey homeKey{};
    HomeRecovery homeRecovery;
    Clock::time_point nextHome{}, nextMotionCheck{};
    bool animateHome{true};
    bool refreshPending{};
    bool backgroundAccepted{true};
    bool initialBreak{true}, translucent{}, lowerHidden{}, hdrProtected{}, colored{}, framed{}, reported{}, backdropFailed{};
    unsigned startupPaints{};
    unsigned windowCalls{}, drawCalls{}, prepareCalls{};
    Clock::time_point started{Clock::now()}, nextRefresh{started}, nextStartupPaint{started + 300ms};
    Clock::time_point nextRecoveryCheck{started + 5s}, closeDeadline{};
};

}

void RunPhoenix(std::filesystem::path const& executable, bool native, Profile const& initial,
                LiveProfile& live, RenderStatus const& status)
{
    auto const layout = native ? FindPhoenixLayout(executable) : PhoenixLayout{};
    if (!layout.HasPalette()) {
        auto const child = Start(executable, 0);
        winrt::handle process{child.hProcess}, thread{child.hThread};
        RunWindowOnly(child.dwProcessId, process.get(), initial, live, status);
        return;
    }

    auto const probe = layout.windowEntry ? ProbeComposition() : CompositionProbe{};
    SceneSession session(layout, probe, Start(executable, DEBUG_ONLY_THIS_PROCESS), initial, live, status);
    session.Run();
}

void AttachPhoenix(unsigned long pid, std::filesystem::path const& executable, PhoenixLayout const& layout,
                   Profile const& initial, LiveProfile& live, RenderStatus const& status, HandoffRecovery* handoff)
{
    DWORD const access = PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE |
                         (layout.HasPalette() ? PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION : 0);
    winrt::handle process{OpenProcess(access, FALSE, pid)};
    if (!process) winrt::throw_last_error();
    wchar_t image[32768]{};
    auto length = static_cast<DWORD>(std::size(image));
    if (!QueryFullProcessImageNameW(process.get(), 0, image, &length) ||
        CompareStringOrdinal(image, static_cast<int>(length), executable.c_str(), -1, TRUE) != CSTR_EQUAL ||
        WaitForSingleObject(process.get(), 0) != WAIT_TIMEOUT) return;
    if (!layout.HasPalette()) {
        RunWindowOnly(pid, process.get(), initial, live, status);
        return;
    }
    if (!DebugActiveProcess(pid)) winrt::throw_last_error();
    auto const probe = layout.windowEntry ? ProbeComposition() : CompositionProbe{};
    PROCESS_INFORMATION attached{};
    attached.dwProcessId = pid;
    attached.hProcess = process.detach();
    SceneSession session(layout, probe, attached, initial, live, status, handoff);
    session.Run();
}

}
