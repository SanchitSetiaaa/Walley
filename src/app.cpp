#include "app.h"

#include "log.h"
#include "ui.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wtsapi32.h>

#include <random>

namespace walley {

namespace {

const wchar_t kMsgClass[] = L"WalleyMsgWnd";
const wchar_t kHostClass[] = L"WalleyHost";

enum TimerId : UINT_PTR {
    TIMER_EVAL = 1,      // debounced policy evaluation
    TIMER_SLOW = 2,      // safety net: policy, audio demand, status
    TIMER_PLAYLIST = 3,
    TIMER_RELOAD = 4,    // debounced rebuild after display / explorer changes
    TIMER_TRIM = 5,      // trim working set after loading
};

enum MenuId : UINT {
    IDM_OPEN = 100,
    IDM_PAUSE,
    IDM_NEXT,
    IDM_MUTE,
    IDM_LOG,
    IDM_EXIT,
};

App* g_app = nullptr;

// GUID_CONSOLE_DISPLAY_STATE / GUID_ACDC_POWER_SOURCE (defined locally to avoid extra libs).
const GUID kDisplayState = {0x6fe69556, 0x704a, 0x47a0, {0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47}};
const GUID kAcDcSource = {0x5d3e9a59, 0xe9d5, 0x4b00, {0xa6, 0xbd, 0xff, 0x34, 0xff, 0x51, 0x65, 0x48}};

bool IsCloaked(HWND hwnd) {
    DWORD cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked;
}

RECT WindowBounds(HWND hwnd) {
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(hwnd, &r);
    return r;
}

bool Covers(const RECT& outer, const RECT& inner) {
    return outer.left <= inner.left && outer.top <= inner.top && outer.right >= inner.right && outer.bottom >= inner.bottom;
}

bool IsOwnHost(HWND hwnd) {
    wchar_t cls[64] = {};
    return hwnd && GetClassNameW(hwnd, cls, 64) && wcscmp(cls, kHostClass) == 0;
}

bool IsOwnWindow(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    return pid == GetCurrentProcessId();
}

struct CoverScan {
    const std::vector<MonitorInfo>* monitors;
    std::vector<bool>* maximized;
    std::vector<bool>* fullscreen;
};

BOOL CALLBACK ScanWindow(HWND hwnd, LPARAM lp) {
    auto* s = reinterpret_cast<CoverScan*>(lp);
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (ex & (WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) return TRUE;
    if (IsDesktopWindow(hwnd) || IsOwnWindow(hwnd) || IsCloaked(hwnd)) return TRUE;
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL);
    if (!mon) return TRUE;
    for (size_t i = 0; i < s->monitors->size(); ++i) {
        const MonitorInfo& m = (*s->monitors)[i];
        if (m.handle != mon) continue;
        if (IsZoomed(hwnd)) (*s->maximized)[i] = true;
        else if (Covers(WindowBounds(hwnd), m.rect)) (*s->fullscreen)[i] = true;
    }
    return TRUE;
}

BOOL CALLBACK EnumMonitorProc(HMONITOR mon, HDC, LPRECT, LPARAM lp) {
    auto* list = reinterpret_cast<std::vector<MonitorInfo>*>(lp);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return TRUE;
    MonitorInfo m;
    m.device = mi.szDevice;
    m.rect = mi.rcMonitor;
    m.handle = mon;
    m.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    list->push_back(m);
    return TRUE;
}

DESKTOP_WALLPAPER_POSITION ToNativePosition(FitMode f) {
    switch (f) {
        case FitMode::Fit: return DWPOS_FIT;
        case FitMode::Stretch: return DWPOS_STRETCH;
        case FitMode::Center: return DWPOS_CENTER;
        default: return DWPOS_FILL;
    }
}

}  // namespace

App& TheApp() { return *g_app; }

void ReportDeviceLost(HRESULT hr) {
    static bool reported = false;
    if (reported) return;  // one rebuild at a time
    reported = true;
    Log(L"GPU device lost (0x%08X); rebuilding", (unsigned)hr);
    if (g_app && g_app->messageWindow()) PostMessageW(g_app->messageWindow(), WM_WALLEY_RELOAD, 1, 0);
    // Allow future reports once the rebuild has been queued and processed.
    struct Reset { static void CALLBACK Fn(HWND, UINT, UINT_PTR id, DWORD) { KillTimer(nullptr, id); reported = false; } };
    SetTimer(nullptr, 0, 5000, Reset::Fn);
}

void App::OnDeviceLost() {
    DestroyHosts();
    ResetGpu();
    RebuildHosts();
}

void RequestPolicyUpdate() {
    if (g_app && g_app->messageWindow()) PostMessageW(g_app->messageWindow(), WM_WALLEY_EVALUATE, 0, 0);
}

// ---------------------------------------------------------------------------------------------
// Startup

bool App::Init(HINSTANCE instance, bool showUi) {
    g_app = this;
    instance_ = instance;

    SettingsStore::Load(settings_);
    library_.Load();
    ApplyProcessMode();

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = MsgWndProc;
    wc.hInstance = instance;
    wc.lpszClassName = kMsgClass;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    RegisterClassExW(&wc);

    WNDCLASSEXW hc{sizeof(hc)};
    hc.lpfnWndProc = HostWndProc;
    hc.hInstance = instance;
    hc.lpszClassName = kHostClass;
    hc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&hc);

    // A hidden top-level window (not message-only) so it receives broadcasts such as
    // TaskbarCreated, WM_DISPLAYCHANGE and WM_SETTINGCHANGE.
    msgWnd_ = CreateWindowExW(WS_EX_TOOLWINDOW, kMsgClass, L"Walley", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!msgWnd_) return false;

    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");
    ChangeWindowMessageFilterEx(msgWnd_, taskbarCreatedMsg_, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(msgWnd_, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    WTSRegisterSessionNotification(msgWnd_, NOTIFY_FOR_THIS_SESSION);
    powerNotify_[0] = RegisterPowerSettingNotification(msgWnd_, &kDisplayState, DEVICE_NOTIFY_WINDOW_HANDLE);
    powerNotify_[1] = RegisterPowerSettingNotification(msgWnd_, &kAcDcSource, DEVICE_NOTIFY_WINDOW_HANDLE);
    SYSTEM_POWER_STATUS ps{};
    if (GetSystemPowerStatus(&ps)) onBattery_ = ps.ACLineStatus == 0;

    frameTimer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!frameTimer_) frameTimer_ = CreateWaitableTimerW(nullptr, FALSE, nullptr);

    audio_ = std::make_unique<AudioCapture>(msgWnd_);

    // Event-driven pause detection: Windows tells us when the foreground or a window's
    // placement changes; nothing is polled at a high rate.
    DWORD flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
    eventHooks_[0] = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, WinEventProc, 0, 0, flags);
    eventHooks_[1] = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, WinEventProc, 0, 0, flags);
    eventHooks_[2] = SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE, nullptr, WinEventProc, 0, 0, flags);
    eventHooks_[3] = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, WinEventProc, 0, 0, flags);

    AddTrayIcon();
    EnumerateMonitors();
    RebuildHosts();
    SetTimer(msgWnd_, TIMER_SLOW, 5000, nullptr);
    UpdatePlaylistTimer();

    bool firstRun = !FileExists(SettingsPath());
    SettingsStore::Save(settings_);
    if (showUi || firstRun) ShowSettings();
    return true;
}

void App::ApplyProcessMode() {
    PROCESS_POWER_THROTTLING_STATE st{};
    st.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    st.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    st.StateMask = settings_.efficiencyMode ? PROCESS_POWER_THROTTLING_EXECUTION_SPEED : 0;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &st, sizeof(st));
    SetPriorityClass(GetCurrentProcess(), settings_.efficiencyMode ? BELOW_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
}

// ---------------------------------------------------------------------------------------------
// Message loop with a precise, on-demand frame clock.

double App::NextDue() const {
    double due = -1;
    for (auto& h : hosts_) {
        if (!h->wallpaper || h->state != RunState::Running || h->nextTick < 0) continue;
        if (due < 0 || h->nextTick < due) due = h->nextTick;
    }
    return due;
}

void App::RunTicks() {
    double now = NowSeconds();
    for (auto& h : hosts_) {
        if (!h->wallpaper || h->state != RunState::Running || h->nextTick < 0) continue;
        if (h->nextTick <= now + 0.002) h->nextTick = h->wallpaper->Tick(now);
    }
}

int App::Run() {
    MSG msg;
    for (;;) {
        double due = NextDue();
        DWORD count = 0;
        DWORD timeout = INFINITE;
        if (due >= 0) {
            double delta = due - NowSeconds();
            if (delta <= 0.0005) {
                RunTicks();
                timeout = 0;
            } else {
                LARGE_INTEGER li;
                li.QuadPart = -(LONGLONG)(delta * 1e7);
                SetWaitableTimer(frameTimer_, &li, 0, nullptr, nullptr, FALSE);
                count = 1;
            }
        }
        DWORD r = MsgWaitForMultipleObjectsEx(count, count ? &frameTimer_ : nullptr, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (count && r == WAIT_OBJECT_0) RunTicks();
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return (int)msg.wParam;
            if (UiPreTranslateMessage(&msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Monitors and hosts

void App::EnumerateMonitors() {
    monitors_.clear();
    EnumDisplayMonitors(nullptr, nullptr, EnumMonitorProc, reinterpret_cast<LPARAM>(&monitors_));
    std::sort(monitors_.begin(), monitors_.end(), [](const MonitorInfo& a, const MonitorInfo& b) {
        if (a.primary != b.primary) return a.primary;
        if (a.rect.left != b.rect.left) return a.rect.left < b.rect.left;
        return a.rect.top < b.rect.top;
    });
    for (size_t i = 0; i < monitors_.size(); ++i) {
        auto& m = monitors_[i];
        m.name = FormatW(L"Display %d (%dx%d)%s", (int)i + 1, (int)(m.rect.right - m.rect.left),
                         (int)(m.rect.bottom - m.rect.top), m.primary ? L", primary" : L"");
    }
}

int App::ItemForHost(const Host& h) const {
    auto it = settings_.assignment.find(h.key);
    return it == settings_.assignment.end() ? 0 : it->second;
}

int App::AssignedItem(int monitorIndex) const {
    if (settings_.layout != LayoutMode::PerMonitor) {
        auto it = settings_.assignment.find(L"*");
        return it == settings_.assignment.end() ? 0 : it->second;
    }
    if (monitorIndex < 0 || monitorIndex >= (int)monitors_.size()) return 0;
    auto it = settings_.assignment.find(monitors_[monitorIndex].device);
    return it == settings_.assignment.end() ? 0 : it->second;
}

void App::DestroyHosts() {
    for (auto& h : hosts_) {
        h->wallpaper.reset();
        h->root.Reset();
        h->target.Reset();
        if (h->hwnd && IsWindow(h->hwnd)) DestroyWindow(h->hwnd);
    }
    hosts_.clear();
    CommitComposition();
}

void App::RebuildHosts() {
    DestroyHosts();
    desktop_ = FindDesktopTarget(settings_.attach);
    if (!desktop_.parent || monitors_.empty()) {
        Log(L"RebuildHosts: no desktop window (%p) or no monitors (%d)", (void*)desktop_.parent, (int)monitors_.size());
        return;
    }
    Gpu* gpu = GetGpu();
    if (!gpu) Log(L"RebuildHosts: no GPU device; only native still images can be shown");

    auto makeHost = [&](const std::wstring& key, const RECT& rect, std::vector<int> mons) {
        auto h = std::make_unique<Host>();
        h->key = key;
        h->rect = rect;
        h->monitors = std::move(mons);
        // The host has no GDI surface at all: its content comes only from DirectComposition
        // visuals. This composes correctly both inside the classic WorkerW and inside the
        // Windows 11 24H2+ Progman (which itself has no redirection surface).
        DWORD ex = WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_NOPARENTNOTIFY |
                   WS_EX_TRANSPARENT;
        h->hwnd = CreateWindowExW(ex, kHostClass, L"Walley", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                  0, 0, 1, 1, desktop_.parent, nullptr, instance_, nullptr);
        if (!h->hwnd) {
            Log(L"Host window creation failed (%lu)", GetLastError());
            return;
        }
        SetWindowLongPtrW(h->hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(h.get()));
        PlaceHost(h->hwnd, desktop_, rect);
        if (gpu) {
            HRESULT hr = gpu->dcomp->CreateTargetForHwnd(h->hwnd, TRUE, &h->target);
            if (SUCCEEDED(hr)) hr = gpu->dcomp->CreateVisual(&h->root);
            if (SUCCEEDED(hr)) hr = h->target->SetRoot(h->root.Get());
            if (FAILED(hr)) {
                Log(L"Composition target for host failed (0x%08X)", (unsigned)hr);
                h->target.Reset();
                h->root.Reset();
            }
        }
        Log(L"Host %ls: %ldx%ld at (%ld,%ld) -> %ls", key.c_str(), rect.right - rect.left, rect.bottom - rect.top,
            rect.left, rect.top, DescribeWindow(h->hwnd).c_str());
        hosts_.push_back(std::move(h));
    };

    if (settings_.layout == LayoutMode::Span) {
        RECT u = monitors_[0].rect;
        std::vector<int> all;
        for (size_t i = 0; i < monitors_.size(); ++i) {
            UnionRect(&u, &u, &monitors_[i].rect);
            all.push_back((int)i);
        }
        makeHost(L"*", u, all);
    } else {
        for (size_t i = 0; i < monitors_.size(); ++i)
            makeHost(settings_.layout == LayoutMode::Duplicate ? L"*" : monitors_[i].device, monitors_[i].rect, {(int)i});
    }

    for (auto& h : hosts_) LoadHost(*h);
    ApplyNativeStills();
    EvaluatePolicy();
    SetTimer(msgWnd_, TIMER_TRIM, 4000, nullptr);
}

void App::LoadHost(Host& h) {
    UnloadHost(h);
    h.itemId = ItemForHost(h);
    h.error.clear();
    const Item* item = library_.Find(h.itemId);
    if (!item) return;

    if (item->type == ItemType::Image && settings_.nativeStill && settings_.layout != LayoutMode::Span) {
        h.native = true;  // Windows draws it; our host stays hidden and costs nothing.
        return;
    }

    if (!h.root) {
        h.error = L"The GPU could not be used (see the log file).";
        return;
    }
    h.root->RemoveAllVisuals();
    HostContext ctx;
    ctx.hwnd = h.hwnd;
    ctx.root = h.root.Get();
    ctx.width = h.rect.right - h.rect.left;
    ctx.height = h.rect.bottom - h.rect.top;
    h.wallpaper = CreateWallpaperFor(item->type);
    std::wstring err;
    if (!h.wallpaper || !h.wallpaper->Create(ctx, *item, settings_, &err)) {
        h.wallpaper.reset();
        h.root->RemoveAllVisuals();
        CommitComposition();
        h.error = err.empty() ? L"Could not load wallpaper." : err;
        Log(L"Load '%ls' failed: %ls", item->title.c_str(), h.error.c_str());
        return;
    }
    CommitComposition();
    // Re-assert our place in the desktop (Explorer may have reordered its windows) and show.
    PlaceHost(h.hwnd, desktop_, h.rect);
    ShowWindow(h.hwnd, SW_SHOWNA);
    Log(L"Loaded '%ls' (%ls) on %ls", item->title.c_str(), item->path.c_str(), h.key.c_str());
    h.state = RunState::Running;
    h.nextTick = NowSeconds();
}

void App::UnloadHost(Host& h) {
    h.wallpaper.reset();
    if (h.root) {
        h.root->RemoveAllVisuals();
        CommitComposition();
    }
    h.native = false;
    h.nextTick = -1;
    if (h.hwnd) ShowWindow(h.hwnd, SW_HIDE);
}

void App::ApplyNativeStills() {
    bool any = false;
    for (auto& h : hosts_) any |= h->native;
    if (!any) return;
    ComPtr<IDesktopWallpaper> dw;
    if (FAILED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dw)))) {
        // Fall back to drawing the image ourselves.
        settings_.nativeStill = false;
        for (auto& h : hosts_) if (h->native) LoadHost(*h);
        return;
    }
    dw->SetPosition(ToNativePosition(settings_.fit));
    UINT count = 0;
    dw->GetMonitorDevicePathCount(&count);
    for (UINT i = 0; i < count; ++i) {
        LPWSTR id = nullptr;
        if (FAILED(dw->GetMonitorDevicePathAt(i, &id)) || !id) continue;
        RECT r{};
        if (SUCCEEDED(dw->GetMonitorRECT(id, &r))) {
            for (auto& h : hosts_) {
                if (!h->native || !EqualRect(&r, &h->rect)) continue;
                const Item* item = library_.Find(h->itemId);
                if (!item) continue;
                LPWSTR current = nullptr;
                bool same = SUCCEEDED(dw->GetWallpaper(id, &current)) && current && _wcsicmp(current, item->path.c_str()) == 0;
                if (current) CoTaskMemFree(current);
                if (!same) dw->SetWallpaper(id, item->path.c_str());
            }
        }
        CoTaskMemFree(id);
    }
}

// ---------------------------------------------------------------------------------------------
// Pause policy

void App::EvaluatePolicy() {
    size_t n = monitors_.size();
    std::vector<bool> maximized(n, false), fullscreen(n, false);

    HWND fg = GetForegroundWindow();
    bool focusedOther = fg && !IsDesktopWindow(fg) && !IsOwnWindow(fg) && !IsCloaked(fg);
    if (focusedOther) {
        HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
        RECT r = WindowBounds(fg);
        for (size_t i = 0; i < n; ++i)
            if (monitors_[i].handle == mon && Covers(r, monitors_[i].rect)) fullscreen[i] = true;
        QUERY_USER_NOTIFICATION_STATE qs;
        if (SUCCEEDED(SHQueryUserNotificationState(&qs)) &&
            (qs == QUNS_RUNNING_D3D_FULL_SCREEN || qs == QUNS_PRESENTATION_MODE)) {
            for (size_t i = 0; i < n; ++i)
                if (monitors_[i].handle == mon) fullscreen[i] = true;
        }
    }
    CoverScan scan{&monitors_, &maximized, &fullscreen};
    EnumWindows(ScanWindow, reinterpret_cast<LPARAM>(&scan));

    pauseReason_.clear();
    for (auto& hp : hosts_) {
        Host& h = *hp;
        Policy p = Policy::KeepRunning;
        std::wstring reason;
        auto raise = [&](Policy q, const wchar_t* why) {
            if ((int)q > (int)p) { p = q; reason = why; }
        };
        if (settings_.userPaused) raise(Policy::Pause, L"paused by you");
        if (sessionLocked_) raise(Policy::Pause, L"session locked");
        if (displayOff_) raise(Policy::Pause, L"display off");
        if (onBattery_) raise(settings_.onBattery, L"on battery");
        if (focusedOther) raise(settings_.onFocused, L"another app is focused");
        // In span mode the wallpaper is only hidden when every monitor is covered.
        bool allFull = !h.monitors.empty(), allMax = !h.monitors.empty();
        for (int m : h.monitors) {
            allFull = allFull && fullscreen[m];
            allMax = allMax && (maximized[m] || fullscreen[m]);
        }
        if (allFull) raise(settings_.onFullscreen, L"full-screen app");
        else if (allMax) raise(settings_.onMaximized, L"maximized window");

        RunState s = p == Policy::Stop ? RunState::Stopped : p == Policy::Pause ? RunState::Paused : RunState::Running;
        ApplyState(h, s);
        if (s != RunState::Running && pauseReason_.empty()) pauseReason_ = reason;
    }
    UpdateAudio();
    UpdateMouseHook();
    UpdateTrayTip();
    UiRefreshStatus();
}

void App::ApplyState(Host& h, RunState state) {
    if (h.native) { h.state = state; return; }
    // Nothing to do, or a load already failed (don't retry in a loop; a new assignment retries).
    if (state == h.state && (state != RunState::Running || h.wallpaper || !h.error.empty() || !library_.Find(ItemForHost(h))))
        return;
    RunState old = h.state;
    h.state = state;
    switch (state) {
        case RunState::Running:
            if (!h.wallpaper) LoadHost(h);
            if (h.wallpaper) {
                h.wallpaper->SetPaused(false);
                h.nextTick = NowSeconds();
            }
            break;
        case RunState::Paused:
            if (!h.wallpaper && old == RunState::Stopped) {
                // Coming back from "stopped" into "paused": show a frame, then hold it.
                LoadHost(h);
                h.state = RunState::Paused;
            }
            if (h.wallpaper) h.wallpaper->SetPaused(true);
            h.nextTick = -1;
            break;
        case RunState::Stopped:
            // Free everything: decoders, browser, GPU surfaces.
            h.wallpaper.reset();
            if (h.root) {
                h.root->RemoveAllVisuals();
                CommitComposition();
            }
            h.nextTick = -1;
            ShowWindow(h.hwnd, SW_HIDE);
            SetTimer(msgWnd_, TIMER_TRIM, 1500, nullptr);
            break;
    }
}

void App::UpdateAudio() {
    bool need = false;
    if (settings_.audioReactive)
        for (auto& h : hosts_)
            if (h->wallpaper && h->state == RunState::Running && h->wallpaper->WantsAudio()) need = true;
    if (need && !audio_->running()) audio_->Start();
    if (!need && audio_->running()) audio_->Stop();
}

void App::UpdateMouseHook() {
    bool need = false;
    if (settings_.interactive)
        for (auto& h : hosts_)
            if (h->wallpaper && h->state == RunState::Running && h->wallpaper->WantsMouse()) need = true;
    if (need == rawMouse_) return;
    // Raw input instead of a low-level hook: Windows never drops it for being slow, it costs
    // nothing in other apps, and games' anti-cheat does not object to it.
    RAWINPUTDEVICE rid{};
    rid.usUsagePage = 0x01;  // generic desktop
    rid.usUsage = 0x02;      // mouse
    rid.dwFlags = need ? RIDEV_INPUTSINK : RIDEV_REMOVE;
    rid.hwndTarget = need ? msgWnd_ : nullptr;
    if (RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
        rawMouse_ = need;
        Log(need ? L"Mouse forwarding on" : L"Mouse forwarding off");
    } else {
        Log(L"RegisterRawInputDevices failed (%lu)", GetLastError());
    }
}

void CALLBACK App::WinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD, DWORD) {
    if (!g_app) return;
    if (event != EVENT_SYSTEM_FOREGROUND && event != EVENT_SYSTEM_MINIMIZESTART && event != EVENT_SYSTEM_MINIMIZEEND) {
        // Object events: only top-level window geometry/visibility matters.
        if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF || !hwnd) return;
        if (event != EVENT_OBJECT_DESTROY && GetAncestor(hwnd, GA_ROOT) != hwnd) return;
    }
    // Debounce: evaluate once things settle.
    SetTimer(g_app->msgWnd_, TIMER_EVAL, event == EVENT_SYSTEM_FOREGROUND ? 60 : 250, nullptr);
}

// ---------------------------------------------------------------------------------------------
// Commands

void App::SetWallpaper(int itemId, int monitorIndex) {
    if (settings_.layout != LayoutMode::PerMonitor) {
        settings_.assignment[L"*"] = itemId;
    } else if (monitorIndex < 0) {
        for (auto& m : monitors_) settings_.assignment[m.device] = itemId;
    } else if (monitorIndex < (int)monitors_.size()) {
        settings_.assignment[monitors_[monitorIndex].device] = itemId;
    }
    SettingsStore::Save(settings_);
    for (auto& h : hosts_) {
        if (ItemForHost(*h) != h->itemId || (!h->wallpaper && !h->native)) {
            h->state = RunState::Running;
            LoadHost(*h);
        }
    }
    ApplyNativeStills();
    EvaluatePolicy();
    UpdatePlaylistTimer();
    SetTimer(msgWnd_, TIMER_TRIM, 4000, nullptr);
}

void App::ClearWallpaper(int monitorIndex) {
    if (settings_.layout != LayoutMode::PerMonitor) settings_.assignment.erase(L"*");
    else if (monitorIndex < 0) settings_.assignment.clear();
    else if (monitorIndex < (int)monitors_.size()) settings_.assignment.erase(monitors_[monitorIndex].device);
    SettingsStore::Save(settings_);
    for (auto& h : hosts_)
        if (ItemForHost(*h) != h->itemId) LoadHost(*h);
    EvaluatePolicy();
    RefreshSystemWallpaper();
}

void App::TogglePause() { SetUserPaused(!settings_.userPaused); }

void App::SetUserPaused(bool paused) {
    settings_.userPaused = paused;
    SettingsStore::Save(settings_);
    EvaluatePolicy();
    UiSettingsChangedExternally();
}

void App::SetMuted(bool muted) {
    settings_.muted = muted;
    SettingsChanged();
    UiSettingsChangedExternally();
}

void App::NextWallpaper(bool fromTimer) {
    const auto& items = library_.items();
    if (items.empty()) return;
    if (fromTimer) {
        // Don't load new wallpapers that nobody can see (games, locked screen, user pause).
        bool anyRunning = false;
        for (auto& h : hosts_) anyRunning |= h->state == RunState::Running;
        if (!anyRunning) return;
    }
    static std::mt19937 rng{(unsigned)GetTickCount()};
    std::vector<std::wstring> keys;
    for (auto& h : hosts_)
        if (std::find(keys.begin(), keys.end(), h->key) == keys.end()) keys.push_back(h->key);
    for (auto& key : keys) {
        int current = settings_.assignment.count(key) ? settings_.assignment[key] : 0;
        int idx = library_.IndexOf(current);
        int next;
        if (settings_.shuffle && items.size() > 1) {
            do next = (int)(rng() % items.size()); while (next == idx);
        } else {
            next = (idx + 1) % (int)items.size();
        }
        settings_.assignment[key] = items[next].id;
    }
    SettingsStore::Save(settings_);
    for (auto& h : hosts_)
        if (ItemForHost(*h) != h->itemId) { h->state = RunState::Running; LoadHost(*h); }
    ApplyNativeStills();
    EvaluatePolicy();
    UiRefreshStatus();
    SetTimer(msgWnd_, TIMER_TRIM, 4000, nullptr);
}

void App::SettingsChanged(bool reloadAll) {
    SettingsStore::Save(settings_);
    ApplyProcessMode();
    if (reloadAll) {
        RebuildHosts();
    } else {
        for (auto& h : hosts_)
            if (h->wallpaper) h->wallpaper->ApplySettings(settings_);
        ApplyNativeStills();
        EvaluatePolicy();
    }
    UpdatePlaylistTimer();
}

void App::UpdatePlaylistTimer() {
    KillTimer(msgWnd_, TIMER_PLAYLIST);
    if (settings_.playlist) SetTimer(msgWnd_, TIMER_PLAYLIST, (UINT)settings_.playlistMinutes * 60000u, nullptr);
}

void App::ShowSettings() { ShowSettingsWindow(*this); }

void App::Quit() {
    RemoveTrayIcon();
    CloseSettingsWindow();
    if (rawMouse_) {
        RAWINPUTDEVICE rid{0x01, 0x02, RIDEV_REMOVE, nullptr};
        RegisterRawInputDevices(&rid, 1, sizeof(rid));
        rawMouse_ = false;
    }
    for (auto h : eventHooks_)
        if (h) UnhookWinEvent(h);
    audio_->Stop();
    DestroyHosts();
    RefreshSystemWallpaper();
    for (auto p : powerNotify_)
        if (p) UnregisterPowerSettingNotification(p);
    WTSUnRegisterSessionNotification(msgWnd_);
    DestroyWindow(msgWnd_);
    PostQuitMessage(0);
}

std::wstring App::StatusText() const {
    int active = 0, paused = 0, stopped = 0, native = 0;
    std::wstring errors;
    for (auto& h : hosts_) {
        if (h->native) { ++native; continue; }
        std::wstring e = h->error;
        if (e.empty() && h->wallpaper) e = h->wallpaper->Error();
        if (!e.empty()) errors += L"  " + e;
        if (!h->wallpaper && h->state != RunState::Stopped) continue;
        if (h->state == RunState::Running) ++active;
        else if (h->state == RunState::Paused) ++paused;
        else ++stopped;
    }
    std::wstring s;
    if (active + paused + stopped + native == 0) s = L"No wallpaper set.";
    else {
        s = FormatW(L"%d playing", active);
        if (paused) s += FormatW(L", %d paused", paused);
        if (stopped) s += FormatW(L", %d stopped", stopped);
        if (native) s += FormatW(L", %d still image(s) shown by Windows", native);
        if (!pauseReason_.empty() && (paused || stopped)) s += L" (" + pauseReason_ + L")";
        s += L".";
    }
    if (!desktop_.parent) s += L" Could not find the desktop window.";
    else s += desktop_.raised ? L" [Windows 11 24H2+ desktop]" : L" [classic desktop]";
    return s + errors;
}

void App::HandleCommandLine(const std::wstring& cmdLine, bool fromOtherInstance) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(cmdLine.c_str(), &argc);
    if (!argv) return;
    bool acted = false;
    int monitor = -1;
    for (int i = 1; i < argc; ++i)
        if (_wcsicmp(argv[i], L"--monitor") == 0 && i + 1 < argc) monitor = _wtoi(argv[i + 1]) - 1;
    for (int i = 1; i < argc; ++i) {
        std::wstring a = ToLower(argv[i]);
        if (a == L"--pause") { SetUserPaused(true); acted = true; }
        else if (a == L"--play" || a == L"--resume") { SetUserPaused(false); acted = true; }
        else if (a == L"--toggle") { TogglePause(); acted = true; }
        else if (a == L"--next") { NextWallpaper(); acted = true; }
        else if (a == L"--mute") { SetMuted(true); acted = true; }
        else if (a == L"--unmute") { SetMuted(false); acted = true; }
        else if (a == L"--quit" || a == L"--exit") { Quit(); acted = true; break; }
        else if (a == L"--background") { acted = true; }
        else if (a == L"--open") { ShowSettings(); acted = true; }
        else if (a == L"--monitor") { ++i; }
        else if (a == L"--set" && i + 1 < argc) {
            std::wstring err;
            wchar_t full[MAX_PATH * 2];
            GetFullPathNameW(argv[++i], MAX_PATH * 2, full, nullptr);
            int id = library_.AddPath(full, &err);
            if (id) {
                library_.Save();
                SetWallpaper(id, monitor);
                UiLibraryChanged();
            } else {
                MessageBoxW(nullptr, err.c_str(), L"Walley", MB_ICONWARNING);
            }
            acted = true;
        }
    }
    LocalFree(argv);
    if (!acted && fromOtherInstance) ShowSettings();
}

// ---------------------------------------------------------------------------------------------
// Tray

void App::AddTrayIcon() {
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = msgWnd_;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_WALLEY_TRAY;
    nid.hIcon = (HICON)LoadImageW(instance_, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                  GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    if (!nid.hIcon) nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(nid.szTip, L"Walley");
    trayAdded_ = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid);
}

void App::RemoveTrayIcon() {
    if (!trayAdded_) return;
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = msgWnd_;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    trayAdded_ = false;
}

void App::UpdateTrayTip() {
    if (!trayAdded_) return;
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = msgWnd_;
    nid.uID = 1;
    nid.uFlags = NIF_TIP;
    std::wstring tip = L"Walley - " + StatusText();
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void App::ShowTrayMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, IDM_OPEN, L"&Open Walley");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (settings_.userPaused ? MF_CHECKED : 0), IDM_PAUSE, L"&Pause");
    AppendMenuW(menu, MF_STRING, IDM_NEXT, L"&Next wallpaper");
    AppendMenuW(menu, MF_STRING | (settings_.muted ? MF_CHECKED : 0), IDM_MUTE, L"&Mute");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_LOG, L"Open &log file");
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"E&xit");
    SetMenuDefaultItem(menu, IDM_OPEN, FALSE);
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(msgWnd_);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, msgWnd_, nullptr);
    PostMessageW(msgWnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

// ---------------------------------------------------------------------------------------------
// Window procedures

LRESULT CALLBACK App::MsgWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_app) return g_app->HandleMessage(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT App::HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == taskbarCreatedMsg_ && taskbarCreatedMsg_) {
        // Explorer restarted: the tray icon and the desktop windows are gone.
        trayAdded_ = false;
        AddTrayIcon();
        SetTimer(hwnd, TIMER_RELOAD, 1500, nullptr);
        return 0;
    }
    switch (msg) {
        case WM_WALLEY_TRAY:
            switch (LOWORD(lp)) {
                case NIN_SELECT:
                case NIN_KEYSELECT:
                case WM_LBUTTONDBLCLK:
                    ShowSettings();
                    break;
                case WM_CONTEXTMENU:
                case WM_RBUTTONUP:
                    ShowTrayMenu();
                    break;
            }
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDM_OPEN: ShowSettings(); break;
                case IDM_PAUSE: TogglePause(); break;
                case IDM_NEXT: NextWallpaper(); break;
                case IDM_MUTE: SetMuted(!settings_.muted); break;
                case IDM_LOG: OpenLogFile(); break;
                case IDM_EXIT: Quit(); break;
            }
            return 0;
        case WM_COPYDATA: {
            auto* cds = reinterpret_cast<COPYDATASTRUCT*>(lp);
            if (cds && cds->dwData == 0x57414C4C && cds->lpData) {
                std::wstring cmd(reinterpret_cast<const wchar_t*>(cds->lpData), cds->cbData / sizeof(wchar_t));
                while (!cmd.empty() && cmd.back() == 0) cmd.pop_back();
                PostMessageW(hwnd, WM_NULL, 0, 0);
                HandleCommandLine(cmd, true);
            }
            return TRUE;
        }
        case WM_WALLEY_EVALUATE:
            SetTimer(hwnd, TIMER_EVAL, 50, nullptr);
            return 0;
        case WM_WALLEY_AUDIO: {
            float bands[128];
            audio_->Latest(bands);
            for (auto& h : hosts_)
                if (h->wallpaper && h->state == RunState::Running && h->wallpaper->WantsAudio()) h->wallpaper->OnAudio(bands);
            return 0;
        }
        case WM_INPUT: {
            RAWINPUT ri;
            UINT size = sizeof(ri);
            if (GetRawInputData((HRAWINPUT)lp, RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
                ri.header.dwType == RIM_TYPEMOUSE) {
                POINT cur;
                GetCursorPos(&cur);
                LPARAM pos = MAKELPARAM((short)cur.x, (short)cur.y);
                USHORT f = ri.data.mouse.usButtonFlags;
                if (f & RI_MOUSE_LEFT_BUTTON_DOWN) PostMessageW(hwnd, WM_WALLEY_MOUSE, WM_LBUTTONDOWN, pos);
                if (f & RI_MOUSE_LEFT_BUTTON_UP) PostMessageW(hwnd, WM_WALLEY_MOUSE, WM_LBUTTONUP, pos);
                if (f & RI_MOUSE_RIGHT_BUTTON_DOWN) PostMessageW(hwnd, WM_WALLEY_MOUSE, WM_RBUTTONDOWN, pos);
                if (f & RI_MOUSE_RIGHT_BUTTON_UP) PostMessageW(hwnd, WM_WALLEY_MOUSE, WM_RBUTTONUP, pos);
                // Moves are coalesced: at most one queued, it reads the freshest position.
                if (!mousePending_) {
                    mousePending_ = true;
                    PostMessageW(hwnd, WM_WALLEY_MOUSE, WM_MOUSEMOVE, pos);
                }
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
        case WM_WALLEY_MOUSE: {
            POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
            if (wp == WM_MOUSEMOVE) {
                mousePending_ = false;
                GetCursorPos(&pt);  // freshest position
            }
            // Only forward while the cursor is over the desktop itself (icons or empty desktop),
            // not over a window, the taskbar or a menu.
            HWND under = WindowFromPoint(pt);
            HWND root = under ? GetAncestor(under, GA_ROOT) : nullptr;
            wchar_t cls[64] = {};
            if (root) GetClassNameW(root, cls, 64);
            bool desktop = !under || wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 ||
                           IsOwnHost(under);
            // Log when the cursor moves between "over the desktop" and "over something else".
            static int lastState = -1, logged = 0;
            if (wp == WM_MOUSEMOVE && (int)desktop != lastState && logged < 40) {
                lastState = (int)desktop;
                ++logged;
                Log(L"Mouse at (%ld,%ld) over %ls (root %ls): %ls", pt.x, pt.y, DescribeWindow(under).c_str(),
                    DescribeWindow(root).c_str(), desktop ? L"forwarded" : L"ignored");
            }
            if (desktop) {
                for (auto& h : hosts_) {
                    if (!h->wallpaper || h->state != RunState::Running || !h->wallpaper->WantsMouse()) continue;
                    if (PtInRect(&h->rect, pt)) h->wallpaper->OnMouse((UINT)wp, pt.x - h->rect.left, pt.y - h->rect.top);
                }
            }
            return 0;
        }
        case WM_TIMER:
            switch (wp) {
                case TIMER_EVAL:
                    KillTimer(hwnd, TIMER_EVAL);
                    EvaluatePolicy();
                    break;
                case TIMER_SLOW:
                    if (!desktop_.parent || !DesktopTargetAlive(desktop_)) {
                        Log(L"Desktop windows changed; re-attaching");
                        SetTimer(hwnd, TIMER_RELOAD, 200, nullptr);
                    }
                    EvaluatePolicy();
                    break;
                case TIMER_PLAYLIST:
                    NextWallpaper(true);
                    break;
                case TIMER_RELOAD:
                    KillTimer(hwnd, TIMER_RELOAD);
                    EnumerateMonitors();
                    RebuildHosts();
                    UiMonitorsChanged();
                    break;
                case TIMER_TRIM:
                    KillTimer(hwnd, TIMER_TRIM);
                    TrimMemory();
                    break;
            }
            return 0;
        case WM_WALLEY_RELOAD:
            if (wp == 1) OnDeviceLost();
            else SetTimer(hwnd, TIMER_RELOAD, 200, nullptr);
            return 0;
        case WM_DISPLAYCHANGE:
            SetTimer(hwnd, TIMER_RELOAD, 800, nullptr);
            return 0;
        case WM_SETTINGCHANGE:
            if (wp == SPI_SETWORKAREA) SetTimer(hwnd, TIMER_RELOAD, 800, nullptr);
            return 0;
        case WM_WTSSESSION_CHANGE:
            if (wp == WTS_SESSION_LOCK) sessionLocked_ = true;
            else if (wp == WTS_SESSION_UNLOCK) sessionLocked_ = false;
            EvaluatePolicy();
            return 0;
        case WM_POWERBROADCAST:
            if (wp == PBT_POWERSETTINGCHANGE) {
                auto* ps = reinterpret_cast<POWERBROADCAST_SETTING*>(lp);
                if (ps && ps->DataLength >= sizeof(DWORD)) {
                    DWORD v = *reinterpret_cast<const DWORD*>(ps->Data);
                    if (IsEqualGUID(ps->PowerSetting, kDisplayState)) displayOff_ = v == 0;
                    else if (IsEqualGUID(ps->PowerSetting, kAcDcSource)) onBattery_ = v != 0;
                    EvaluatePolicy();
                }
            } else if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
                SetTimer(hwnd, TIMER_RELOAD, 2000, nullptr);
            }
            return TRUE;
        case WM_ENDSESSION:
            if (wp) {
                audio_->Stop();
                DestroyHosts();
            }
            return 0;
        case WM_CLOSE:
            return 0;  // only Quit() ends the app
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK App::HostWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* h = reinterpret_cast<Host*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            ValidateRect(hwnd, nullptr);  // all content comes from DirectComposition
            return 0;
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        case WM_SIZE:
            if (h && h->wallpaper) h->wallpaper->Resize(LOWORD(lp), HIWORD(lp));
            return 0;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace walley
