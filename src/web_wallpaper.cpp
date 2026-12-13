// HTML wallpapers rendered by WebView2 (the Edge runtime that ships with Windows 10/11).
// Implements the Wallpaper Engine web API subset most wallpapers use:
//   window.wallpaperRegisterAudioListener(cb)        128 audio bands at ~30 Hz
//   window.wallpaperPropertyListener.applyUserProperties / applyGeneralProperties / setPaused
// The page is hosted in WebView2's composition mode: it renders into a DirectComposition visual
// under the host's root, and desktop mouse input is forwarded with SendMouseInput.
// When paused, the page is snapshotted, hidden and suspended so it uses no CPU or GPU.
#include "log.h"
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
const IID IID_Environment3 = {0x80a22ae3, 0xbe7c, 0x4ce2, {0xaf, 0xe1, 0x5a, 0x50, 0x05, 0x6c, 0xde, 0xeb}};
const IID IID_CompositionControllerCompleted = {0x02fab84b, 0x1428, 0x4fb7, {0xad, 0x45, 0x1b, 0x2e, 0x64, 0x73, 0x61, 0x84}};
const IID IID_CompositionController = {0x3df9b733, 0xb9ae, 0x4a15, {0x86, 0xb4, 0xeb, 0x9e, 0xe9, 0x82, 0x64, 0x69}};
const IID IID_Controller = {0x4d00c0d1, 0x9434, 0x4eb6, {0x80, 0x78, 0x86, 0x97, 0xa5, 0x60, 0x33, 0x4f}};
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
        else Log(L"Web: starting WebView2 (data in %ls)", dataDir.c_str());
    }

private:
    void Finish(ICoreWebView2Environment* env, HRESULT hr) {
        creating_ = false;
        if (env && SUCCEEDED(hr)) env_ = env;
        else Log(L"Web: WebView2 environment failed (0x%08X)", (unsigned)hr);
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
  chrome.webview.addEventListener('message', (e) => {
    const m = e.data;
    if (!m || typeof m !== 'object') return;
    switch (m.t) {
      case 'a': for (const cb of audio) { try { cb(m.d); } catch (err) { console.error(err); } } break;
      case 'p': { const l = listener(); if (l.applyUserProperties) try { l.applyUserProperties(m.d); } catch (err) { console.error(err); } break; }
      case 'g': { const l = listener(); if (l.applyGeneralProperties) try { l.applyGeneralProperties(m.d); } catch (err) { console.error(err); } break; }
      case 'c': {
        // Desktop cursor from Walley, in physical pixels: [x, y, buttons, kind].
        const r = window.devicePixelRatio || 1;
        const [px, py, buttons, kind] = m.d;
        if (!window.__walleyCursorOk) { window.__walleyCursorOk = true; post('cursor:ok'); }
        window.dispatchEvent(new CustomEvent('wallpapercursor',
          { detail: { x: px / r, y: py / r, px, py, buttons, kind } }));
        break;
      }
      case 'z': { const l = listener(); if (l.setPaused) try { l.setPaused(m.d); } catch (err) { console.error(err); } break; }
    }
  });
  let errors = 0;
  window.addEventListener('error', (e) => { if (errors++ < 5) post('log:error: ' + e.message + ' @' + e.filename + ':' + e.lineno); });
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
        composition_.Reset();
        if (root_) {
            if (webVisual_) root_->RemoveVisual(webVisual_.Get());
            if (snapshot_.visual()) root_->RemoveVisual(snapshot_.visual());
        }
        SharedEnvironment::Get().RemoveUser();
    }

    bool Create(const HostContext& host, const Item& item, const Settings& s, std::wstring* error) override {
        host_ = host.hwnd;
        root_ = host.root;
        width_ = host.width;
        height_ = host.height;
        settings_ = s;
        path_ = item.path;
        properties_ = item.properties;
        if (!FileExists(path_)) {
            if (error) *error = L"File not found: " + path_;
            return false;
        }
        Gpu* gpu = GetGpu();
        if (!gpu || FAILED(gpu->dcomp->CreateVisual(&webVisual_))) {
            if (error) *error = L"DirectComposition is not available (see the log).";
            return false;
        }
        // Black until the page draws its first frame.
        if (snapshot_.Create(width_, height_)) {
            root_->AddVisual(snapshot_.visual(), FALSE, nullptr);
            if (auto* dc = snapshot_.BeginDraw()) {
                dc->Clear(D2D1::ColorF(0, 0, 0, 1));
                snapshot_.EndDraw();
            }
        }
        root_->AddVisual(webVisual_.Get(), FALSE, nullptr);  // on top of the snapshot
        CommitComposition();

        std::weak_ptr<int> weak = alive_;
        SharedEnvironment::Get().Request([this, weak](ICoreWebView2Environment* env, HRESULT hr) {
            if (weak.expired()) return;
            if (!env) {
                error_ = FormatW(L"WebView2 runtime is not available (0x%08X). Install the Microsoft Edge WebView2 Runtime.",
                                 (unsigned)hr);
                RequestPolicyUpdate();
                return;
            }
            CreateController(env);
        });
        return true;
    }

    void Resize(int w, int h) override {
        width_ = w;
        height_ = h;
        if (controller_) controller_->put_Bounds(RECT{0, 0, w, h});
        if (snapshot_.visual() && !paused_) {
            snapshot_.Resize(w, h);
            if (auto* dc = snapshot_.BeginDraw()) {
                dc->Clear(D2D1::ColorF(0, 0, 0, 1));
                snapshot_.EndDraw();
            }
        }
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

    bool WantsMouse() const override { return settings_.interactive && composition_ && !paused_; }

    void OnMouse(UINT msg, int x, int y) override {
        if (!composition_) return;
        COREWEBVIEW2_MOUSE_EVENT_KIND kind;
        switch (msg) {
            case WM_MOUSEMOVE: kind = COREWEBVIEW2_MOUSE_EVENT_KIND_MOVE; break;
            case WM_LBUTTONDOWN: kind = COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_DOWN; buttons_ |= 1; break;
            case WM_LBUTTONUP: kind = COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_UP; buttons_ &= ~1; break;
            case WM_RBUTTONDOWN: kind = COREWEBVIEW2_MOUSE_EVENT_KIND_RIGHT_BUTTON_DOWN; buttons_ |= 2; break;
            case WM_RBUTTONUP: kind = COREWEBVIEW2_MOUSE_EVENT_KIND_RIGHT_BUTTON_UP; buttons_ &= ~2; break;
            case WM_MOUSELEAVE: kind = COREWEBVIEW2_MOUSE_EVENT_KIND_LEAVE; break;
            default: return;
        }
        POINT pt{x, y};
        if (kind == COREWEBVIEW2_MOUSE_EVENT_KIND_LEAVE) pt = POINT{0, 0};
        HRESULT hr = composition_->SendMouseInput(kind, (COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS)buttons_, 0, pt);
        if (FAILED(hr) && !loggedMouseError_) {
            loggedMouseError_ = true;
            Log(L"Web: SendMouseInput failed (0x%08X)", (unsigned)hr);
        }
        // Also hand the position to the page directly: a page that never has focus may not get
        // DOM mouse events from WebView2. Pages can listen for the 'wallpapercursor' event.
        const char* k = msg == WM_MOUSEMOVE ? "move" : (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN) ? "down" : "up";
        char buf[96];
        snprintf(buf, sizeof buf, "{\"t\":\"c\",\"d\":[%d,%d,%u,\"%s\"]}", x, y, buttons_, k);
        PostJson(buf);
    }

    std::wstring Error() const override { return error_; }

private:
    void CreateController(ICoreWebView2Environment* env) {
        ComPtr<ICoreWebView2Environment3> env3;
        if (FAILED(env->QueryInterface(IID_Environment3, reinterpret_cast<void**>(env3.GetAddressOf())))) {
            error_ = L"The installed WebView2 runtime is too old. Update the Microsoft Edge WebView2 Runtime.";
            Log(L"Web: ICoreWebView2Environment3 not available");
            RequestPolicyUpdate();
            return;
        }
        std::weak_ptr<int> weak = alive_;
        auto handler = MakeCallback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler, HRESULT,
                                    ICoreWebView2CompositionController*>(
            IID_CompositionControllerCompleted, [this, weak](HRESULT hr, ICoreWebView2CompositionController* cc) -> HRESULT {
                if (weak.expired()) {
                    ComPtr<ICoreWebView2Controller> c;
                    if (cc && SUCCEEDED(cc->QueryInterface(IID_Controller, reinterpret_cast<void**>(c.GetAddressOf()))))
                        c->Close();
                    return S_OK;
                }
                if (FAILED(hr) || !cc) {
                    Log(L"Web: composition controller failed (0x%08X)", (unsigned)hr);
                    error_ = FormatW(L"Could not create the web view (0x%08X).", (unsigned)hr);
                    RequestPolicyUpdate();
                    return S_OK;
                }
                OnControllerReady(cc);
                return S_OK;
            });
        HRESULT hr = env3->CreateCoreWebView2CompositionController(host_, handler.Get());
        if (FAILED(hr)) {
            Log(L"Web: CreateCoreWebView2CompositionController failed (0x%08X)", (unsigned)hr);
            error_ = FormatW(L"Could not create the web view (0x%08X).", (unsigned)hr);
            RequestPolicyUpdate();
        }
    }

    void OnControllerReady(ICoreWebView2CompositionController* cc) {
        composition_ = cc;
        if (FAILED(cc->QueryInterface(IID_Controller, reinterpret_cast<void**>(controller_.GetAddressOf())))) {
            error_ = L"WebView2 controller interface missing.";
            return;
        }
        HRESULT hr = composition_->put_RootVisualTarget(webVisual_.Get());
        if (FAILED(hr)) Log(L"Web: put_RootVisualTarget failed (0x%08X)", (unsigned)hr);
        controller_->get_CoreWebView2(&webview_);
        controller_->put_Bounds(RECT{0, 0, width_, height_});
        controller_->put_IsVisible(TRUE);
        CommitComposition();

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
                    else if (m == L"cursor:ok") Log(L"Web: page is receiving the desktop cursor");
                    else if (m.rfind(L"log:", 0) == 0) Log(L"Web page: %ls", m.c_str() + 4);
                }
                return S_OK;
            });
        EventRegistrationToken token;
        webview_->add_WebMessageReceived(onMessage.Get(), &token);

        auto onNav = MakeCallback<ICoreWebView2NavigationCompletedEventHandler, ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*>(
            IID_NavigationCompleted, [this, weak](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                if (weak.expired()) return S_OK;
                BOOL ok = FALSE;
                COREWEBVIEW2_WEB_ERROR_STATUS status = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
                args->get_IsSuccess(&ok);
                args->get_WebErrorStatus(&status);
                Log(L"Web: navigation finished, success=%d status=%d", (int)ok, (int)status);
                return S_OK;
            });
        webview_->add_NavigationCompleted(onNav.Get(), &token);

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
        Log(L"Web: navigating to %ls", url.c_str());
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
        if (!snapshot_.Resize(width_, height_)) return;
        ID2D1DeviceContext* dc = snapshot_.BeginDraw();
        if (!dc) return;
        dc->Clear(D2D1::ColorF(0, 0, 0, 1));
        ComPtr<ID2D1Bitmap> bmp;
        if (SUCCEEDED(dc->CreateBitmapFromWicBitmap(conv.Get(), nullptr, &bmp))) {
            D2D1_SIZE_F sz = bmp->GetSize();
            dc->DrawBitmap(bmp.Get(), D2D1::RectF(0, 0, std::min(sz.width, (float)width_), std::min(sz.height, (float)height_)),
                           1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                           D2D1::RectF(0, 0, std::min(sz.width, (float)width_), std::min(sz.height, (float)height_)));
        }
        snapshot_.EndDraw();
    }

    void Suspend() {
        if (!controller_ || !paused_) return;
        controller_->put_IsVisible(FALSE);
        CommitComposition();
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
        CommitComposition();
    }

    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    HWND host_ = nullptr;
    IDCompositionVisual* root_ = nullptr;
    ComPtr<IDCompositionVisual> webVisual_;
    Surface snapshot_;  // below the page: black at start, the last frame while paused
    int width_ = 0, height_ = 0;
    UINT buttons_ = 0;
    bool loggedMouseError_ = false;
    Settings settings_;
    std::wstring path_;
    std::string properties_;
    ComPtr<ICoreWebView2CompositionController> composition_;
    ComPtr<ICoreWebView2Controller> controller_;
    ComPtr<ICoreWebView2> webview_;
    bool paused_ = false;
    bool audioRequested_ = false;
    std::wstring error_;
};

std::unique_ptr<Wallpaper> CreateWebWallpaper() { return std::make_unique<WebWallpaper>(); }

}  // namespace walley
