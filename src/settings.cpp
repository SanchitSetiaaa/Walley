#include "settings.h"

#include "json.h"

namespace walley {

const wchar_t* ItemTypeName(ItemType t) {
    switch (t) {
        case ItemType::Image: return L"Image";
        case ItemType::Gif: return L"Animated image";
        case ItemType::Video: return L"Video";
        case ItemType::Web: return L"Web";
        case ItemType::Scene: return L"Scene";
    }
    return L"?";
}

const wchar_t* SceneName(SceneKind k) {
    switch (k) {
        case SceneKind::Particles: return L"Particle network";
        case SceneKind::Snow: return L"Snowfall";
        case SceneKind::Rain: return L"Rain";
        case SceneKind::Starfield: return L"Starfield";
        case SceneKind::Visualizer: return L"Audio visualizer";
        default: return L"Scene";
    }
}

std::wstring SettingsPath() { return JoinPath(AppDataDirectory(), L"settings.ini"); }
std::wstring LibraryPath() { return JoinPath(AppDataDirectory(), L"library.ini"); }

// WritePrivateProfileString keeps the file in UTF-16 if it already starts with a BOM.
static void EnsureUnicodeIni(const std::wstring& path) {
    if (FileExists(path)) return;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    const unsigned char bom[2] = {0xFF, 0xFE};
    DWORD w;
    WriteFile(f, bom, 2, &w, nullptr);
    CloseHandle(f);
}

static std::wstring IniGet(const std::wstring& file, const wchar_t* sec, const wchar_t* key, const wchar_t* def = L"") {
    std::wstring buf(32768, L'\0');
    DWORD n = GetPrivateProfileStringW(sec, key, def, &buf[0], (DWORD)buf.size(), file.c_str());
    buf.resize(n);
    return buf;
}

static int IniInt(const std::wstring& file, const wchar_t* sec, const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(sec, key, def, file.c_str());
}

static void IniSet(const std::wstring& file, const wchar_t* sec, const wchar_t* key, const std::wstring& v) {
    WritePrivateProfileStringW(sec, key, v.c_str(), file.c_str());
}

static void IniSetInt(const std::wstring& file, const wchar_t* sec, const wchar_t* key, int v) {
    IniSet(file, sec, key, std::to_wstring(v));
}

// ---------------------------------------------------------------------------------------------
// Settings

void SettingsStore::Load(Settings& s) {
    std::wstring f = SettingsPath();
    const wchar_t* g = L"general";
    s.volume = std::clamp(IniInt(f, g, L"volume", s.volume), 0, 100);
    s.muted = IniInt(f, g, L"muted", s.muted) != 0;
    s.fps = std::clamp(IniInt(f, g, L"fps", s.fps), 5, 144);
    s.fit = (FitMode)std::clamp(IniInt(f, g, L"fit", (int)s.fit), 0, 3);
    s.layout = (LayoutMode)std::clamp(IniInt(f, g, L"layout", (int)s.layout), 0, 2);
    s.interactive = IniInt(f, g, L"interactive", s.interactive) != 0;
    s.audioReactive = IniInt(f, g, L"audioReactive", s.audioReactive) != 0;
    s.nativeStill = IniInt(f, g, L"nativeStill", s.nativeStill) != 0;
    s.onFullscreen = (Policy)std::clamp(IniInt(f, g, L"onFullscreen", (int)s.onFullscreen), 0, 2);
    s.onMaximized = (Policy)std::clamp(IniInt(f, g, L"onMaximized", (int)s.onMaximized), 0, 2);
    s.onFocused = (Policy)std::clamp(IniInt(f, g, L"onFocused", (int)s.onFocused), 0, 2);
    s.onBattery = (Policy)std::clamp(IniInt(f, g, L"onBattery", (int)s.onBattery), 0, 2);
    s.efficiencyMode = IniInt(f, g, L"efficiencyMode", s.efficiencyMode) != 0;
    s.attach = (AttachMode)std::clamp(IniInt(f, g, L"attach", (int)s.attach), 0, 2);
    s.playlist = IniInt(f, g, L"playlist", s.playlist) != 0;
    s.playlistMinutes = std::clamp(IniInt(f, g, L"playlistMinutes", s.playlistMinutes), 1, 24 * 60);
    s.shuffle = IniInt(f, g, L"shuffle", s.shuffle) != 0;
    s.userPaused = IniInt(f, g, L"userPaused", 0) != 0;

    s.assignment.clear();
    std::wstring keys(32768, L'\0');
    DWORD n = GetPrivateProfileSectionW(L"monitors", &keys[0], (DWORD)keys.size(), f.c_str());
    for (const wchar_t* p = keys.c_str(); p < keys.c_str() + n && *p; p += wcslen(p) + 1) {
        std::wstring line = p;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        s.assignment[line.substr(0, eq)] = _wtoi(line.c_str() + eq + 1);
    }
}

void SettingsStore::Save(const Settings& s) {
    std::wstring f = SettingsPath();
    EnsureUnicodeIni(f);
    const wchar_t* g = L"general";
    IniSetInt(f, g, L"volume", s.volume);
    IniSetInt(f, g, L"muted", s.muted);
    IniSetInt(f, g, L"fps", s.fps);
    IniSetInt(f, g, L"fit", (int)s.fit);
    IniSetInt(f, g, L"layout", (int)s.layout);
    IniSetInt(f, g, L"interactive", s.interactive);
    IniSetInt(f, g, L"audioReactive", s.audioReactive);
    IniSetInt(f, g, L"nativeStill", s.nativeStill);
    IniSetInt(f, g, L"onFullscreen", (int)s.onFullscreen);
    IniSetInt(f, g, L"onMaximized", (int)s.onMaximized);
    IniSetInt(f, g, L"onFocused", (int)s.onFocused);
    IniSetInt(f, g, L"onBattery", (int)s.onBattery);
    IniSetInt(f, g, L"efficiencyMode", s.efficiencyMode);
    IniSetInt(f, g, L"attach", (int)s.attach);
    IniSetInt(f, g, L"playlist", s.playlist);
    IniSetInt(f, g, L"playlistMinutes", s.playlistMinutes);
    IniSetInt(f, g, L"shuffle", s.shuffle);
    IniSetInt(f, g, L"userPaused", s.userPaused);

    WritePrivateProfileSectionW(L"monitors", L"\0", f.c_str());
    for (auto& kv : s.assignment) IniSetInt(f, L"monitors", kv.first.c_str(), kv.second);
}

static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

bool SettingsStore::StartWithWindows() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    bool exists = RegQueryValueExW(k, L"Walley", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    RegCloseKey(k);
    return exists;
}

void SettingsStore::SetStartWithWindows(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return;
    if (on) {
        std::wstring cmd = L"\"" + ExePath() + L"\" --background";
        RegSetValueExW(k, L"Walley", 0, REG_SZ, (const BYTE*)cmd.c_str(), (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, L"Walley");
    }
    RegCloseKey(k);
}

// ---------------------------------------------------------------------------------------------
// Library

static bool TypeFromExtension(const std::wstring& ext, ItemType& type) {
    static const wchar_t* images[] = {L".jpg", L".jpeg", L".jpe", L".jfif", L".png", L".bmp", L".dib", L".tif",
                                      L".tiff", L".webp", L".jxr", L".wdp", L".heic", L".heif", L".ico", L".avif"};
    static const wchar_t* videos[] = {L".mp4", L".m4v", L".mov", L".webm", L".mkv", L".avi", L".wmv",
                                      L".asf", L".3gp", L".3g2", L".mpg", L".mpeg", L".ts", L".m2ts"};
    for (auto e : images) if (ext == e) { type = ItemType::Image; return true; }
    for (auto e : videos) if (ext == e) { type = ItemType::Video; return true; }
    if (ext == L".gif") { type = ItemType::Gif; return true; }
    if (ext == L".html" || ext == L".htm") { type = ItemType::Web; return true; }
    return false;
}

// Collects the default values of a Wallpaper Engine project's user properties.
static std::string ExtractProperties(const Json& project) {
    const Json& props = project["general"]["properties"];
    if (!props.isObject()) return {};
    Json out = Json::MakeObject();
    for (auto& kv : props.items()) {
        const Json& v = kv.second["value"];
        if (!v.isNull()) out.Set(kv.first, v);
    }
    return out.Dump();
}

// Reads a wallpaper folder: a Wallpaper Engine project.json (video / web) or a plain folder
// with index.html.
static bool ParseFolder(const std::wstring& path, Item& it, std::wstring* error) {
    std::wstring projectFile = JoinPath(path, L"project.json");
    std::string text;
    if (ReadFileUtf8(projectFile, text)) {
        bool ok = false;
        Json project = Json::Parse(text, &ok);
        if (!ok) { if (error) *error = L"project.json could not be parsed."; return false; }
        std::wstring type = ToLower(Utf8ToWide(project["type"].str()));
        std::wstring file = Utf8ToWide(project["file"].str());
        it.title = Utf8ToWide(project["title"].str());
        if (type == L"scene") {
            if (error) *error = L"Wallpaper Engine 'scene' projects use a proprietary format and are not supported. "
                                L"Video and web projects are supported.";
            return false;
        }
        if (type == L"application") {
            if (error) *error = L"Application wallpapers are not supported (they run arbitrary programs).";
            return false;
        }
        if (file.empty()) { if (error) *error = L"project.json has no 'file' entry."; return false; }
        it.path = JoinPath(path, file);
        if (type == L"video") it.type = ItemType::Video;
        else if (type == L"web") it.type = ItemType::Web;
        else if (!TypeFromExtension(FileExtension(it.path), it.type)) {
            if (error) *error = L"Unsupported project type: " + type;
            return false;
        }
        it.properties = ExtractProperties(project);
    } else if (FileExists(JoinPath(path, L"index.html"))) {
        it.type = ItemType::Web;
        it.path = JoinPath(path, L"index.html");
    } else {
        if (error) *error = L"The folder has no project.json or index.html.";
        return false;
    }
    if (it.title.empty()) it.title = FileName(path);
    return true;
}

// Wallpapers shipped next to the exe (<exe dir>\wallpapers\<name>). Their ids are derived from
// the folder name so assignments survive updates.
static void AddBundled(std::vector<Item>& items) {
    std::wstring root = JoinPath(ExeDirectory(), L"wallpapers");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(JoinPath(root, L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    std::vector<std::wstring> names;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.') names.push_back(fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(names.begin(), names.end());
    for (auto& name : names) {
        Item it;
        if (!ParseFolder(JoinPath(root, name), it, nullptr) || !FileExists(it.path)) continue;
        uint32_t hash = 2166136261u;
        for (wchar_t c : ToLower(name)) hash = (hash ^ (uint32_t)c) * 16777619u;
        it.id = 1000000 + (int)(hash % 1000000000u);
        it.builtin = true;
        items.push_back(it);
    }
}

void Library::Load() {
    items_.clear();
    for (int i = 0; i < (int)SceneKind::Count; ++i) {
        Item it;
        it.id = 1 + i;
        it.type = ItemType::Scene;
        it.title = SceneName((SceneKind)i);
        it.path = std::to_wstring(i);
        it.builtin = true;
        items_.push_back(it);
    }
    AddBundled(items_);

    std::wstring f = LibraryPath();
    nextId_ = std::max(100, IniInt(f, L"library", L"nextId", 100));
    std::wstring ids = IniGet(f, L"library", L"ids");
    size_t pos = 0;
    while (pos < ids.size()) {
        size_t comma = ids.find(L',', pos);
        if (comma == std::wstring::npos) comma = ids.size();
        int id = _wtoi(ids.substr(pos, comma - pos).c_str());
        pos = comma + 1;
        if (id <= 0) continue;
        std::wstring sec = L"item" + std::to_wstring(id);
        Item it;
        it.id = id;
        it.type = (ItemType)std::clamp(IniInt(f, sec.c_str(), L"type", 0), 0, 4);
        it.title = IniGet(f, sec.c_str(), L"title");
        it.path = IniGet(f, sec.c_str(), L"path");
        it.background = IniGet(f, sec.c_str(), L"background");
        it.properties = WideToUtf8(IniGet(f, sec.c_str(), L"properties"));
        if (it.path.empty()) continue;
        items_.push_back(it);
        nextId_ = std::max(nextId_, id + 1);
    }
}

void Library::Save() const {
    std::wstring f = LibraryPath();
    DeleteFileW(f.c_str());
    EnsureUnicodeIni(f);
    std::wstring ids;
    for (auto& it : items_) {
        if (it.builtin) continue;
        if (!ids.empty()) ids += L",";
        ids += std::to_wstring(it.id);
        std::wstring sec = L"item" + std::to_wstring(it.id);
        IniSetInt(f, sec.c_str(), L"type", (int)it.type);
        IniSet(f, sec.c_str(), L"title", it.title);
        IniSet(f, sec.c_str(), L"path", it.path);
        IniSet(f, sec.c_str(), L"background", it.background);
        IniSet(f, sec.c_str(), L"properties", Utf8ToWide(it.properties));
    }
    IniSet(f, L"library", L"ids", ids);
    IniSetInt(f, L"library", L"nextId", nextId_);
}

const Item* Library::Find(int id) const {
    for (auto& it : items_)
        if (it.id == id) return &it;
    return nullptr;
}

int Library::IndexOf(int id) const {
    for (size_t i = 0; i < items_.size(); ++i)
        if (items_[i].id == id) return (int)i;
    return -1;
}

int Library::AddPath(const std::wstring& rawPath, std::wstring* error) {
    std::wstring path = rawPath;
    while (!path.empty() && (path.back() == L'\\' || path.back() == L'/')) path.pop_back();

    Item it;
    if (DirectoryExists(path)) {
        if (!ParseFolder(path, it, error)) return 0;
    } else if (FileExists(path)) {
        std::wstring ext = FileExtension(path);
        if (!TypeFromExtension(ext, it.type)) {
            if (error) *error = L"Unsupported file type: " + ext;
            return 0;
        }
        it.path = path;
        it.title = FileStem(path);
    } else {
        if (error) *error = L"File not found: " + path;
        return 0;
    }

    if (!FileExists(it.path)) {
        if (error) *error = L"File not found: " + it.path;
        return 0;
    }
    for (auto& existing : items_)
        if (!existing.builtin && ToLower(existing.path) == ToLower(it.path)) return existing.id;

    it.id = nextId_++;
    items_.push_back(it);
    return it.id;
}

int Library::AddScene(SceneKind kind, const std::wstring& background) {
    Item it;
    it.id = nextId_++;
    it.type = ItemType::Scene;
    it.path = std::to_wstring((int)kind);
    it.background = background;
    it.title = std::wstring(SceneName(kind)) + (background.empty() ? L"" : L" - " + FileStem(background));
    items_.push_back(it);
    return it.id;
}

bool Library::Remove(int id) {
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].id == id && !items_[i].builtin) {
            items_.erase(items_.begin() + (long)i);
            return true;
        }
    }
    return false;
}

}  // namespace walley
