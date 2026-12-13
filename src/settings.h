// Settings and wallpaper library, stored as UTF-16 INI files in %APPDATA%\Walley.
#pragma once

#include "common.h"

#include <map>

namespace walley {

enum class ItemType { Image = 0, Gif = 1, Video = 2, Web = 3, Scene = 4 };
enum class SceneKind { Particles = 0, Snow = 1, Rain = 2, Starfield = 3, Visualizer = 4, Count = 5 };
enum class Policy { KeepRunning = 0, Pause = 1, Stop = 2 };
enum class FitMode { Fill = 0, Fit = 1, Stretch = 2, Center = 3 };
enum class LayoutMode { PerMonitor = 0, Duplicate = 1, Span = 2 };
enum class AttachMode { Auto = 0, WorkerW = 1, Progman = 2 };

const wchar_t* ItemTypeName(ItemType t);
const wchar_t* SceneName(SceneKind k);

struct Item {
    int id = 0;
    ItemType type = ItemType::Image;
    std::wstring title;
    std::wstring path;         // file (image/video/html); for scenes the scene index as text
    std::wstring background;   // optional background image for scenes
    std::string properties;    // JSON object {key: value} handed to web wallpapers
    bool builtin = false;

    SceneKind scene() const { return (SceneKind)_wtoi(path.c_str()); }
};

struct Settings {
    // Playback
    int volume = 30;
    bool muted = false;
    int fps = 30;
    FitMode fit = FitMode::Fill;
    LayoutMode layout = LayoutMode::PerMonitor;
    bool interactive = true;       // forward desktop mouse input to web wallpapers
    bool audioReactive = true;     // allow audio capture for visualisers / web wallpapers
    bool nativeStill = true;       // show still images through Windows itself (zero cost)

    // Performance
    Policy onFullscreen = Policy::Pause;
    Policy onMaximized = Policy::Pause;
    Policy onFocused = Policy::KeepRunning;
    Policy onBattery = Policy::Pause;
    bool efficiencyMode = true;    // EcoQoS + below-normal priority
    AttachMode attach = AttachMode::Auto;

    // Playlist
    bool playlist = false;
    int playlistMinutes = 30;
    bool shuffle = false;

    bool userPaused = false;

    // Monitor device name ("\\.\DISPLAY1") -> item id. "*" is used for Duplicate and Span.
    std::map<std::wstring, int> assignment;
};

class Library {
public:
    void Load();
    void Save() const;

    const std::vector<Item>& items() const { return items_; }
    const Item* Find(int id) const;
    int IndexOf(int id) const;

    // Adds a file or a folder (Wallpaper Engine project or a folder with index.html).
    // Returns the new item id, or 0 and an error message.
    int AddPath(const std::wstring& path, std::wstring* error);
    int AddScene(SceneKind kind, const std::wstring& background);
    bool Remove(int id);

private:
    std::vector<Item> items_;
    int nextId_ = 100;
};

class SettingsStore {
public:
    static void Load(Settings& s);
    static void Save(const Settings& s);
    static bool StartWithWindows();
    static void SetStartWithWindows(bool on);
};

std::wstring SettingsPath();
std::wstring LibraryPath();

}  // namespace walley
