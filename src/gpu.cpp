#include "gpu.h"

#include "log.h"
#include "wallpaper.h"

#include <d3d10.h>
#include <mfapi.h>

namespace walley {

namespace {
std::unique_ptr<Gpu> g_gpu;
bool g_gpuFailed = false;
}  // namespace

Gpu* GetGpu() {
    if (g_gpu) return g_gpu.get();
    if (g_gpuFailed) return nullptr;
    auto gpu = std::make_unique<Gpu>();

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                        D3D_FEATURE_LEVEL_10_0, D3D_FEATURE_LEVEL_9_3};
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 5, D3D11_SDK_VERSION,
                                   &gpu->d3d, nullptr, &gpu->context);
    if (SUCCEEDED(hr)) {
        gpu->videoSupport = true;
    } else {
        Log(L"GPU: hardware device with video support failed (0x%08X), retrying without", (unsigned)hr);
        flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 5, D3D11_SDK_VERSION,
                               &gpu->d3d, nullptr, &gpu->context);
    }
    if (FAILED(hr)) {
        Log(L"GPU: hardware device failed (0x%08X), using WARP (software)", (unsigned)hr);
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels, 5, D3D11_SDK_VERSION, &gpu->d3d,
                               nullptr, &gpu->context);
    }
    if (FAILED(hr)) {
        Log(L"GPU: no Direct3D 11 device (0x%08X)", (unsigned)hr);
        g_gpuFailed = true;
        return nullptr;
    }

    // Media Foundation decodes on its own threads with the same device.
    ComPtr<ID3D10Multithread> mt;
    if (SUCCEEDED(gpu->d3d.As(&mt))) mt->SetMultithreadProtected(TRUE);

    ComPtr<IDXGIAdapter> adapter;
    hr = gpu->d3d.As(&gpu->dxgi);
    if (SUCCEEDED(hr)) hr = gpu->dxgi->GetAdapter(&adapter);
    if (SUCCEEDED(hr)) hr = adapter->GetParent(IID_PPV_ARGS(&gpu->factory));
    if (SUCCEEDED(hr)) {
        DXGI_ADAPTER_DESC desc{};
        adapter->GetDesc(&desc);
        Log(L"GPU: %ls (video decode support: %ls)", desc.Description, gpu->videoSupport ? L"yes" : L"no");
        // Keep background rendering from queueing extra frames.
        ComPtr<IDXGIDevice1> d1;
        if (SUCCEEDED(gpu->dxgi.As(&d1))) d1->SetMaximumFrameLatency(1);
    }
    if (SUCCEEDED(hr))
        hr = DCompositionCreateDevice(gpu->dxgi.Get(), __uuidof(IDCompositionDevice),
                                      reinterpret_cast<void**>(gpu->dcomp.GetAddressOf()));
    if (FAILED(hr)) {
        Log(L"GPU: DirectComposition device failed (0x%08X)", (unsigned)hr);
        g_gpuFailed = true;
        return nullptr;
    }
    D2D1_FACTORY_OPTIONS opts{};
    hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, __uuidof(ID2D1Factory1), &opts,
                           reinterpret_cast<void**>(gpu->d2dFactory.GetAddressOf()));
    if (SUCCEEDED(hr)) hr = gpu->d2dFactory->CreateDevice(gpu->dxgi.Get(), &gpu->d2d);
    if (FAILED(hr)) {
        Log(L"GPU: Direct2D device failed (0x%08X)", (unsigned)hr);
        g_gpuFailed = true;
        return nullptr;
    }
    g_gpu = std::move(gpu);
    return g_gpu.get();
}

void ResetGpu() {
    g_gpu.reset();
    g_gpuFailed = false;
}

void CommitComposition() {
    if (g_gpu && g_gpu->dcomp) {
        HRESULT hr = g_gpu->dcomp->Commit();
        if (FAILED(hr)) Log(L"DirectComposition commit failed (0x%08X)", (unsigned)hr);
    }
}

IMFDXGIDeviceManager* GetVideoDeviceManager() {
    Gpu* gpu = GetGpu();
    if (!gpu) return nullptr;
    if (!gpu->mfManager) {
        HRESULT hr = MFCreateDXGIDeviceManager(&gpu->mfResetToken, &gpu->mfManager);
        if (SUCCEEDED(hr)) hr = gpu->mfManager->ResetDevice(gpu->d3d.Get(), gpu->mfResetToken);
        if (FAILED(hr)) {
            Log(L"Video: DXGI device manager failed (0x%08X)", (unsigned)hr);
            gpu->mfManager.Reset();
        }
    }
    return gpu->mfManager.Get();
}

// ---------------------------------------------------------------------------------------------

Surface::~Surface() { Release(); }

void Surface::Release() {
    if (dc_) dc_->SetTarget(nullptr);
    target_.Reset();
    dc_.Reset();
    if (visual_) visual_->SetContent(nullptr);
    visual_.Reset();
    swapChain_.Reset();
}

bool Surface::Create(int width, int height) {
    Release();
    Gpu* gpu = GetGpu();
    if (!gpu) return false;
    width_ = std::max(1, width);
    height_ = std::max(1, height);
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = (UINT)width_;
    desc.Height = (UINT)height_;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    HRESULT hr = gpu->factory->CreateSwapChainForComposition(gpu->d3d.Get(), &desc, nullptr, &swapChain_);
    if (SUCCEEDED(hr)) hr = gpu->dcomp->CreateVisual(&visual_);
    if (SUCCEEDED(hr)) hr = visual_->SetContent(swapChain_.Get());
    if (FAILED(hr)) {
        Log(L"Surface %dx%d failed (0x%08X)", width_, height_, (unsigned)hr);
        Release();
        return false;
    }
    return true;
}

bool Surface::CreateTargetBitmap() {
    Gpu* gpu = GetGpu();
    if (!gpu || !swapChain_) return false;
    if (!dc_) {
        HRESULT hr = gpu->d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc_);
        if (FAILED(hr)) {
            Log(L"Direct2D context failed (0x%08X)", (unsigned)hr);
            return false;
        }
    }
    ComPtr<IDXGISurface> surface;
    HRESULT hr = swapChain_->GetBuffer(0, IID_PPV_ARGS(&surface));
    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
    if (SUCCEEDED(hr)) hr = dc_->CreateBitmapFromDxgiSurface(surface.Get(), &props, &target_);
    if (FAILED(hr)) {
        Log(L"Direct2D target failed (0x%08X)", (unsigned)hr);
        return false;
    }
    dc_->SetTarget(target_.Get());
    return true;
}

bool Surface::Resize(int width, int height) {
    if (!swapChain_) return Create(width, height);
    width = std::max(1, width);
    height = std::max(1, height);
    if (width == width_ && height == height_) return true;
    if (dc_) dc_->SetTarget(nullptr);
    target_.Reset();
    HRESULT hr = swapChain_->ResizeBuffers(0, (UINT)width, (UINT)height, DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) {
        Log(L"Surface resize failed (0x%08X)", (unsigned)hr);
        return false;
    }
    width_ = width;
    height_ = height;
    return true;
}

ID2D1DeviceContext* Surface::BeginDraw() {
    if (!swapChain_) return nullptr;
    if (!target_ && !CreateTargetBitmap()) return nullptr;
    dc_->BeginDraw();
    dc_->SetTransform(D2D1::Matrix3x2F::Identity());
    return dc_.Get();
}

HRESULT Surface::EndDraw() {
    if (!dc_) return E_FAIL;
    HRESULT hr = dc_->EndDraw();
    if (hr == (HRESULT)D2DERR_RECREATE_TARGET) {
        ReportDeviceLost(hr);
        return hr;
    }
    return Present();
}

HRESULT Surface::BackBuffer(ID3D11Texture2D** texture) {
    if (!swapChain_) return E_FAIL;
    return swapChain_->GetBuffer(0, IID_PPV_ARGS(texture));
}

HRESULT Surface::Present() {
    if (!swapChain_) return E_FAIL;
    HRESULT hr = swapChain_->Present(0, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        HRESULT reason = g_gpu && g_gpu->d3d ? g_gpu->d3d->GetDeviceRemovedReason() : hr;
        ReportDeviceLost(reason);
    }
    return hr;
}

}  // namespace walley
