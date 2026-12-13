// HTML wallpapers rendered by WebView2 (the Edge runtime that ships with Windows 10/11).
// Implements the Wallpaper Engine web API subset most wallpapers use:
//   window.wallpaperRegisterAudioListener(cb)        128 audio bands at ~30 Hz
//   window.wallpaperPropertyListener.applyUserProperties / applyGeneralProperties / setPaused
// When paused, the page is snapshotted, hidden and suspended so it uses no CPU or GPU.
#include "wallpaper.h"

#include "json.h"

#include <shlwapi.h>

#include "WebView2.h"

namespace walley {

namespace {

// IIDs of the WebView2 interfaces used here (from WebView2.h; MinGW has no __uuidof for them).
const IID IID_EnvCompleted = {0x4e8a3389, 0xc9d8, 0x4bd2, {0xb6, 0xb5, 0x12, 0x4f, 0xee, 0x6c, 0xc1, 0x4d}};
const IID IID_ControllerCompleted = {0x6c4819f3, 0xc9b7, 0x4260, {0x81, 0x27, 0xc9, 0xf5, 0xbd, 0xe7, 0xf6, 0x8c}};
const IID IID_WebMessageReceived = {0x57213f19, 0x00e6, 0x49fa, {0x8e, 0x07, 0x89, 0x8e, 0xa0, 0x1e, 0xcb, 0xd2}};
const IID IID_NavigationCompleted = {0xd33a35bf, 0x1c49, 0x4f98, {0x93, 0xab, 0x00, 0x6e, 0x05, 0x33, 0xfe, 0x1c}};
const IID IID_TrySuspendCompleted = {0x00f206a7, 0x9d17, 0x4605, {0x91, 0xf6, 0x4e, 0x8e, 0x4d, 0xe1, 0x92, 0xe3}};
const IID IID_CapturePreviewCompleted = {0x697e05e9, 0x3d8f, 0x45fa, {0x96, 0xf4, 0x8f, 0xfe, 0x1e, 0xde, 0xda, 0xf5}};
const IID IID_WebView2_3 = {0xA0D6DF20, 0x3B92, 0x416D, {0xAA, 0x0C, 0x43, 0x7A, 0x9C, 0x72, 0x78, 0x57}};
const IID IID_WebView2_8 = {0xE9632730, 0x6E1E, 0x43AB, {0xB7, 0xB8, 0x7B, 0x2C, 0x9E, 0x62, 0xE0, 0x94}};
const IID IID_WebView2_19 = {0x6921f954, 0x79b0, 0x437f, {0xa9, 0x97, 0xc8, 0x58, 0x11, 0x89, 0x7c, 0x68}};
const IID IID_Controller2 = {0xc979903e, 0xd4ca, 0x4228, {0x92, 0xeb, 0x47, 0xee, 0x3f, 0xa9, 0x6e, 0xab}};

// Generic COM callback object wrapping a lambda.
template <typename Iface, typename... Args>
class Callback : public Iface {
public:
    using Fn = std::function<HRESULT(Args...)>;
    Callback(const IID& iid, Fn fn) : iid_(iid), fn_(std::move(fn)) {}
    virtual ~Callback() = default;
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == iid_) {
            *ppv = static_cast<Iface*>(this);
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
    STDMETHODIMP Invoke(Args... args) override { return fn_ ? fn_(args...) : S_OK; }

private:
    volatile LONG refs_ = 1;
    IID iid_;
    Fn fn_;
};

template <typename Iface, typename... Args, typename F>
ComPtr<Iface> MakeCallback(const IID& iid, F fn) {
    ComPtr<Iface> p;
    p.Attach(new Callback<Iface, Args...>(iid, typename Callback<Iface, Args...>::Fn(std::move(fn))));
    return p;
}

using CreateEnvFn = HRESULT(STDAPICALLTYPE*)(PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions*,
                                              ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);

// One browser environment (and therefore one set of Edge processes) is shared by every web wallpaper.
class SharedEnvironment {
public:
    static SharedEnvironment& Get() {
        static SharedEnvironment env;
        return env;
    }

    // The Edge processes live only while at least one web wallpaper exists.
    void AddUser() { ++users_; }
    void RemoveUser() {
        if (--users_ <= 0) {
            users_ = 0;
            if (!creating_) env_.Reset();
        }
    }

    void Request(std::function<void(ICoreWebView2Environment*, HRESULT)> cb) {
        if (env_) { cb(env_.Get(), S_OK); return; }
        waiting_.push_back(std::move(cb));
        if (creating_) return;
        creating_ = true;

        HMODULE loader = LoadLibraryW(JoinPath(ExeDirectory(), L"WebView2Loader.dll").c_str());
        if (!loader) loader = LoadLibraryW(L"WebView2Loader.dll");
        auto create = loader ? (CreateEnvFn)(void*)GetProcAddress(loader, "CreateCoreWebView2EnvironmentWithOptions") : nullptr;
        if (!create) { Finish(nullptr, HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND)); return; }

        // Lean browser flags: no autoplay gate, no background services.
        SetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS",
                                L"--autoplay-policy=no-user-gesture-required --disable-background-networking "
                                L"--disable-component-update --disable-sync --disable-default-apps "
                                L"--disable-features=msSmartScreenProtection,msEdgeTranslate,TranslateUI,Translate "
                                L"--no-first-run --disable-breakpad");
        std::wstring dataDir = JoinPath(LocalDataDirectory(), L"WebView2");
        auto handler = MakeCallback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, HRESULT, ICoreWebView2Environment*>(
            IID_EnvCompleted, [this](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
                Finish(env, hr);
                return S_OK;
            });
        HRESULT hr = create(nullptr, dataDir.c_str(), nullptr, handler.Get());
        if (FAILED(hr)) Finish(nullptr, hr);
    }

private:
    void Finish(ICoreWebView2Environment* env, HRESULT hr) {
        creating_ = false;
        if (env && SUCCEEDED(hr)) env_ = env;
        auto list = std::move(waiting_);
        waiting_.clear();
        for (auto& cb : list) cb(env_.Get(), env_ ? S_OK : (FAILED(hr) ? hr : E_FAIL));
    }

    ComPtr<ICoreWebView2Environment> env_;
    std::vector<std::function<void(ICoreWebView2Environment*, HRESULT)>> waiting_;
    bool creating_ = false;
    int users_ = 0;
};

// Injected into every page before its own scripts run.
const wchar_t kBootstrap[] = LR"JS(
(() => {
  if (window.__walley) return;
  window.__walley = true;
  const audio = [];
  const post = (m) => { try { chrome.webview.postMessage(m); } catch (_) {} };
  window.wallpaperRegisterAudioListener = (cb) => { if (typeof cb === 'function') { audio.push(cb); post('audio:on'); } };
  const noop = () => {};
  window.wallpaperRegisterMediaStatusListener = noop;
  window.wallpaperRegisterMediaPropertiesListener = noop;
  window.wallpaperRegisterMediaThumbnailListener = noop;
  window.wallpaperRegisterMediaPlaybackListener = noop;
  window.wallpaperRegisterMediaTimelineListener = noop;
  window.wallpaperRequestRandomFileForProperty = noop;
  const listener = () => window.wallpaperPropertyListener || {};
  let btn = 0;
  const fire = (type, x, y, button) => {
    const r = window.devicePixelRatio || 1;
    const cx = x / r, cy = y / r;
    const el = document.elementFromPoint(cx, cy) || document.body || document.documentElement;
    if (!el) return;
    const init = { bubbles: true, cancelable: true, view: window, clientX: cx, clientY: cy,
                   screenX: cx, screenY: cy, button: button, buttons: btn };
    const ptype = { mousemove: 'pointermove', mousedown: 'pointerdown', mouseup: 'pointerup' }[type];
    if (ptype && window.PointerEvent)
      el.dispatchEvent(new PointerEvent(ptype, Object.assign({ pointerId: 1, pointerType: 'mouse', isPrimary: true }, init)));
    el.dispatchEvent(new MouseEvent(type, init));
  };
  chrome.webview.addEventListener('message', (e) => {
    const m = e.data;
    if (!m || typeof m !== 'object') return;
    switch (m.t) {
      case 'a': for (const cb of audio) { try { cb(m.d); } catch (err) { console.error(err); } } break;
      case 'p': { const l = listener(); if (l.applyUserProperties) try { l.applyUserProperties(m.d); } catch (err) { console.error(err); } break; }
      case 'g': { const l = listener(); if (l.applyGeneralProperties) try { l.applyGeneralProperties(m.d); } catch (err) { console.error(err); } break; }
      case 'z': { const l = listener(); if (l.setPaused) try { l.setPaused(m.d); } catch (err) { console.error(err); } break; }
      case 'm': {
        const [type, x, y, b] = m.d;
        if (type === 'mousedown') btn |= (1 << b);
        if (type === 'mouseup') btn &= ~(1 << b);
        fire(type, x, y, b);
        if (type === 'mouseup' && b === 0) fire('click', x, y, 0);
        break;
      }
    }
  });
  const ready = () => post('ready');
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', ready); else ready();
  window.addEventListener('load', ready);
})();
)JS";

}  // namespace

class WebWallpaper : public Wallpaper {
public:
    WebWallpaper() { SharedEnvironment::Get().AddUser(); }
    ~WebWallpaper() override {
        alive_.reset();
        webview_.Reset();
        if (controller_) controller_->Close();
        controller_.Reset();
        if (snapshot_) DeleteObject(snapshot_);
        SharedEnvironment::Get().RemoveUser();
    }

    bool Create(HWND host, const Item& item, const Settings& s, std::wstring* error) override {
        host_ = host;
        settings_ = s;
        path_ = item.path;
        properties_ = item.properties;
        if (!FileExists(path_)) {
            if (error) *error = L"File not found: " + path_;
            return false;
        }
        std::weak_ptr<int> weak = alive_;
        SharedEnvironment::Get().Request([this, weak](ICoreWebView2Environment* env, HRESULT hr) {
            if (weak.expired()) return;
            if (!env) {
                error_ = FormatW(L"WebView2 runtime is not available (0x%08X). Install the Microsoft Edge WebView2 Runtime.",
                                 (unsigned)hr);
                return;
            }
            CreateController(env);
        });
        return true;
    }

    void Resize(int w, int h) override {
        if (controller_) controller_->put_Bounds(RECT{0, 0, w, h});
    }

    void SetPaused(bool paused) override {
        if (paused == paused_) return;
        paused_ = paused;
        if (!webview_) return;
        PostJson("{\"t\":\"z\",\"d\":" + std::string(paused ? "true" : "false") + "}");
        if (paused) SnapshotAndSuspend();
        else Resume();
    }

    void ApplySettings(const Settings& s) override {
        settings_ = s;
        ApplyMute();
        SendGeneralProperties();
    }

    void Paint(HDC dc, const RECT& client) override {
        FillRect(dc, &client, (HBRUSH)GetStockObject(BLACK_BRUSH));
        if (!snapshot_ || !paused_) return;
        HDC mem = CreateCompatibleDC(dc);
        HGDIOBJ old = SelectObject(mem, snapshot_);
        BITMAP bm{};
        GetObject(snapshot_, sizeof(bm), &bm);
        BitBlt(dc, 0, 0, bm.bmWidth, bm.bmHeight, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteDC(mem);
    }

    bool WantsAudio() const override { return audioRequested_ && settings_.audioReactive && !paused_; }

    void OnAudio(const float* bands) override {
        if (!webview_ || paused_) return;
        std::string json = "{\"t\":\"a\",\"d\":[";
        char buf[16];
        for (int i = 0; i < 128; ++i) {
            snprintf(buf, sizeof buf, i ? ",%.3f" : "%.3f", bands[i]);
            json += buf;
        }
        json += "]}";
        PostJson(json);
    }

    bool WantsMouse() const override { return settings_.interactive && webview_ && !paused_; }

    void OnMouse(UINT msg, int x, int y) override {
        const char* type = nullptr;
        int button = 0;
        switch (msg) {
            case WM_MOUSEMOVE: type = "mousemove"; break;
            case WM_LBUTTONDOWN: type = "mousedown"; break;
            case WM_LBUTTONUP: type = "mouseup"; break;
            case WM_RBUTTONDOWN: type = "mousedown"; button = 2; break;
            case WM_RBUTTONUP: type = "mouseup"; button = 2; break;
            default: return;
        }
        char buf[96];
        snprintf(buf, sizeof buf, "{\"t\":\"m\",\"d\":[\"%s\",%d,%d,%d]}", type, x, y, button);
        PostJson(buf);
    }

    std::wstring Error() const override { return error_; }

private:
    void CreateController(ICoreWebView2Environment* env) {
        std::weak_ptr<int> weak = alive_;
        auto handler = MakeCallback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, HRESULT, ICoreWebView2Controller*>(
            IID_ControllerCompleted, [this, weak](HRESULT hr, ICoreWebView2Controller* controller) -> HRESULT {
                if (weak.expired()) {
                    if (controller) controller->Close();
                    return S_OK;
                }
                if (FAILED(hr) || !controller) {
                    error_ = FormatW(L"Could not create the web view (0x%08X).", (unsigned)hr);
                    RequestPolicyUpdate();
                    return S_OK;
                }
                OnControllerReady(controller);
                return S_OK;
            });
        env->CreateCoreWebView2Controller(host_, handler.Get());
    }

    void OnControllerReady(ICoreWebView2Controller* controller) {
        controller_ = controller;
        controller_->get_CoreWebView2(&webview_);
        RECT rc;
        GetClientRect(host_, &rc);
        controller_->put_Bounds(rc);

        ComPtr<ICoreWebView2Controller2> c2;
        if (SUCCEEDED(controller_->QueryInterface(IID_Controller2, reinterpret_cast<void**>(c2.GetAddressOf()))))
            c2->put_DefaultBackgroundColor(COREWEBVIEW2_COLOR{255, 0, 0, 0});

        ComPtr<ICoreWebView2Settings> st;
        if (SUCCEEDED(webview_->get_Settings(&st))) {
            st->put_AreDefaultContextMenusEnabled(FALSE);
            st->put_AreDevToolsEnabled(FALSE);
            st->put_IsStatusBarEnabled(FALSE);
            st->put_IsZoomControlEnabled(FALSE);
            st->put_AreDefaultScriptDialogsEnabled(FALSE);
            st->put_IsBuiltInErrorPageEnabled(TRUE);
        }

        ComPtr<ICoreWebView2_19> w19;
        if (SUCCEEDED(webview_->QueryInterface(IID_WebView2_19, reinterpret_cast<void**>(w19.GetAddressOf()))))
            w19->put_MemoryUsageTargetLevel(COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW);

        std::weak_ptr<int> weak = alive_;
        auto onMessage = MakeCallback<ICoreWebView2WebMessageReceivedEventHandler, ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*>(
            IID_WebMessageReceived, [this, weak](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                if (weak.expired()) return S_OK;
                LPWSTR text = nullptr;
                if (SUCCEEDED(args->TryGetWebMessageAsString(&text)) && text) {
                    std::wstring m = text;
                    CoTaskMemFree(text);
                    if (m == L"audio:on" && !audioRequested_) {
                        audioRequested_ = true;
                        RequestPolicyUpdate();
                    }
                    else if (m == L"ready") SendAllProperties();
                }
                return S_OK;
            });
        EventRegistrationToken token;
        webview_->add_WebMessageReceived(onMessage.Get(), &token);

        webview_->AddScriptToExecuteOnDocumentCreated(kBootstrap, nullptr);
        ApplyMute();

        // Serve the wallpaper folder from a virtual https origin so relative paths, fetch() and
        // ES modules behave as in a browser (file:// blocks many of them).
        std::wstring url;
        ComPtr<ICoreWebView2_3> w3;
        if (SUCCEEDED(webview_->QueryInterface(IID_WebView2_3, reinterpret_cast<void**>(w3.GetAddressOf())))) {
            w3->SetVirtualHostNameToFolderMapping(L"wallpaper.walley", DirectoryOf(path_).c_str(),
                                                  COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
            url = L"https://wallpaper.walley/" + UrlEncodePath(FileName(path_));
        } else {
            wchar_t buf[2048];
            DWORD len = 2048;
            if (SUCCEEDED(UrlCreateFromPathW(path_.c_str(), buf, &len, 0))) url = buf;
        }
        webview_->Navigate(url.c_str());
        if (paused_) SnapshotAndSuspend();
        RequestPolicyUpdate();  // the page may want mouse input
    }

    static std::wstring UrlEncodePath(const std::wstring& name) {
        std::string u = WideToUtf8(name), out;
        for (unsigned char c : u) {
            if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
            else { char b[4]; snprintf(b, sizeof b, "%%%02X", c); out += b; }
        }
        return Utf8ToWide(out);
    }

    void PostJson(const std::string& json) {
        if (!webview_) return;
        webview_->PostWebMessageAsJson(Utf8ToWide(json).c_str());
    }

    void SendAllProperties() {
        if (!properties_.empty()) {
            bool ok = false;
            Json props = Json::Parse(properties_, &ok);
            if (ok && props.isObject()) {
                // Wallpaper Engine passes {key: {value: ...}}.
                std::string json = "{\"t\":\"p\",\"d\":{";
                bool first = true;
                for (auto& kv : props.items()) {
                    if (!first) json += ",";
                    first = false;
                    json += JsonEscape(kv.first) + ":{\"value\":" + kv.second.Dump() + "}";
                }
                json += "}}";
                PostJson(json);
            }
        }
        SendGeneralProperties();
    }

    void SendGeneralProperties() {
        char buf[64];
        snprintf(buf, sizeof buf, "{\"t\":\"g\",\"d\":{\"fps\":%d}}", settings_.fps);
        PostJson(buf);
    }

    void ApplyMute() {
        ComPtr<ICoreWebView2_8> w8;
        if (webview_ && SUCCEEDED(webview_->QueryInterface(IID_WebView2_8, reinterpret_cast<void**>(w8.GetAddressOf()))))
            w8->put_IsMuted(settings_.muted || settings_.volume == 0);
    }

    void SnapshotAndSuspend() {
        if (!webview_) return;
        std::weak_ptr<int> weak = alive_;
        ComPtr<IStream> stream;
        stream.Attach(SHCreateMemStream(nullptr, 0));
        if (!stream) { Suspend(); return; }
        IStream* raw = stream.Get();
        auto done = MakeCallback<ICoreWebView2CapturePreviewCompletedHandler, HRESULT>(
            IID_CapturePreviewCompleted, [this, weak, stream](HRESULT hr) -> HRESULT {
                if (weak.expired()) return S_OK;
                if (SUCCEEDED(hr)) StoreSnapshot(stream.Get());
                if (paused_) Suspend();
                return S_OK;
            });
        if (FAILED(webview_->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, raw, done.Get()))) Suspend();
    }

    void StoreSnapshot(IStream* stream) {
        LARGE_INTEGER zero{};
        stream->Seek(zero, STREAM_SEEK_SET, nullptr);
        IWICImagingFactory* wic = WicFactory();
        ComPtr<IWICBitmapDecoder> dec;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> conv;
        if (!wic || FAILED(wic->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, &dec)) ||
            FAILED(dec->GetFrame(0, &frame)) || FAILED(wic->CreateFormatConverter(&conv)) ||
            FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                    WICBitmapPaletteTypeCustom)))
            return;
        UINT w = 0, h = 0;
        conv->GetSize(&w, &h);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = (LONG)w;
        bi.bmiHeader.biHeight = -(LONG)h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        void* bits = nullptr;
        HBITMAP bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bmp) return;
        if (FAILED(conv->CopyPixels(nullptr, w * 4, w * h * 4, (BYTE*)bits))) { DeleteObject(bmp); return; }
        if (snapshot_) DeleteObject(snapshot_);
        snapshot_ = bmp;
    }

    void Suspend() {
        if (!controller_ || !paused_) return;
        controller_->put_IsVisible(FALSE);
        InvalidateRect(host_, nullptr, FALSE);
        ComPtr<ICoreWebView2_3> w3;
        if (SUCCEEDED(webview_->QueryInterface(IID_WebView2_3, reinterpret_cast<void**>(w3.GetAddressOf())))) {
            auto cb = MakeCallback<ICoreWebView2TrySuspendCompletedHandler, HRESULT, BOOL>(
                IID_TrySuspendCompleted, [](HRESULT, BOOL) -> HRESULT { return S_OK; });
            w3->TrySuspend(cb.Get());
        }
    }

    void Resume() {
        if (!controller_) return;
        ComPtr<ICoreWebView2_3> w3;
        if (SUCCEEDED(webview_->QueryInterface(IID_WebView2_3, reinterpret_cast<void**>(w3.GetAddressOf()))))
            w3->Resume();
        controller_->put_IsVisible(TRUE);
        if (snapshot_) {
            DeleteObject(snapshot_);
            snapshot_ = nullptr;
        }
    }

    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    HWND host_ = nullptr;
    Settings settings_;
    std::wstring path_;
    std::string properties_;
    ComPtr<ICoreWebView2Controller> controller_;
    ComPtr<ICoreWebView2> webview_;
    HBITMAP snapshot_ = nullptr;
    bool paused_ = false;
    bool audioRequested_ = false;
    std::wstring error_;
};

std::unique_ptr<Wallpaper> CreateWebWallpaper() { return std::make_unique<WebWallpaper>(); }

}  // namespace walley
