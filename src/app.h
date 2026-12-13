// Application core: monitors, host windows, pause policy, playlist, tray icon, commands.
#pragma once

#include "audio.h"
#include "desktop.h"
#include "settings.h"
#include "wallpaper.h"

namespace walley {

struct MonitorInfo {
    std::wstring device;     // \\.\DISPLAY1
    std::wstring name;       // "Display 1 (2560x1440)"
    RECT rect{};
    HMONITOR handle = nullptr;
    bool primary = false;
};

enum class RunState { Running, Paused, Stopped };

class App {
public:
    bool Init(HINSTANCE instance, bool showUi);
    int Run();

    // Commands (UI, tray, command line).
    void SetWallpaper(int itemId, int monitorIndex);  // monitorIndex -1 = all
    void ClearWallpaper(int monitorIndex);
    void TogglePause();
    void SetUserPaused(bool paused);
    void NextWallpaper(bool fromTimer = false);
    void SetMuted(bool muted);
    void SettingsChanged(bool reloadAll = false);
    void ShowSettings();
    void Quit();
    void HandleCommandLine(const std::wstring& cmdLine, bool fromOtherInstance);
    void OnDeviceLost();

    Settings& settings() { return settings_; }
    Library& library() { return library_; }
    const std::vector<MonitorInfo>& monitors() const { return monitors_; }
    std::wstring StatusText() const;
    int AssignedItem(int monitorIndex) const;
    HWND messageWindow() const { return msgWnd_; }
    HINSTANCE instance() const { return instance_; }

private:
    struct Host {
        std::wstring key;                 // monitor device, or "*" for span
        RECT rect{};                      // screen coordinates
        std::vector<int> monitors;        // indices into monitors_
        HWND hwnd = nullptr;
        ComPtr<IDCompositionTarget> target;   // DirectComposition target for hwnd
        ComPtr<IDCompositionVisual> root;     // wallpapers add their visuals here
        std::unique_ptr<Wallpaper> wallpaper;
        int itemId = 0;
        bool native = false;              // still image shown by Windows itself
        RunState state = RunState::Running;
        double nextTick = -1;
        std::wstring error;
    };

    static LRESULT CALLBACK MsgWndProc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK HostWndProc(HWND, UINT, WPARAM, LPARAM);
    static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    LRESULT HandleMessage(HWND, UINT, WPARAM, LPARAM);

    void EnumerateMonitors();
    void RebuildHosts();
    void DestroyHosts();
    void LoadHost(Host& h);
    void UnloadHost(Host& h);
    int ItemForHost(const Host& h) const;
    void EvaluatePolicy();
    void ApplyState(Host& h, RunState state);
    void UpdateAudio();
    void UpdateMouseHook();
    void ApplyNativeStills();
    void UpdatePlaylistTimer();
    void ApplyProcessMode();
    void RunTicks();
    double NextDue() const;

    void AddTrayIcon();
    void RemoveTrayIcon();
    void ShowTrayMenu();
    void UpdateTrayTip();

    HINSTANCE instance_ = nullptr;
    HWND msgWnd_ = nullptr;
    Settings settings_;
    Library library_;
    std::vector<MonitorInfo> monitors_;
    std::vector<std::unique_ptr<Host>> hosts_;
    DesktopTarget desktop_;
    std::unique_ptr<AudioCapture> audio_;
    bool rawMouse_ = false;            // raw mouse input registered (desktop interaction)
    bool mousePending_ = false;        // a coalesced cursor update is queued
    HWINEVENTHOOK eventHooks_[4] = {};
    HANDLE frameTimer_ = nullptr;
    UINT taskbarCreatedMsg_ = 0;
    bool trayAdded_ = false;
    bool sessionLocked_ = false;
    bool displayOff_ = false;
    bool onBattery_ = false;
    HPOWERNOTIFY powerNotify_[2] = {};
    std::wstring pauseReason_;
};

App& TheApp();

}  // namespace walley
