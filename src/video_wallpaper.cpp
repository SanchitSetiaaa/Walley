// Video wallpaper using the Media Foundation Media Engine in HWND rendering mode:
// hardware (DXVA) decoding, seamless looping, presentation handled by the engine itself.
#include "mfengine.h"
#include "wallpaper.h"

#include <cmath>

#include <shlwapi.h>

namespace walley {

namespace {

const wchar_t kVideoClass[] = L"WalleyVideo";

bool EnsureMediaFoundation() {
    static int state = 0;  // 0 = not tried, 1 = ok, -1 = failed
    if (state == 0) state = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE)) ? 1 : -1;
    return state == 1;
}

// Receives engine events on a Media Foundation worker thread and forwards them to the UI thread.
class EngineNotify : public IMFMediaEngineNotify {
public:
    explicit EngineNotify(HWND target) : target_(target) {}
    virtual ~EngineNotify() = default;
    void Detach() { InterlockedExchangePointer((void**)&target_, nullptr); }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IidMediaEngineNotify()) {
            *ppv = static_cast<IMFMediaEngineNotify*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&refs_); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG r = InterlockedDecrement(&refs_);
        if (r == 0) delete this;
        return (ULONG)r;
    }
    STDMETHODIMP EventNotify(DWORD event, DWORD_PTR param1, DWORD) override {
        HWND t = (HWND)InterlockedCompareExchangePointer((void**)&target_, nullptr, nullptr);
        if (t) PostMessageW(t, WM_WALLEY_VIDEO_EVENT, event, (LPARAM)param1);
        return S_OK;
    }

private:
    volatile LONG refs_ = 1;
    HWND target_;
};

}  // namespace

class VideoWallpaper : public Wallpaper {
public:
    ~VideoWallpaper() override {
        if (notify_) notify_->Detach();
        if (engine_) engine_->Shutdown();
        engineEx_.Reset();
        engine_.Reset();
        if (notify_) notify_->Release();
        if (video_) DestroyWindow(video_);
    }

    bool Create(HWND host, const Item& item, const Settings& s, std::wstring* error) override {
        host_ = host;
        fit_ = s.fit;
        if (!EnsureMediaFoundation()) {
            if (error) *error = L"Media Foundation is not available (Windows N edition without the Media Feature Pack?).";
            return false;
        }
        RegisterClassOnce();
        RECT rc;
        GetClientRect(host, &rc);
        video_ = CreateWindowExW(WS_EX_NOPARENTNOTIFY, kVideoClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0,
                                 rc.right, rc.bottom, host, nullptr, GetModuleHandleW(nullptr), this);
        if (!video_) {
            if (error) *error = L"Could not create video window.";
            return false;
        }

        ComPtr<IMFMediaEngineClassFactory> factory;
        HRESULT hr = CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
                                      IidMediaEngineClassFactory(), reinterpret_cast<void**>(factory.GetAddressOf()));
        ComPtr<IMFAttributes> attrs;
        if (SUCCEEDED(hr)) hr = MFCreateAttributes(&attrs, 2);
        notify_ = new EngineNotify(video_);
        if (SUCCEEDED(hr)) hr = attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, notify_);
        if (SUCCEEDED(hr)) hr = attrs->SetUINT64(MF_MEDIA_ENGINE_PLAYBACK_HWND, (UINT64)(ULONG_PTR)video_);
        if (SUCCEEDED(hr)) hr = factory->CreateInstance(0, attrs.Get(), &engine_);
        if (FAILED(hr)) {
            if (error) *error = FormatW(L"Could not create the media engine (0x%08X).", (unsigned)hr);
            return false;
        }
        engine_->QueryInterface(IidMediaEngineEx(), reinterpret_cast<void**>(engineEx_.GetAddressOf()));

        engine_->SetLoop(TRUE);
        engine_->SetAutoPlay(TRUE);
        ApplyAudio(s);
        // The engine expects a URL; local paths are passed as file:/// URLs.
        wchar_t urlBuf[4096];
        DWORD urlLen = 4096;
        std::wstring source = item.path;
        if (SUCCEEDED(UrlCreateFromPathW(item.path.c_str(), urlBuf, &urlLen, 0))) source = urlBuf;
        BSTR url = SysAllocString(source.c_str());
        hr = engine_->SetSource(url);
        SysFreeString(url);
        if (FAILED(hr)) {
            if (error) *error = FormatW(L"Could not open video (0x%08X).", (unsigned)hr);
            return false;
        }
        engine_->Play();
        return true;
    }

    void Resize(int, int) override { Layout(); }

    void SetPaused(bool paused) override {
        paused_ = paused;
        if (!engine_) return;
        if (paused) engine_->Pause();
        else engine_->Play();
    }

    void ApplySettings(const Settings& s) override {
        ApplyAudio(s);
        if (s.fit != fit_) {
            fit_ = s.fit;
            Layout();
        }
    }

    void Paint(HDC dc, const RECT& client) override {
        // The host only shows around the video (letterbox bars).
        FillRect(dc, &client, (HBRUSH)GetStockObject(BLACK_BRUSH));
    }

    std::wstring Error() const override { return error_; }

private:
    static void RegisterClassOnce() {
        static bool done = false;
        if (done) return;
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kVideoClass;
        wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
        RegisterClassExW(&wc);
        done = true;
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
        }
        auto* self = (VideoWallpaper*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
        switch (msg) {
            case WM_WALLEY_VIDEO_EVENT:
                if (self) self->OnEngineEvent((DWORD)wp, lp);
                return 0;
            case WM_ERASEBKGND:
                return 1;
            case WM_PAINT: {
                PAINTSTRUCT ps;
                BeginPaint(hwnd, &ps);
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_NCHITTEST:
                return HTTRANSPARENT;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    void OnEngineEvent(DWORD event, LPARAM param) {
        if (!engine_) return;
        switch (event) {
            case MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA:
            case MF_MEDIA_ENGINE_EVENT_FORMATCHANGE: {
                DWORD w = 0, h = 0;
                if (SUCCEEDED(engine_->GetNativeVideoSize(&w, &h)) && w && h) {
                    videoW_ = w;
                    videoH_ = h;
                }
                Layout();
                break;
            }
            case MF_MEDIA_ENGINE_EVENT_PLAYING:
                if (paused_) engine_->Pause();
                break;
            case MF_MEDIA_ENGINE_EVENT_ENDED:
                // SetLoop handles looping; this is a fallback for sources that refuse it.
                engine_->SetCurrentTime(0);
                if (!paused_) engine_->Play();
                break;
            case MF_MEDIA_ENGINE_EVENT_ERROR:
                error_ = FormatW(L"Video playback failed (error %d). The codec may not be installed.", (int)param);
                RequestPolicyUpdate();
                break;
        }
    }

    // The engine letterboxes the video inside its window, so "fill" and "center" are done by
    // sizing the window itself: the host clips whatever lies outside the monitor.
    void Layout() {
        if (!video_) return;
        RECT rc;
        GetClientRect(host_, &rc);
        int cw = rc.right, ch = rc.bottom;
        int x = 0, y = 0, w = cw, h = ch;
        if (videoW_ && videoH_ && fit_ != FitMode::Stretch) {
            D2D1_RECT_F r = FitRect(fit_, (float)videoW_, (float)videoH_, (float)cw, (float)ch);
            x = (int)floorf(r.left);
            y = (int)floorf(r.top);
            w = (int)ceilf(r.right) - x;
            h = (int)ceilf(r.bottom) - y;
        }
        SetWindowPos(video_, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        if (engineEx_) {
            RECT dst = {0, 0, w, h};
            MFARGB black = {0, 0, 0, 255};
            engineEx_->UpdateVideoStream(nullptr, &dst, &black);
        }
        InvalidateRect(host_, nullptr, TRUE);
    }

    void ApplyAudio(const Settings& s) {
        if (!engine_) return;
        engine_->SetMuted(s.muted || s.volume == 0);
        engine_->SetVolume(s.volume / 100.0);
    }

    HWND host_ = nullptr;
    HWND video_ = nullptr;
    EngineNotify* notify_ = nullptr;
    ComPtr<IMFMediaEngine> engine_;
    ComPtr<IMFMediaEngineEx> engineEx_;
    FitMode fit_ = FitMode::Fill;
    DWORD videoW_ = 0, videoH_ = 0;
    bool paused_ = false;
    std::wstring error_;
};

std::unique_ptr<Wallpaper> CreateVideoWallpaper() { return std::make_unique<VideoWallpaper>(); }

}  // namespace walley
