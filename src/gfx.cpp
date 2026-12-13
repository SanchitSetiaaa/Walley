#include "wallpaper.h"

namespace walley {

ID2D1Factory* D2DFactory() {
    static ComPtr<ID2D1Factory> factory;
    if (!factory) {
        D2D1_FACTORY_OPTIONS opts{};
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), &opts,
                          reinterpret_cast<void**>(factory.GetAddressOf()));
    }
    return factory.Get();
}

IWICImagingFactory* WicFactory() {
    static ComPtr<IWICImagingFactory> factory;
    if (!factory) {
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    }
    return factory.Get();
}

double NowSeconds() {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)freq.QuadPart;
}

D2D1_RECT_F FitRect(FitMode mode, float w, float h, float cw, float ch) {
    if (w <= 0 || h <= 0) return D2D1::RectF(0, 0, cw, ch);
    float sx = cw / w, sy = ch / h, s = 1;
    switch (mode) {
        case FitMode::Stretch: return D2D1::RectF(0, 0, cw, ch);
        case FitMode::Fill: s = std::max(sx, sy); break;
        case FitMode::Fit: s = std::min(sx, sy); break;
        case FitMode::Center: s = 1; break;
    }
    float dw = w * s, dh = h * s;
    float x = (cw - dw) / 2, y = (ch - dh) / 2;
    return D2D1::RectF(x, y, x + dw, y + dh);
}

HRESULT LoadImageScaled(const std::wstring& path, UINT targetW, UINT targetH, FitMode mode,
                        IWICBitmapSource** out, UINT* outW, UINT* outH) {
    IWICImagingFactory* wic = WicFactory();
    if (!wic) return E_FAIL;
    ComPtr<IWICBitmapDecoder> decoder;
    HRESULT hr = wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) return hr;
    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr)) return hr;

    UINT w = 0, h = 0;
    frame->GetSize(&w, &h);
    if (!w || !h) return E_FAIL;

    // Never keep more pixels in memory than will be visible.
    ComPtr<IWICBitmapSource> source = frame;
    if (targetW && targetH && mode != FitMode::Center) {
        D2D1_RECT_F r = FitRect(mode, (float)w, (float)h, (float)targetW, (float)targetH);
        UINT sw = (UINT)std::max(1.0f, r.right - r.left + 0.5f);
        UINT sh = (UINT)std::max(1.0f, r.bottom - r.top + 0.5f);
        if (sw < w || sh < h) {
            ComPtr<IWICBitmapScaler> scaler;
            if (SUCCEEDED(wic->CreateBitmapScaler(&scaler)) &&
                SUCCEEDED(scaler->Initialize(source.Get(), sw, sh, (WICBitmapInterpolationMode)4 /* HighQualityCubic */))) {
                source = scaler;
                w = sw;
                h = sh;
            }
        }
    }

    ComPtr<IWICFormatConverter> conv;
    hr = wic->CreateFormatConverter(&conv);
    if (FAILED(hr)) return hr;
    hr = conv->Initialize(source.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                          WICBitmapPaletteTypeMedianCut);
    if (FAILED(hr)) return hr;

    // Materialise into memory so the decoder and file handle can be released.
    ComPtr<IWICBitmap> bitmap;
    hr = wic->CreateBitmapFromSource(conv.Get(), WICBitmapCacheOnLoad, &bitmap);
    if (FAILED(hr)) return hr;
    *out = bitmap.Detach();
    if (outW) *outW = w;
    if (outH) *outH = h;
    return S_OK;
}

std::unique_ptr<Wallpaper> CreateWallpaperFor(ItemType type) {
    switch (type) {
        case ItemType::Image: return CreateImageWallpaper();
        case ItemType::Gif: return CreateGifWallpaper();
        case ItemType::Video: return CreateVideoWallpaper();
        case ItemType::Web: return CreateWebWallpaper();
        case ItemType::Scene: return CreateSceneWallpaper();
    }
    return nullptr;
}

}  // namespace walley
