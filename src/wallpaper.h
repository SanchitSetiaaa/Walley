// Wallpaper renderer interface. One instance draws one host window (a monitor, or the
// whole virtual screen in span mode). All calls happen on the UI thread.
#pragma once

#include "settings.h"

#include <d2d1.h>
#include <wincodec.h>

namespace walley {

class Wallpaper {
public:
    virtual ~Wallpaper() = default;

    // host: child window of the desktop that this wallpaper draws into.
    virtual bool Create(HWND host, const Item& item, const Settings& settings, std::wstring* error) = 0;
    virtual void Resize(int width, int height) = 0;
    virtual void SetPaused(bool paused) = 0;
    virtual void ApplySettings(const Settings& settings) { (void)settings; }

    // Frame-driven wallpapers (scenes, animated images) are ticked by the app.
    // Returns the absolute time (seconds, QPC based) of the next desired tick, or a negative
    // number when no further ticks are needed.
    virtual double Tick(double now) { (void)now; return -1; }

    virtual void Paint(HDC dc, const RECT& client) { FillRect(dc, &client, (HBRUSH)GetStockObject(BLACK_BRUSH)); }

    // Audio: 128 values, 64 bands for the left channel followed by 64 for the right.
    virtual bool WantsAudio() const { return false; }
    virtual void OnAudio(const float* bands) { (void)bands; }

    // Desktop mouse input, in host client coordinates (msg is WM_MOUSEMOVE, WM_LBUTTONDOWN, ...).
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

// Asks the app to re-check pause state, audio and mouse needs soon (e.g. a web page just
// registered an audio listener).
void RequestPolicyUpdate();

// Shared graphics helpers (lazy singletons).
ID2D1Factory* D2DFactory();
IWICImagingFactory* WicFactory();
double NowSeconds();

// Computes the destination rectangle of a (w x h) image inside a (cw x ch) area.
D2D1_RECT_F FitRect(FitMode mode, float w, float h, float cw, float ch);

// Loads an image file scaled to (maxW x maxH) according to the fit mode ("Fill" crops later via FitRect).
// Returns a 32bpp premultiplied BGRA WIC bitmap source.
HRESULT LoadImageScaled(const std::wstring& path, UINT targetW, UINT targetH, FitMode mode,
                        IWICBitmapSource** out, UINT* outW, UINT* outH);

}  // namespace walley
