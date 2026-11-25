// capture_wgc.cpp -- Windows Graphics Capture backend.
//
// Unlike the PrintWindow backend (capture_win32.cpp), this backend
// never asks the target window to redraw itself. Windows Graphics
// Capture hands out the window's Desktop Window Manager surface --
// the same complete, already-presented frames the desktop compositor
// uses -- as a stream of Direct3D 11 textures. Actively rendering
// windows (emulators) are therefore captured without being disturbed,
// and without the black frames that forced redraws produce.
//
// Frames arrive for the whole window, frame included, so the crop
// rectangle (client-area coordinates, like the other backend) is
// shifted by the client area's offset inside the window.
//
// This file needs C++/WinRT and is only compiled with MSVC. In other
// builds createWgcCapture() returns nullptr and the caller falls back
// to the PrintWindow backend.
#include "capture_wgc.h"

#if defined(_MSC_VER)

#ifndef WINVER
#define WINVER 0x0A00         // Windows 10 (Graphics Capture interop)
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <Windows.Graphics.Capture.Interop.h>
#include <Windows.Graphics.DirectX.Direct3D11.Interop.h>

namespace {

// Note: no "using namespace Windows::..." here. With <windows.h> and
// the SDK interop headers in the same translation unit, the name
// "Windows" is ambiguous to MSVC (error C2872), so the WinRT
// projection namespaces are aliased through winrt:: instead.
using namespace winrt;
namespace wgc = winrt::Windows::Graphics::Capture;
namespace wgd = winrt::Windows::Graphics::DirectX;
namespace wgdd = winrt::Windows::Graphics::DirectX::Direct3D11;

class WgcCapture : public ICapture {
public:
    ~WgcCapture() override {
        if (session_)
            session_.Close();
        if (pool_)
            pool_.Close();
    }

    // Find the window and start the capture session on it. Returns
    // false when the window is missing or the session cannot start.
    bool findWindow(const char* titleSubstring) override {
        hwnd_ = findWindowByTitle(titleSubstring);
        if (!hwnd_)
            return false;
        try {
            startSession();
        } catch (const hresult_error&) {
            hwnd_ = nullptr;
            return false;
        }
        return true;
    }

    // Bind to a specific window and start the capture session on it.
    bool openWindow(HWND hwnd) override {
        hwnd_ = hwnd;
        if (!hwnd_)
            return false;
        try {
            startSession();
        } catch (const hresult_error&) {
            hwnd_ = nullptr;
            return false;
        }
        return true;
    }

    bool grab(Frame& out, const Crop& crop,
              bool keyEnabled, uint8_t kr, uint8_t kg, uint8_t kb) override {
        if (!hwnd_ || !IsWindow(hwnd_) || !pool_)
            return false;  // window is gone

        // Take the newest frame the pool has; older ones are dropped
        // ("latest frame wins"). The last taken frame stays in frame_
        // so a momentarily quiet window keeps its picture.
        try {
            while (auto next = pool_.TryGetNextFrame())
                frame_ = next;
        } catch (const hresult_error&) {
            return false;
        }
        if (!frame_)
            return false;

        // The window may have been resized since the pool was made.
        auto contentSize = frame_.ContentSize();
        if (contentSize.Width != poolW_ || contentSize.Height != poolH_) {
            try {
                pool_.Recreate(device_, wgd::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                               2, contentSize);
            } catch (const hresult_error&) {
                return false;
            }
            poolW_ = contentSize.Width;
            poolH_ = contentSize.Height;
            staging_ = nullptr;  // force a new staging texture below
        }

        // The frame's surface as a Direct3D texture.
        com_ptr<ID3D11Texture2D> texture;
        try {
            // IDirect3DDxgiInterfaceAccess is a plain COM interface
            // from the SDK interop header, declared in the global
            // Windows::... namespace (hence the leading ::).
            auto access = frame_.Surface().as<
                ::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
            check_hresult(access->GetInterface(
                __uuidof(ID3D11Texture2D), texture.put_void()));
        } catch (const hresult_error&) {
            return false;
        }
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        int fullW = static_cast<int>(desc.Width);
        int fullH = static_cast<int>(desc.Height);

        // The crop is in client-area coordinates, the frame covers the
        // whole window: shift by the client area's offset in the window.
        RECT winRect{};
        RECT client{};
        if (!GetWindowRect(hwnd_, &winRect) ||
            !GetClientRect(hwnd_, &client))
            return false;
        POINT origin{client.left, client.top};
        if (!ClientToScreen(hwnd_, &origin))
            return false;
        int clientW = client.right - client.left;
        int clientH = client.bottom - client.top;

        int cx = (origin.x - winRect.left) + (crop.x < 0 ? 0 : crop.x);
        int cy = (origin.y - winRect.top) + (crop.y < 0 ? 0 : crop.y);
        int cw = crop.w <= 0 ? clientW - (crop.x < 0 ? 0 : crop.x) : crop.w;
        int ch = crop.h <= 0 ? clientH - (crop.y < 0 ? 0 : crop.y) : crop.h;
        if (cx < 0) { cw += cx; cx = 0; }
        if (cy < 0) { ch += cy; cy = 0; }
        if (cx + cw > fullW) cw = fullW - cx;
        if (cy + ch > fullH) ch = fullH - cy;
        if (cw <= 0 || ch <= 0)
            return false;

        // Copy the texture to a CPU-readable staging texture and map it.
        if (!ensureStaging(fullW, fullH, desc.Format))
            return false;
        context_->CopyResource(staging_.get(), texture.get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context_->Map(staging_.get(), 0, D3D11_MAP_READ, 0, &mapped)))
            return false;

        out.width = cw;
        out.height = ch;
        out.rgba.resize(static_cast<size_t>(cw) * ch * 4);
        const uint8_t* base = static_cast<const uint8_t*>(mapped.pData);
        for (int y = 0; y < ch; ++y) {
            const uint8_t* src = base +
                static_cast<size_t>(cy + y) * mapped.RowPitch +
                static_cast<size_t>(cx) * 4;
            uint8_t* dst = &out.rgba[static_cast<size_t>(y) * cw * 4];
            for (int x = 0; x < cw; ++x) {
                uint8_t b = src[x * 4 + 0];
                uint8_t g = src[x * 4 + 1];
                uint8_t r = src[x * 4 + 2];
                dst[x * 4 + 0] = r;
                dst[x * 4 + 1] = g;
                dst[x * 4 + 2] = b;
                dst[x * 4 + 3] =
                    (keyEnabled && r == kr && g == kg && b == kb) ? 0 : 255;
            }
        }
        context_->Unmap(staging_.get(), 0);
        return true;
    }

    bool geometry(int& x, int& y, int& w, int& h) override {
        if (!hwnd_ || !IsWindow(hwnd_))
            return false;
        RECT client;
        if (!GetClientRect(hwnd_, &client))
            return false;
        POINT origin{client.left, client.top};
        if (!ClientToScreen(hwnd_, &origin))
            return false;
        x = origin.x;
        y = origin.y;
        w = client.right - client.left;
        h = client.bottom - client.top;
        return true;
    }

    HWND window() const override { return hwnd_; }

private:
    void startSession() {
        // Direct3D 11 device, wrapped as a WinRT Direct3D device.
        check_hresult(D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
            d3dDevice_.put(), nullptr, context_.put()));
        auto dxgiDevice = d3dDevice_.as<IDXGIDevice>();
        check_hresult(CreateDirect3D11DeviceFromDXGIDevice(
            dxgiDevice.get(),
            reinterpret_cast<IInspectable**>(put_abi(device_))));

        // Capture item for our window (no picker, no consent dialog).
        auto interop = get_activation_factory<wgc::GraphicsCaptureItem,
                                              IGraphicsCaptureItemInterop>();
        check_hresult(interop->CreateForWindow(
            hwnd_, guid_of<wgc::GraphicsCaptureItem>(), put_abi(item_)));

        auto size = item_.Size();
        poolW_ = size.Width;
        poolH_ = size.Height;
        pool_ = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(
            device_, wgd::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, size);
        session_ = pool_.CreateCaptureSession(item_);
        // Optional niceties: no mouse cursor in the picture, and no
        // yellow capture border where the OS allows turning it off.
        // Both properties are missing on some Windows 10 builds, so a
        // refusal is not an error.
        try { session_.IsCursorCaptureEnabled(false); } catch (const hresult_error&) {}
        try { session_.IsBorderRequired(false); } catch (const hresult_error&) {}
        session_.StartCapture();
    }

    bool ensureStaging(int w, int h, DXGI_FORMAT format) {
        if (staging_ && stagingW_ == w && stagingH_ == h)
            return true;
        staging_ = nullptr;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(w);
        desc.Height = static_cast<UINT>(h);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(d3dDevice_->CreateTexture2D(&desc, nullptr, staging_.put())))
            return false;
        stagingW_ = w;
        stagingH_ = h;
        return true;
    }

    HWND hwnd_ = nullptr;
    com_ptr<ID3D11Device> d3dDevice_;
    com_ptr<ID3D11DeviceContext> context_;
    com_ptr<ID3D11Texture2D> staging_;
    int stagingW_ = 0;
    int stagingH_ = 0;

    wgdd::IDirect3DDevice device_{nullptr};
    wgc::GraphicsCaptureItem item_{nullptr};
    wgc::Direct3D11CaptureFramePool pool_{nullptr};
    wgc::GraphicsCaptureSession session_{nullptr};
    wgc::Direct3D11CaptureFrame frame_{nullptr};
    int poolW_ = 0;
    int poolH_ = 0;
};

}  // namespace

std::unique_ptr<ICapture> createWgcCapture() {
    try {
        static bool apartmentReady = [] {
            init_apartment(apartment_type::multi_threaded);
            return true;
        }();
        (void)apartmentReady;
        if (!wgc::GraphicsCaptureSession::IsSupported())
            return nullptr;
    } catch (const hresult_error&) {
        return nullptr;
    }
    return std::make_unique<WgcCapture>();
}

#else  // !_MSC_VER

std::unique_ptr<ICapture> createWgcCapture() {
    return nullptr;  // C++/WinRT is unavailable in this build
}

#endif
