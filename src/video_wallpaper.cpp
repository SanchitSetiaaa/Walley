// Video wallpaper: the Media Foundation Media Engine in frame-server mode. Decoding runs on
// the GPU (DXVA) with the shared Direct3D device; each new frame is copied GPU-to-GPU into a
// DirectComposition swap chain, paced by the frame-rate cap. Nothing touches system memory.
#include "mfengine.h"
#include "log.h"
#include "wallpaper.h"

#include <cmath>

#include <shlwapi.h>

namespace walley {

namespace {

const wchar_t kVideoMsgClass[] = L"WalleyVideoEvents";

bool EnsureMediaFoundation() {
    static int state = 0;  // 0 = not tried, 1 = ok, -1 = failed
    if (state == 0) {
        HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
        state = SUCCEEDED(hr) ? 1 : -1;
        if (FAILED(hr)) Log(L"Video: MFStartup failed (0x%08X)", (unsigned)hr);
    }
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
    STDMETHODIMP EventNotify(DWORD event, DWORD_PTR param1, DWORD param2) override {
        HWND t = (HWND)InterlockedCompareExchangePointer((void**)&target_, nullptr, nullptr);
        if (t) PostMessageW(t, WM_WALLEY_VIDEO_EVENT, event, (LPARAM)(event == MF_MEDIA_ENGINE_EVENT_ERROR ? param2 : param1));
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
        engine_.Reset();
        if (notify_) notify_->Release();
        if (msgWnd_) DestroyWindow(msgWnd_);
        if (root_ && surface_.visual()) root_->RemoveVisual(surface_.visual());
    }

    bool Create(const HostContext& host, const Item& item, const Settings& s, std::wstring* error) override {
        root_ = host.root;
        fit_ = s.fit;
        fps_ = s.fps;
        path_ = item.path;
        if (!EnsureMediaFoundation()) {
            if (error) *error = L"Media Foundation is not available (Windows N edition without the Media Feature Pack?).";
            return false;
        }
        if (!surface_.Create(host.width, host.height)) {
            if (error) *error = L"Could not create a GPU surface (see the log).";
            return false;
        }
        root_->AddVisual(surface_.visual(), FALSE, nullptr);
        ClearToBlack(true);
        CommitComposition();

        RegisterClassOnce();
        msgWnd_ = CreateWindowExW(0, kVideoMsgClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                  GetModuleHandleW(nullptr), this);
        if (!msgWnd_) {
            if (error) *error = L"Could not create the video event window.";
            return false;
        }

        ComPtr<IMFMediaEngineClassFactory> factory;
        HRESULT hr = CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
                                      IidMediaEngineClassFactory(), reinterpret_cast<void**>(factory.GetAddressOf()));
        ComPtr<IMFAttributes> attrs;
        if (SUCCEEDED(hr)) hr = MFCreateAttributes(&attrs, 3);
        notify_ = new EngineNotify(msgWnd_);
        if (SUCCEEDED(hr)) hr = attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, notify_);
        if (SUCCEEDED(hr)) hr = attrs->SetUINT32(MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM);
        if (SUCCEEDED(hr)) {
            if (IMFDXGIDeviceManager* mgr = GetVideoDeviceManager()) {
                hr = attrs->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, mgr);
            } else {
                Log(L"Video: no DXGI device manager, decoding in software");
            }
        }
        if (SUCCEEDED(hr)) hr = factory->CreateInstance(0, attrs.Get(), &engine_);
        if (FAILED(hr)) {
            Log(L"Video: media engine creation failed (0x%08X)", (unsigned)hr);
            if (error) *error = FormatW(L"Could not create the media engine (0x%08X).", (unsigned)hr);
            return false;
        }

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
            Log(L"Video: SetSource(%ls) failed (0x%08X)", source.c_str(), (unsigned)hr);
            if (error) *error = FormatW(L"Could not open video (0x%08X).", (unsigned)hr);
            return false;
        }
        engine_->Play();
        Log(L"Video: opening %ls", item.path.c_str());
        return true;
    }

    void Resize(int w, int h) override {
        rtv_.Reset();
        surface_.Resize(w, h);
        ClearToBlack(true);
        lastPts_ = -1;  // redraw the current frame at the new size
    }

    void SetPaused(bool paused) override {
        paused_ = paused;
        if (!engine_) return;
        if (paused) engine_->Pause();
        else engine_->Play();
    }

    void ApplySettings(const Settings& s) override {
        ApplyAudio(s);
        fps_ = s.fps;
        if (s.fit != fit_) {
            fit_ = s.fit;
            lastPts_ = -1;
        }
    }

    double Tick(double now) override {
        if (paused_ || !engine_) return -1;
        if (ready_) DrawFrame();
        // Videos are rarely above 60 fps; never poll faster than that or the cap.
        int rate = std::clamp(fps_, 5, 60);
        return now + 1.0 / rate;
    }

    std::wstring Error() const override { return error_; }

private:
    static void RegisterClassOnce() {
        static bool done = false;
        if (done) return;
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kVideoMsgClass;
        RegisterClassExW(&wc);
        done = true;
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
        }
        auto* self = (VideoWallpaper*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
        if (msg == WM_WALLEY_VIDEO_EVENT) {
            if (self) self->OnEngineEvent((DWORD)wp, lp);
            return 0;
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
                    ready_ = true;
                    lastPts_ = -1;
                    Log(L"Video: %ux%u", (unsigned)w, (unsigned)h);
                } else if (!engine_->HasVideo()) {
                    error_ = L"The file has no video stream.";
                    RequestPolicyUpdate();
                }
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
                Log(L"Video: playback error (hr 0x%08X) for %ls", (unsigned)param, path_.c_str());
                error_ = FormatW(L"Video playback failed (0x%08X). The codec may not be installed.", (unsigned)param);
                RequestPolicyUpdate();
                break;
        }
    }

    bool EnsureRtv() {
        if (rtv_) return true;
        Gpu* gpu = GetGpu();
        ComPtr<ID3D11Texture2D> tex;
        if (!gpu || FAILED(surface_.BackBuffer(&tex))) return false;
        return SUCCEEDED(gpu->d3d->CreateRenderTargetView(tex.Get(), nullptr, &rtv_));
    }

    void ClearToBlack(bool present) {
        Gpu* gpu = GetGpu();
        if (!gpu || !EnsureRtv()) return;
        const float black[4] = {0, 0, 0, 1};
        gpu->context->ClearRenderTargetView(rtv_.Get(), black);
        if (present) {
            rtv_.Reset();  // the back buffer rotates after a flip present
            surface_.Present();
        }
    }

    void DrawFrame() {
        LONGLONG pts = 0;
        if (engine_->OnVideoStreamTick(&pts) != S_OK) return;  // S_FALSE: no new frame yet
        if (pts == lastPts_) return;
        lastPts_ = pts;

        const float cw = (float)surface_.width(), ch = (float)surface_.height();
        const float vw = (float)videoW_, vh = (float)videoH_;
        MFVideoNormalizedRect src = {0, 0, 1, 1};
        RECT dst = {0, 0, surface_.width(), surface_.height()};
        bool fullCover = true;
        switch (fit_) {
            case FitMode::Fill: {
                // Crop the source so it covers the whole surface.
                float scale = std::max(cw / vw, ch / vh);
                float sw = std::min(1.0f, cw / scale / vw), sh = std::min(1.0f, ch / scale / vh);
                src.left = (1 - sw) / 2;
                src.right = src.left + sw;
                src.top = (1 - sh) / 2;
                src.bottom = src.top + sh;
                break;
            }
            case FitMode::Fit:
            case FitMode::Stretch:
                // The engine keeps the aspect ratio and fills the rest with the border colour.
                break;
            default: {  // Center: native size, centred, cropped if larger than the screen
                float sw = std::min(1.0f, cw / vw), sh = std::min(1.0f, ch / vh);
                src.left = (1 - sw) / 2;
                src.right = src.left + sw;
                src.top = (1 - sh) / 2;
                src.bottom = src.top + sh;
                LONG w = (LONG)std::min(cw, vw), h = (LONG)std::min(ch, vh);
                dst.left = (LONG)((cw - w) / 2);
                dst.top = (LONG)((ch - h) / 2);
                dst.right = dst.left + w;
                dst.bottom = dst.top + h;
                fullCover = (w >= (LONG)cw && h >= (LONG)ch);
                break;
            }
        }
        if (!fullCover) ClearToBlack(false);

        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(surface_.BackBuffer(&tex))) return;
        MFARGB black = {0, 0, 0, 255};
        HRESULT hr = engine_->TransferVideoFrame(tex.Get(), &src, &dst, &black);
        if (FAILED(hr)) {
            if (!loggedTransferError_) Log(L"Video: TransferVideoFrame failed (0x%08X)", (unsigned)hr);
            loggedTransferError_ = true;
            return;
        }
        tex.Reset();
        rtv_.Reset();
        surface_.Present();
    }

    void ApplyAudio(const Settings& s) {
        if (!engine_) return;
        engine_->SetMuted(s.muted || s.volume == 0);
        engine_->SetVolume(s.volume / 100.0);
    }

    IDCompositionVisual* root_ = nullptr;
    Surface surface_;
    ComPtr<ID3D11RenderTargetView> rtv_;
    HWND msgWnd_ = nullptr;
    EngineNotify* notify_ = nullptr;
    ComPtr<IMFMediaEngine> engine_;
    std::wstring path_;
    FitMode fit_ = FitMode::Fill;
    int fps_ = 30;
    DWORD videoW_ = 0, videoH_ = 0;
    LONGLONG lastPts_ = -1;
    bool ready_ = false;
    bool paused_ = false;
    bool loggedTransferError_ = false;
    std::wstring error_;
};

std::unique_ptr<Wallpaper> CreateVideoWallpaper() { return std::make_unique<VideoWallpaper>(); }

}  // namespace walley
