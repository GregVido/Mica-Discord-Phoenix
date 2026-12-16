#include "ProfileBackdrop.h"

#include <d3d11_4.h>
#include <dwmapi.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <optional>
#include <string_view>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "windowsapp.lib")

namespace mica {
namespace {

using winrt::check_hresult;
using winrt::com_ptr;
using winrt::throw_hresult;
using winrt::Windows::Graphics::SizeInt32;
using winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice;
using namespace winrt::Windows::Graphics::Capture;
using namespace std::chrono_literals;
using SurfaceAccess = ::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess;
constexpr auto Format = winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized;
constexpr UINT SampleMip = 3;

// The launcher supplies the managed Discord PID. Never search for or
// substitute another window if its main Phoenix window stops matching.
bool Eligible(HWND window, DWORD expectedPid)
{
    DWORD pid{}, cloaked{};
    wchar_t name[32]{};
    return window && expectedPid && GetForegroundWindow() == window &&
           GetWindowThreadProcessId(window, &pid) && pid == expectedPid &&
           IsWindowVisible(window) && !IsIconic(window) && GetAncestor(window, GA_ROOT) == window &&
           !GetWindow(window, GW_OWNER) && GetClassNameW(window, name, static_cast<int>(std::size(name))) &&
           std::wstring_view(name) == L"Zed::Window" &&
           SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && !cloaked;
}

void CheckSize(SizeInt32 size)
{
    if (size.Width < 8 || size.Height < 8 || size.Width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        size.Height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || int64_t(size.Width) * size.Height > 40000000) {
        throw_hresult(E_INVALIDARG);
    }
}

// WGC can include non-client borders. Match its actual frame dimensions
// before cropping, and skip transient mismatches during window resizing.
std::optional<D3D11_BOX> ClientBox(HWND window, SizeInt32 size)
{
    RECT client{};
    if (!GetClientRect(window, &client) || client.right < 8 || client.bottom < 8 ||
        client.right > size.Width || client.bottom > size.Height) return {};
    POINT origin{};
    if (client.right != size.Width || client.bottom != size.Height) {
        RECT bounds{};
        auto const matches = [&] {
            return bounds.right - bounds.left == size.Width && bounds.bottom - bounds.top == size.Height;
        };
        if ((FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))) || !matches()) &&
            (!GetWindowRect(window, &bounds) || !matches())) return {};
        if (!ClientToScreen(window, &origin)) return {};
        origin.x -= bounds.left;
        origin.y -= bounds.top;
        if (origin.x < 0 || origin.y < 0 || origin.x > size.Width - client.right ||
            origin.y > size.Height - client.bottom) return {};
    }
    return D3D11_BOX{static_cast<UINT>(origin.x), static_cast<UINT>(origin.y), 0,
                     static_cast<UINT>(origin.x + client.right), static_cast<UINT>(origin.y + client.bottom), 1};
}

// SystemRelativeTime uses the performance counter clock. Preserve time
// spent waiting in the frame pool instead of dating an old frame at Poll().
uint64_t SampleTime(Direct3D11CaptureFrame const& frame)
{
    LARGE_INTEGER ticks{}, frequency{};
    if (!QueryPerformanceFrequency(&frequency) || !QueryPerformanceCounter(&ticks)) return 0;
    auto const now = GetTickCount64();
    auto const captured = std::chrono::duration<double>(frame.SystemRelativeTime()).count();
    auto const age = (static_cast<double>(ticks.QuadPart) / static_cast<double>(frequency.QuadPart) - captured) * 1000;
    if (age < -1 || age > 250) return 0;
    auto const elapsed = age > 0 ? static_cast<uint64_t>(age) : 0;
    return now > elapsed ? now - elapsed : 0;
}

}

struct ProfileBackdrop::State {
    HWND window{};
    DWORD pid{};
    com_ptr<ID3D11Device> gpu;
    com_ptr<ID3D11DeviceContext> context;
    IDirect3DDevice device{nullptr};
    Direct3D11CaptureFramePool pool{nullptr};
    GraphicsCaptureSession session{nullptr};
    SizeInt32 poolSize{};
    std::atomic<std::shared_ptr<BackdropSample const>> latest;

    ~State() { Close(); }

    void Close() noexcept
    {
        latest.store(nullptr);
        try { if (session) session.Close(); } catch (...) {}
        try { if (pool) pool.Close(); } catch (...) {}
        session = nullptr;
        pool = nullptr;
    }

    void Start(HWND target, DWORD expectedPid)
    {
        window = target;
        pid = expectedPid;
        if (!Eligible(window, pid)) throw_hresult(E_ACCESSDENIED);
        if (!GraphicsCaptureSession::IsSupported()) throw_hresult(DXGI_ERROR_UNSUPPORTED);
        auto factory = winrt::get_activation_factory<GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        GraphicsCaptureItem item{nullptr};
        check_hresult(factory->CreateForWindow(window, winrt::guid_of<GraphicsCaptureItem>(), winrt::put_abi(item)));
        if (auto bound = item.try_as<IWindowGraphicsCaptureItemInterop>()) {
            HWND actual{};
            check_hresult(bound->GetWindow(&actual));
            if (actual != window) throw_hresult(E_ACCESSDENIED);
        }
        poolSize = item.Size();
        CheckSize(poolSize);

        // Hardware only. No CPU fallback for full-resolution pixels.
        check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                       nullptr, 0, D3D11_SDK_VERSION, gpu.put(), nullptr, context.put()));
        context.as<ID3D11Multithread>()->SetMultithreadProtected(TRUE);
        UINT support{};
        check_hresult(gpu->CheckFormatSupport(DXGI_FORMAT_B8G8R8A8_UNORM, &support));
        if (!(support & D3D11_FORMAT_SUPPORT_MIP_AUTOGEN)) throw_hresult(DXGI_ERROR_UNSUPPORTED);
        com_ptr<::IInspectable> graphics;
        check_hresult(CreateDirect3D11DeviceFromDXGIDevice(gpu.as<IDXGIDevice>().get(), graphics.put()));
        device = graphics.as<IDirect3DDevice>();
        pool = Direct3D11CaptureFramePool::CreateFreeThreaded(device, Format, 1, poolSize);
        session = pool.CreateCaptureSession(item);
        session.IsCursorCaptureEnabled(false);
        if (auto options = session.try_as<IGraphicsCaptureSession6>()) options.IncludeSecondaryWindows(false);
        if (auto timing = session.try_as<IGraphicsCaptureSession5>()) timing.MinUpdateInterval(60ms);
        // Leave the system capture indicator and access policy untouched.
        if (!Eligible(window, pid) || session.IsCursorCaptureEnabled()) throw_hresult(E_ACCESSDENIED);
        session.StartCapture();
    }

    com_ptr<ID3D11Texture2D> Reduce(Direct3D11CaptureFrame& frame, D3D11_BOX const& box)
    {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = box.right - box.left;
        desc.Height = box.bottom - box.top;
        desc.MipLevels = SampleMip + 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        com_ptr<ID3D11Texture2D> levels;
        check_hresult(gpu->CreateTexture2D(&desc, nullptr, levels.put()));
        {
            com_ptr<ID3D11Texture2D> source;
            check_hresult(frame.Surface().as<SurfaceAccess>()->GetInterface(IID_PPV_ARGS(source.put())));
            D3D11_TEXTURE2D_DESC input{};
            source->GetDesc(&input);
            if (input.Format != desc.Format || input.Width < box.right || input.Height < box.bottom ||
                input.SampleDesc.Count != 1) throw_hresult(E_INVALIDARG);
            context->CopySubresourceRegion(levels.get(), 0, 0, 0, 0, source.get(), 0, &box);
        }
        frame.Close();
        frame = nullptr;

        com_ptr<ID3D11ShaderResourceView> view;
        check_hresult(gpu->CreateShaderResourceView(levels.get(), nullptr, view.put()));
        context->GenerateMips(view.get());
        // Only mip 3 has a CPU-readable destination. All larger textures
        // are local to this function and are released before mapping it.
        desc.Width >>= SampleMip;
        desc.Height >>= SampleMip;
        desc.MipLevels = 1;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        desc.BindFlags = desc.MiscFlags = 0;
        com_ptr<ID3D11Texture2D> tiny;
        check_hresult(gpu->CreateTexture2D(&desc, nullptr, tiny.put()));
        context->CopySubresourceRegion(tiny.get(), 0, 0, 0, 0, levels.get(), SampleMip, nullptr);
        return tiny;
    }

    void Poll()
    {
        if (!Eligible(window, pid)) throw_hresult(E_ACCESSDENIED);
        auto frame = pool.TryGetNextFrame();
        if (!frame) return;
        auto const size = frame.ContentSize();
        if (size != poolSize) {
            frame.Close();
            latest.store(nullptr);
            CheckSize(size);
            pool.Recreate(device, Format, 1, size);
            poolSize = size;
            return;
        }
        auto const sampledAt = SampleTime(frame);
        auto const box = ClientBox(window, size);
        if (!sampledAt || !box) {
            frame.Close();
            return;
        }
        auto tiny = Reduce(frame, *box);
        auto sample = std::make_shared<BackdropSample>();
        sample->clientWidth = box->right - box->left;
        sample->clientHeight = box->bottom - box->top;
        sample->width = sample->clientWidth >> SampleMip;
        sample->height = sample->clientHeight >> SampleMip;
        sample->sampledAt = sampledAt;
        auto const stride = sample->width * 4;
        sample->bgra.resize(stride * sample->height);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check_hresult(context->Map(tiny.get(), 0, D3D11_MAP_READ, 0, &mapped));
        auto const rows = static_cast<uint8_t const*>(mapped.pData);
        for (UINT y = 0; y < sample->height; ++y)
            std::memcpy(sample->bgra.data() + y * stride, rows + y * mapped.RowPitch, stride);
        context->Unmap(tiny.get(), 0);
        if (!Eligible(window, pid)) throw_hresult(E_ACCESSDENIED);
        if (GetTickCount64() - sampledAt <= 250) latest.store(std::move(sample));
    }
};

ProfileBackdrop::ProfileBackdrop(HWND window, DWORD expectedPid) : state(std::make_unique<State>())
{
    state->Start(window, expectedPid);
}

ProfileBackdrop::~ProfileBackdrop() = default;

void ProfileBackdrop::Poll()
{
    if (!state->session) throw_hresult(RO_E_CLOSED);
    try { state->Poll(); }
    catch (...) {
        state->Close();
        throw;
    }
}

std::shared_ptr<BackdropSample const> ProfileBackdrop::Latest() const
{
    return Eligible(state->window, state->pid) ? state->latest.load() : nullptr;
}

}
