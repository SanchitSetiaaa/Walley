// Still images (GDI, drawn only on WM_PAINT: zero cost between repaints) and
// animated GIFs (Direct2D, decoded frame by frame so memory stays small).
#include "wallpaper.h"

#include <propvarutil.h>

namespace walley {

// ---------------------------------------------------------------------------------------------
// Still image

class ImageWallpaper : public Wallpaper {
public:
    ~ImageWallpaper() override { Release(); }

    bool Create(HWND host, const Item& item, const Settings& s, std::wstring* error) override {
        host_ = host;
        path_ = item.path;
        fit_ = s.fit;
        RECT rc;
        GetClientRect(host, &rc);
        if (!Load(rc.right, rc.bottom)) {
            if (error) *error = L"Could not load image: " + path_;
            return false;
        }
        InvalidateRect(host_, nullptr, FALSE);
        return true;
    }

    void Resize(int w, int h) override {
        Load(w, h);
        InvalidateRect(host_, nullptr, FALSE);
    }

    void SetPaused(bool) override {}

    void ApplySettings(const Settings& s) override {
        if (s.fit != fit_) {
            fit_ = s.fit;
            RECT rc;
            GetClientRect(host_, &rc);
            Resize(rc.right, rc.bottom);
        }
    }

    void Paint(HDC dc, const RECT& client) override {
        FillRect(dc, &client, (HBRUSH)GetStockObject(BLACK_BRUSH));
        if (!bitmap_) return;
        D2D1_RECT_F r = FitRect(fit_, (float)bw_, (float)bh_, (float)client.right, (float)client.bottom);
        HDC mem = CreateCompatibleDC(dc);
        HGDIOBJ old = SelectObject(mem, bitmap_);
        int dw = (int)(r.right - r.left + 0.5f), dh = (int)(r.bottom - r.top + 0.5f);
        if (dw == (int)bw_ && dh == (int)bh_) {
            BitBlt(dc, (int)r.left, (int)r.top, dw, dh, mem, 0, 0, SRCCOPY);
        } else {
            SetStretchBltMode(dc, HALFTONE);
            SetBrushOrgEx(dc, 0, 0, nullptr);
            StretchBlt(dc, (int)r.left, (int)r.top, dw, dh, mem, 0, 0, (int)bw_, (int)bh_, SRCCOPY);
        }
        SelectObject(mem, old);
        DeleteDC(mem);
    }

private:
    bool Load(int w, int h) {
        Release();
        ComPtr<IWICBitmapSource> src;
        if (FAILED(LoadImageScaled(path_, (UINT)w, (UINT)h, fit_, &src, &bw_, &bh_))) return false;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = (LONG)bw_;
        bi.bmiHeader.biHeight = -(LONG)bh_;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        bitmap_ = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bitmap_) return false;
        if (FAILED(src->CopyPixels(nullptr, bw_ * 4, bw_ * bh_ * 4, (BYTE*)bits))) { Release(); return false; }
        return true;
    }

    void Release() {
        if (bitmap_) DeleteObject(bitmap_);
        bitmap_ = nullptr;
    }

    HWND host_ = nullptr;
    std::wstring path_;
    FitMode fit_ = FitMode::Fill;
    HBITMAP bitmap_ = nullptr;
    UINT bw_ = 0, bh_ = 0;
};

std::unique_ptr<Wallpaper> CreateImageWallpaper() { return std::make_unique<ImageWallpaper>(); }

// ---------------------------------------------------------------------------------------------
// Animated GIF

class GifWallpaper : public Wallpaper {
public:
    bool Create(HWND host, const Item& item, const Settings& s, std::wstring* error) override {
        host_ = host;
        fit_ = s.fit;
        IWICImagingFactory* wic = WicFactory();
        if (!wic || FAILED(wic->CreateDecoderFromFilename(item.path.c_str(), nullptr, GENERIC_READ,
                                                          WICDecodeMetadataCacheOnDemand, &decoder_))) {
            if (error) *error = L"Could not open GIF: " + item.path;
            return false;
        }
        decoder_->GetFrameCount(&frameCount_);
        if (frameCount_ == 0) {
            if (error) *error = L"GIF has no frames.";
            return false;
        }
        ReadGlobalSize();
        nextFrameTime_ = NowSeconds();
        return true;
    }

    void Resize(int, int) override {
        if (target_) {
            RECT rc;
            GetClientRect(host_, &rc);
            target_->Resize(D2D1::SizeU((UINT32)rc.right, (UINT32)rc.bottom));
            Present();
        }
    }

    void SetPaused(bool paused) override {
        paused_ = paused;
        if (!paused) nextFrameTime_ = NowSeconds();
    }

    void ApplySettings(const Settings& s) override {
        fit_ = s.fit;
        Present();
    }

    double Tick(double now) override {
        if (paused_) return -1;
        if (now + 0.001 < nextFrameTime_) return nextFrameTime_;
        if (!EnsureTargets()) return now + 1.0;
        double delay = ComposeNextFrame();
        Present();
        if (frameCount_ <= 1) return -1;  // single frame: nothing more to do
        nextFrameTime_ = std::max(now, nextFrameTime_) + delay;
        if (nextFrameTime_ < now) nextFrameTime_ = now + delay;
        return nextFrameTime_;
    }

    void Paint(HDC, const RECT&) override { Present(); }

private:
    void ReadGlobalSize() {
        ComPtr<IWICMetadataQueryReader> meta;
        if (SUCCEEDED(decoder_->GetMetadataQueryReader(&meta))) {
            width_ = ReadUInt(meta.Get(), L"/logscrdesc/Width");
            height_ = ReadUInt(meta.Get(), L"/logscrdesc/Height");
        }
        if (!width_ || !height_) {
            ComPtr<IWICBitmapFrameDecode> f;
            if (SUCCEEDED(decoder_->GetFrame(0, &f))) f->GetSize(&width_, &height_);
        }
    }

    static UINT ReadUInt(IWICMetadataQueryReader* r, const wchar_t* name, UINT def = 0) {
        PROPVARIANT v;
        PropVariantInit(&v);
        UINT result = def;
        if (SUCCEEDED(r->GetMetadataByName(name, &v))) {
            if (v.vt == VT_UI2) result = v.uiVal;
            else if (v.vt == VT_UI1) result = v.bVal;
            else if (v.vt == VT_UI4) result = v.ulVal;
        }
        PropVariantClear(&v);
        return result;
    }

    bool EnsureTargets() {
        if (target_) return true;
        RECT rc;
        GetClientRect(host_, &rc);
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties();
        D2D1_HWND_RENDER_TARGET_PROPERTIES hp = D2D1::HwndRenderTargetProperties(
            host_, D2D1::SizeU((UINT32)rc.right, (UINT32)rc.bottom), D2D1_PRESENT_OPTIONS_IMMEDIATELY);
        if (FAILED(D2DFactory()->CreateHwndRenderTarget(props, hp, &target_))) return false;
        if (FAILED(target_->CreateCompatibleRenderTarget(D2D1::SizeF((float)width_, (float)height_), &compose_))) {
            target_.Reset();
            return false;
        }
        compose_->BeginDraw();
        compose_->Clear(D2D1::ColorF(0, 0, 0, 0));
        compose_->EndDraw();
        frame_ = 0;
        pendingDisposal_ = 0;
        return true;
    }

    // Draws the next frame into the compose target, honouring GIF disposal rules.
    // Returns the frame delay in seconds.
    double ComposeNextFrame() {
        ComPtr<IWICBitmapFrameDecode> f;
        if (FAILED(decoder_->GetFrame(frame_, &f))) return 0.1;
        ComPtr<IWICMetadataQueryReader> meta;
        UINT left = 0, top = 0, disposal = 0, delay = 10;
        if (SUCCEEDED(f->GetMetadataQueryReader(&meta))) {
            left = ReadUInt(meta.Get(), L"/imgdesc/Left");
            top = ReadUInt(meta.Get(), L"/imgdesc/Top");
            disposal = ReadUInt(meta.Get(), L"/grctlext/Disposal");
            delay = ReadUInt(meta.Get(), L"/grctlext/Delay", 10);
        }
        if (delay < 2) delay = 10;  // browsers treat 0/1 as 100 ms

        ComPtr<IWICFormatConverter> conv;
        WicFactory()->CreateFormatConverter(&conv);
        ComPtr<ID2D1Bitmap> bmp;
        if (conv && SUCCEEDED(conv->Initialize(f.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                                nullptr, 0, WICBitmapPaletteTypeCustom))) {
            compose_->CreateBitmapFromWicBitmap(conv.Get(), nullptr, &bmp);
        }

        compose_->BeginDraw();
        // Apply the disposal requested by the previous frame.
        if (pendingDisposal_ == 2) {
            compose_->PushAxisAlignedClip(prevRect_, D2D1_ANTIALIAS_MODE_ALIASED);
            compose_->Clear(D2D1::ColorF(0, 0, 0, 0));
            compose_->PopAxisAlignedClip();
        } else if (pendingDisposal_ == 3 && saved_) {
            compose_->Clear(D2D1::ColorF(0, 0, 0, 0));
            compose_->DrawBitmap(saved_.Get());
        }
        if (disposal == 3) {
            // Keep a copy of the canvas so it can be restored after this frame.
            ComPtr<ID2D1Bitmap> canvas;
            compose_->GetBitmap(&canvas);
            if (!saved_) {
                compose_->CreateBitmap(D2D1::SizeU(width_, height_),
                                       D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)),
                                       &saved_);
            }
            compose_->EndDraw();
            if (saved_ && canvas) saved_->CopyFromBitmap(nullptr, canvas.Get(), nullptr);
            compose_->BeginDraw();
        }
        if (bmp) {
            D2D1_SIZE_F sz = bmp->GetSize();
            prevRect_ = D2D1::RectF((float)left, (float)top, (float)left + sz.width, (float)top + sz.height);
            compose_->DrawBitmap(bmp.Get(), prevRect_);
        }
        HRESULT hr = compose_->EndDraw();
        if (hr == (HRESULT)D2DERR_RECREATE_TARGET) Reset();
        pendingDisposal_ = disposal;
        frame_ = (frame_ + 1) % frameCount_;
        if (frame_ == 0) pendingDisposal_ = 2, prevRect_ = D2D1::RectF(0, 0, (float)width_, (float)height_);
        return delay / 100.0;
    }

    void Present() {
        if (!target_ || !compose_) return;
        ComPtr<ID2D1Bitmap> canvas;
        compose_->GetBitmap(&canvas);
        D2D1_SIZE_F size = target_->GetSize();
        target_->BeginDraw();
        target_->Clear(D2D1::ColorF(0, 0, 0, 1));
        if (canvas) {
            D2D1_RECT_F r = FitRect(fit_, (float)width_, (float)height_, size.width, size.height);
            target_->DrawBitmap(canvas.Get(), r, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
        if (target_->EndDraw() == (HRESULT)D2DERR_RECREATE_TARGET) Reset();
        ValidateRect(host_, nullptr);
    }

    void Reset() {
        saved_.Reset();
        compose_.Reset();
        target_.Reset();
    }

    HWND host_ = nullptr;
    FitMode fit_ = FitMode::Fill;
    ComPtr<IWICBitmapDecoder> decoder_;
    ComPtr<ID2D1HwndRenderTarget> target_;
    ComPtr<ID2D1BitmapRenderTarget> compose_;
    ComPtr<ID2D1Bitmap> saved_;
    UINT frameCount_ = 0, frame_ = 0, width_ = 0, height_ = 0, pendingDisposal_ = 0;
    D2D1_RECT_F prevRect_{};
    double nextFrameTime_ = 0;
    bool paused_ = false;
};

std::unique_ptr<Wallpaper> CreateGifWallpaper() { return std::make_unique<GifWallpaper>(); }

}  // namespace walley
