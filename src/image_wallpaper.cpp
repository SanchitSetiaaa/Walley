// Still images (drawn once, then cost nothing) and animated GIFs (decoded frame by frame so
// memory stays small), both rendered with Direct2D into a composition surface.
#include "log.h"
#include "wallpaper.h"

#include <propvarutil.h>

namespace walley {

// ---------------------------------------------------------------------------------------------
// Still image

class ImageWallpaper : public Wallpaper {
public:
    bool Create(const HostContext& host, const Item& item, const Settings& s, std::wstring* error) override {
        root_ = host.root;
        path_ = item.path;
        fit_ = s.fit;
        if (!surface_.Create(host.width, host.height)) {
            if (error) *error = L"Could not create a GPU surface.";
            return false;
        }
        root_->AddVisual(surface_.visual(), FALSE, nullptr);
        if (!Draw()) {
            if (error) *error = L"Could not load image: " + path_;
            return false;
        }
        CommitComposition();
        return true;
    }

    ~ImageWallpaper() override {
        if (root_ && surface_.visual()) root_->RemoveVisual(surface_.visual());
    }

    void Resize(int w, int h) override {
        if (surface_.Resize(w, h)) Draw();
    }

    void SetPaused(bool) override {}

    void ApplySettings(const Settings& s) override {
        if (s.fit != fit_) {
            fit_ = s.fit;
            Draw();
        }
    }

private:
    bool Draw() {
        ComPtr<IWICBitmapSource> src;
        UINT w = 0, h = 0;
        HRESULT hr = LoadImageScaled(path_, (UINT)surface_.width(), (UINT)surface_.height(), fit_, &src, &w, &h);
        if (FAILED(hr)) {
            Log(L"Image: could not decode %ls (0x%08X)", path_.c_str(), (unsigned)hr);
            return false;
        }
        ID2D1DeviceContext* dc = surface_.BeginDraw();
        if (!dc) return false;
        ComPtr<ID2D1Bitmap> bmp;
        dc->CreateBitmapFromWicBitmap(src.Get(), nullptr, &bmp);
        dc->Clear(D2D1::ColorF(0, 0, 0, 1));
        if (bmp) {
            D2D1_RECT_F r = FitRect(fit_, (float)w, (float)h, (float)surface_.width(), (float)surface_.height());
            dc->DrawBitmap(bmp.Get(), r, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
        surface_.EndDraw();
        return bmp != nullptr;
    }

    IDCompositionVisual* root_ = nullptr;
    Surface surface_;
    std::wstring path_;
    FitMode fit_ = FitMode::Fill;
};

std::unique_ptr<Wallpaper> CreateImageWallpaper() { return std::make_unique<ImageWallpaper>(); }

// ---------------------------------------------------------------------------------------------
// Animated GIF

class GifWallpaper : public Wallpaper {
public:
    ~GifWallpaper() override {
        if (root_ && surface_.visual()) root_->RemoveVisual(surface_.visual());
    }

    bool Create(const HostContext& host, const Item& item, const Settings& s, std::wstring* error) override {
        root_ = host.root;
        fit_ = s.fit;
        IWICImagingFactory* wic = WicFactory();
        HRESULT hr = wic ? wic->CreateDecoderFromFilename(item.path.c_str(), nullptr, GENERIC_READ,
                                                          WICDecodeMetadataCacheOnDemand, &decoder_)
                         : E_FAIL;
        if (FAILED(hr)) {
            if (error) *error = L"Could not open GIF: " + item.path;
            return false;
        }
        decoder_->GetFrameCount(&frameCount_);
        if (frameCount_ == 0) {
            if (error) *error = L"GIF has no frames.";
            return false;
        }
        ReadGlobalSize();
        if (!surface_.Create(host.width, host.height)) {
            if (error) *error = L"Could not create a GPU surface.";
            return false;
        }
        root_->AddVisual(surface_.visual(), FALSE, nullptr);
        CommitComposition();
        nextFrameTime_ = NowSeconds();
        return true;
    }

    void Resize(int w, int h) override {
        if (surface_.Resize(w, h)) Present();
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
        if (!EnsureCompose()) return now + 1.0;
        double delay = ComposeNextFrame();
        Present();
        if (frameCount_ <= 1) return -1;
        nextFrameTime_ = std::max(now, nextFrameTime_) + delay;
        if (nextFrameTime_ < now) nextFrameTime_ = now + delay;
        return nextFrameTime_;
    }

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

    bool EnsureCompose() {
        if (compose_) return true;
        // The compose target belongs to the surface's Direct2D context.
        ID2D1DeviceContext* dc = surface_.BeginDraw();
        if (!dc) return false;
        dc->Clear(D2D1::ColorF(0, 0, 0, 1));
        HRESULT hr = dc->CreateCompatibleRenderTarget(D2D1::SizeF((float)width_, (float)height_), &compose_);
        surface_.EndDraw();
        if (FAILED(hr)) return false;
        dc_ = dc;
        compose_->BeginDraw();
        compose_->Clear(D2D1::ColorF(0, 0, 0, 0));
        compose_->EndDraw();
        frame_ = 0;
        pendingDisposal_ = 0;
        return true;
    }

    // Draws the next frame into the compose target, honouring GIF disposal rules.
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
        if (pendingDisposal_ == 2) {
            compose_->PushAxisAlignedClip(prevRect_, D2D1_ANTIALIAS_MODE_ALIASED);
            compose_->Clear(D2D1::ColorF(0, 0, 0, 0));
            compose_->PopAxisAlignedClip();
        } else if (pendingDisposal_ == 3 && saved_) {
            compose_->Clear(D2D1::ColorF(0, 0, 0, 0));
            compose_->DrawBitmap(saved_.Get());
        }
        if (disposal == 3) {
            ComPtr<ID2D1Bitmap> canvas;
            compose_->GetBitmap(&canvas);
            if (!saved_) {
                compose_->CreateBitmap(D2D1::SizeU(width_, height_),
                                       D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                                                D2D1_ALPHA_MODE_PREMULTIPLIED)),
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
        compose_->EndDraw();
        pendingDisposal_ = disposal;
        frame_ = (frame_ + 1) % frameCount_;
        if (frame_ == 0) {
            pendingDisposal_ = 2;
            prevRect_ = D2D1::RectF(0, 0, (float)width_, (float)height_);
        }
        return delay / 100.0;
    }

    void Present() {
        if (!compose_) return;
        ComPtr<ID2D1Bitmap> canvas;
        compose_->GetBitmap(&canvas);
        ID2D1DeviceContext* dc = surface_.BeginDraw();
        if (!dc) return;
        dc->Clear(D2D1::ColorF(0, 0, 0, 1));
        if (canvas) {
            D2D1_RECT_F r = FitRect(fit_, (float)width_, (float)height_, (float)surface_.width(), (float)surface_.height());
            dc->DrawBitmap(canvas.Get(), r, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
        surface_.EndDraw();
    }

    IDCompositionVisual* root_ = nullptr;
    Surface surface_;
    FitMode fit_ = FitMode::Fill;
    ComPtr<IWICBitmapDecoder> decoder_;
    ID2D1DeviceContext* dc_ = nullptr;
    ComPtr<ID2D1BitmapRenderTarget> compose_;
    ComPtr<ID2D1Bitmap> saved_;
    UINT frameCount_ = 0, frame_ = 0, width_ = 0, height_ = 0, pendingDisposal_ = 0;
    D2D1_RECT_F prevRect_{};
    double nextFrameTime_ = 0;
    bool paused_ = false;
};

std::unique_ptr<Wallpaper> CreateGifWallpaper() { return std::make_unique<GifWallpaper>(); }

}  // namespace walley
