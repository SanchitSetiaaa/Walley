// Shared GPU objects and DirectComposition surfaces.
//
// Every wallpaper draws into DirectComposition visuals attached to its host window. This is
// the presentation path that works on both the classic desktop and the Windows 11 24H2+
// "raised desktop" (whose Progman window has no GDI redirection surface at all), and it keeps
// frames on the GPU: nothing is copied back to system memory.
#pragma once

#include "common.h"

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_2.h>
#include <mfobjects.h>

namespace walley {

struct Gpu {
    ComPtr<ID3D11Device> d3d;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIFactory2> factory;
    ComPtr<IDCompositionDevice> dcomp;
    ComPtr<ID2D1Factory1> d2dFactory;
    ComPtr<ID2D1Device> d2d;
    ComPtr<IMFDXGIDeviceManager> mfManager;  // created on first video
    UINT mfResetToken = 0;
    bool videoSupport = false;
};

// Lazily creates the shared device. Returns nullptr (and logs why) on failure.
Gpu* GetGpu();
// Drops the shared device (after device loss); the next GetGpu() creates a new one.
void ResetGpu();
// Commits pending DirectComposition changes.
void CommitComposition();
// Called when a present reports device loss; asks the app to rebuild everything.
void ReportDeviceLost(HRESULT hr);
// The Media Foundation DXGI device manager bound to the shared device.
IMFDXGIDeviceManager* GetVideoDeviceManager();

// A composition swap chain with an optional Direct2D drawing context.
class Surface {
public:
    ~Surface();
    bool Create(int width, int height);
    bool Resize(int width, int height);
    void Release();

    IDCompositionVisual* visual() const { return visual_.Get(); }
    IDXGISwapChain1* swapChain() const { return swapChain_.Get(); }
    int width() const { return width_; }
    int height() const { return height_; }

    // Direct2D drawing into the back buffer. EndDraw() also presents.
    ID2D1DeviceContext* BeginDraw();
    HRESULT EndDraw();
    // For producers writing straight into the back buffer (video).
    HRESULT BackBuffer(ID3D11Texture2D** texture);
    HRESULT Present();

private:
    bool CreateTargetBitmap();

    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<ID2D1DeviceContext> dc_;
    ComPtr<ID2D1Bitmap1> target_;
    int width_ = 0, height_ = 0;
};

}  // namespace walley
