// Wallpaper renderer interface. One instance draws one host window (a monitor, or the whole
// virtual screen in span mode) by adding DirectComposition visuals under the host's root
// visual. All calls happen on the UI thread.
#pragma once

#include "gpu.h"
#include "settings.h"

#include <wincodec.h>

namespace walley {

struct HostContext {
    HWND hwnd = nullptr;                   // the host window (input, WebView2 parent)
    IDCompositionVisual* root = nullptr;   // add content visuals here
    int width = 0, height = 0;             // physical pixels
};

class Wallpaper {
public:
    virtual ~Wallpaper() = default;

    virtual bool Create(const HostContext& host, const Item& item, const Settings& settings, std::wstring* error) = 0;
    virtual void Resize(int width, int height) = 0;
    virtual void SetPaused(bool paused) = 0;
    virtual void ApplySettings(const Settings& settings) { (void)settings; }

    // Frame-driven wallpapers are ticked by the app. Returns the absolute time (seconds,
    // see NowSeconds) of the next desired tick, or a negative number when none is needed.
    virtual double Tick(double now) { (void)now; return -1; }

    // Audio: 128 values, 64 bands for the left channel followed by 64 for the right.
    virtual bool WantsAudio() const { return false; }
    virtual void OnAudio(const float* bands) { (void)bands; }

    // Desktop mouse input, in host client pixels (msg is WM_MOUSEMOVE, WM_LBUTTONDOWN, ...).
    virtual bool WantsMouse() const { return false; }
    virtual void OnMouse(UINT msg, int x, int y) { (void)msg; (void)x; (void)y; }

    // Last asynchronous error (e.g. a video that failed to decode), empty if none.
    virtual std::wstring Error() const { return {}; }
};

std::unique_ptr<Wallpaper> CreateImageWallpaper();
std::unique_ptr<Wallpaper> CreateGifWallpaper();
std::unique_ptr<Wallpaper> CreateVideoWallpaper();
std::unique_ptr<Wallpaper> CreateWebWallpaper();
std::unique_ptr<Wallpaper> CreateSceneWallpaper();

std::unique_ptr<Wallpaper> CreateWallpaperFor(ItemType type);

// Asks the app to re-check pause state, audio and mouse needs soon.
void RequestPolicyUpdate();

IWICImagingFactory* WicFactory();
double NowSeconds();

// Computes the destination rectangle of a (w x h) image inside a (cw x ch) area.
D2D1_RECT_F FitRect(FitMode mode, float w, float h, float cw, float ch);

// Loads an image file, downscaled to what is visible in (targetW x targetH) for the fit mode.
// Returns a 32bpp premultiplied BGRA WIC bitmap.
HRESULT LoadImageScaled(const std::wstring& path, UINT targetW, UINT targetH, FitMode mode,
                        IWICBitmapSource** out, UINT* outW, UINT* outH);

}  // namespace walley
