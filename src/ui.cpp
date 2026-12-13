#include "ui.h"

#include "app.h"
#include "log.h"

#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>

#ifndef WM_COPYGLOBALDATA
#define WM_COPYGLOBALDATA 0x0049
#endif

namespace walley {

namespace {

const wchar_t kUiClass[] = L"WalleySettings";

enum CtlId : int {
    ID_LIST = 1000,
    ID_ADD_FILES,
    ID_ADD_FOLDER,
    ID_ADD_SCENE,
    ID_REMOVE,
    ID_SET_SELECTED,
    ID_SET_ALL,
    ID_DISPLAY,
    ID_LAYOUT,
    ID_CURRENT,
    ID_CLEAR,
    ID_VOLUME,
    ID_MUTE,
    ID_FIT,
    ID_FPS,
    ID_INTERACTIVE,
    ID_AUDIO,
    ID_PLAYLIST,
    ID_PLAYLIST_MIN,
    ID_SHUFFLE,
    ID_NEXT,
    ID_FULLSCREEN,
    ID_MAXIMIZED,
    ID_FOCUSED,
    ID_BATTERY,
    ID_EFFICIENCY,
    ID_NATIVE,
    ID_STARTUP,
    ID_ATTACH,
    ID_STATUS,
    ID_OPEN_LOG,
    ID_PAUSE,
    ID_HIDE,
    ID_EXIT,
    ID_SCENE_BASE = 2000,
};

struct CtlDef {
    int id;
    const wchar_t* cls;
    const wchar_t* text;
    DWORD style;
    int x, y, w, h;
};

constexpr DWORD kBtn = WS_TABSTOP | BS_PUSHBUTTON;
constexpr DWORD kChk = WS_TABSTOP | BS_AUTOCHECKBOX;
constexpr DWORD kCombo = WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL;
constexpr DWORD kLabel = SS_LEFT | SS_NOPREFIX;
constexpr DWORD kGroup = BS_GROUPBOX;

// Layout in 96-dpi units; scaled at runtime.
const CtlDef kControls[] = {
    {0, WC_STATICW, L"Library  (drop files or folders here)", kLabel, 12, 10, 440, 18},
    {ID_LIST, WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, 12, 30, 440, 432},
    {ID_ADD_FILES, WC_BUTTONW, L"Add &files...", kBtn, 12, 470, 106, 28},
    {ID_ADD_FOLDER, WC_BUTTONW, L"Add f&older...", kBtn, 123, 470, 106, 28},
    {ID_ADD_SCENE, WC_BUTTONW, L"Add &scene...", kBtn, 234, 470, 106, 28},
    {ID_REMOVE, WC_BUTTONW, L"&Remove", kBtn, 345, 470, 107, 28},
    {ID_SET_SELECTED, WC_BUTTONW, L"Set on &display", kBtn | BS_DEFPUSHBUTTON, 12, 504, 217, 30},
    {ID_SET_ALL, WC_BUTTONW, L"Set on &all displays", kBtn, 235, 504, 217, 30},

    {0, WC_BUTTONW, L"Display", kGroup, 468, 6, 420, 112},
    {0, WC_STATICW, L"Display:", kLabel, 480, 30, 70, 18},
    {ID_DISPLAY, WC_COMBOBOXW, L"", kCombo, 556, 26, 320, 200},
    {0, WC_STATICW, L"Layout:", kLabel, 480, 60, 70, 18},
    {ID_LAYOUT, WC_COMBOBOXW, L"", kCombo, 556, 56, 320, 200},
    {ID_CURRENT, WC_STATICW, L"", kLabel | SS_ENDELLIPSIS, 480, 90, 316, 18},
    {ID_CLEAR, WC_BUTTONW, L"Clear", kBtn, 800, 85, 76, 26},

    {0, WC_BUTTONW, L"Playback", kGroup, 468, 122, 420, 136},
    {0, WC_STATICW, L"Volume:", kLabel, 480, 146, 70, 18},
    {ID_VOLUME, TRACKBAR_CLASSW, L"", WS_TABSTOP | TBS_HORZ | TBS_NOTICKS, 552, 142, 240, 26},
    {ID_MUTE, WC_BUTTONW, L"&Mute", kChk, 800, 144, 76, 22},
    {0, WC_STATICW, L"Scaling:", kLabel, 480, 178, 70, 18},
    {ID_FIT, WC_COMBOBOXW, L"", kCombo, 556, 174, 120, 200},
    {0, WC_STATICW, L"FPS limit:", kLabel, 690, 178, 66, 18},
    {ID_FPS, WC_COMBOBOXW, L"", kCombo, 760, 174, 116, 300},
    {ID_INTERACTIVE, WC_BUTTONW, L"Mouse interaction (web)", kChk, 480, 206, 190, 22},
    {ID_AUDIO, WC_BUTTONW, L"Audio-reactive wallpapers", kChk, 680, 206, 196, 22},
    {0, WC_STATICW, L"Videos play at their own frame-rate and are decoded by the GPU.", kLabel, 480, 232, 396, 18},

    {0, WC_BUTTONW, L"Playlist", kGroup, 468, 262, 420, 62},
    {ID_PLAYLIST, WC_BUTTONW, L"Change every", kChk, 480, 288, 110, 22},
    {ID_PLAYLIST_MIN, WC_COMBOBOXW, L"", kCombo, 592, 286, 110, 300},
    {ID_SHUFFLE, WC_BUTTONW, L"Shuffle", kChk, 712, 288, 76, 22},
    {ID_NEXT, WC_BUTTONW, L"Next", kBtn, 800, 284, 76, 26},

    {0, WC_BUTTONW, L"Performance", kGroup, 468, 328, 420, 212},
    {0, WC_STATICW, L"Other app full-screen:", kLabel, 480, 352, 160, 18},
    {ID_FULLSCREEN, WC_COMBOBOXW, L"", kCombo, 650, 348, 226, 200},
    {0, WC_STATICW, L"Other app maximized:", kLabel, 480, 380, 160, 18},
    {ID_MAXIMIZED, WC_COMBOBOXW, L"", kCombo, 650, 376, 226, 200},
    {0, WC_STATICW, L"Other app focused:", kLabel, 480, 408, 160, 18},
    {ID_FOCUSED, WC_COMBOBOXW, L"", kCombo, 650, 404, 226, 200},
    {0, WC_STATICW, L"Running on battery:", kLabel, 480, 436, 160, 18},
    {ID_BATTERY, WC_COMBOBOXW, L"", kCombo, 650, 432, 226, 200},
    {ID_EFFICIENCY, WC_BUTTONW, L"Efficiency mode (low priority)", kChk, 480, 462, 210, 22},
    {ID_NATIVE, WC_BUTTONW, L"Let Windows show still images", kChk, 680, 462, 200, 22},
    {ID_STARTUP, WC_BUTTONW, L"Start with Windows", kChk, 480, 488, 190, 22},
    {0, WC_STATICW, L"Attach:", kLabel, 680, 491, 50, 18},
    {ID_ATTACH, WC_COMBOBOXW, L"", kCombo, 734, 486, 142, 200},

    {ID_STATUS, WC_STATICW, L"", kLabel | SS_ENDELLIPSIS, 12, 548, 456, 36},
    {ID_OPEN_LOG, WC_BUTTONW, L"Open &log", kBtn, 476, 550, 100, 30},
    {ID_PAUSE, WC_BUTTONW, L"&Pause all", WS_TABSTOP | BS_AUTOCHECKBOX | BS_PUSHLIKE, 580, 550, 100, 30},
    {ID_HIDE, WC_BUTTONW, L"Close", kBtn, 684, 550, 100, 30},
    {ID_EXIT, WC_BUTTONW, L"E&xit Walley", kBtn, 788, 550, 100, 30},
};

constexpr int kClientW = 900, kClientH = 594;

struct UiState {
    App* app = nullptr;
    std::vector<HWND> controls;  // parallel to kControls
    HWND hwnd = nullptr;
    HFONT font = nullptr;
    UINT dpi = 96;
    bool updating = false;
};

UiState g_ui;

HWND Ctl(int id) { return GetDlgItem(g_ui.hwnd, id); }

void ComboFill(int id, std::initializer_list<const wchar_t*> items, int sel) {
    HWND c = Ctl(id);
    SendMessageW(c, CB_RESETCONTENT, 0, 0);
    for (auto s : items) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(c, CB_SETCURSEL, sel, 0);
}

int ComboSel(int id) { return (int)SendMessageW(Ctl(id), CB_GETCURSEL, 0, 0); }
bool Checked(int id) { return SendMessageW(Ctl(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }
void SetCheck(int id, bool on) { SendMessageW(Ctl(id), BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); }

const int kFpsValues[] = {10, 15, 20, 24, 30, 45, 60, 75, 120, 144};
const int kMinuteValues[] = {1, 5, 10, 15, 30, 60, 120, 240, 480, 1440};

int SelectedItemId() {
    HWND list = Ctl(ID_LIST);
    int sel = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (sel < 0) return 0;
    LVITEMW it{};
    it.mask = LVIF_PARAM;
    it.iItem = sel;
    ListView_GetItem(list, &it);
    return (int)it.lParam;
}

int SelectedMonitor() {
    App& app = *g_ui.app;
    if (app.settings().layout != LayoutMode::PerMonitor) return -1;
    int sel = ComboSel(ID_DISPLAY);
    return sel >= (int)app.monitors().size() ? -1 : sel;
}

void RefreshCurrent() {
    App& app = *g_ui.app;
    int mon = SelectedMonitor();
    int id = app.AssignedItem(mon < 0 ? 0 : mon);
    const Item* it = app.library().Find(id);
    std::wstring text = L"Current: " + (it ? it->title : std::wstring(L"(none)"));
    SetWindowTextW(Ctl(ID_CURRENT), text.c_str());
}

void FillLibrary(int selectId = 0) {
    App& app = *g_ui.app;
    HWND list = Ctl(ID_LIST);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    std::vector<int> inUse;
    for (size_t m = 0; m < std::max<size_t>(1, app.monitors().size()); ++m) inUse.push_back(app.AssignedItem((int)m));
    int row = 0, selRow = -1;
    for (auto& item : app.library().items()) {
        LVITEMW it{};
        it.mask = LVIF_TEXT | LVIF_PARAM;
        it.iItem = row;
        it.lParam = item.id;
        std::wstring title = item.title;
        it.pszText = &title[0];
        ListView_InsertItem(list, &it);
        std::wstring type = item.type == ItemType::Scene ? std::wstring(L"Scene") : ItemTypeName(item.type);
        ListView_SetItemText(list, row, 1, &type[0]);
        std::wstring used;
        for (size_t m = 0; m < inUse.size(); ++m)
            if (inUse[m] == item.id) {
                if (app.settings().layout != LayoutMode::PerMonitor) { used = L"All"; break; }
                used += (used.empty() ? L"" : L", ") + std::to_wstring(m + 1);
            }
        ListView_SetItemText(list, row, 2, &used[0]);
        if (item.id == selectId) selRow = row;
        ++row;
    }
    if (selRow >= 0) {
        ListView_SetItemState(list, selRow, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, selRow, FALSE);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
}

void FillDisplays() {
    App& app = *g_ui.app;
    HWND c = Ctl(ID_DISPLAY);
    int prev = ComboSel(ID_DISPLAY);
    SendMessageW(c, CB_RESETCONTENT, 0, 0);
    for (auto& m : app.monitors()) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)m.name.c_str());
    SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"All displays");
    bool perMonitor = app.settings().layout == LayoutMode::PerMonitor;
    int sel = perMonitor ? std::clamp(prev, 0, (int)app.monitors().size()) : (int)app.monitors().size();
    SendMessageW(c, CB_SETCURSEL, sel, 0);
    EnableWindow(c, perMonitor);
}

void LoadControls() {
    g_ui.updating = true;
    const Settings& s = g_ui.app->settings();
    ComboFill(ID_LAYOUT, {L"A wallpaper per display", L"Same wallpaper on every display", L"Span one wallpaper across displays"},
              (int)s.layout);
    FillDisplays();
    SendMessageW(Ctl(ID_VOLUME), TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(Ctl(ID_VOLUME), TBM_SETPOS, TRUE, s.volume);
    SetCheck(ID_MUTE, s.muted);
    ComboFill(ID_FIT, {L"Fill", L"Fit", L"Stretch", L"Center"}, (int)s.fit);
    {
        HWND c = Ctl(ID_FPS);
        SendMessageW(c, CB_RESETCONTENT, 0, 0);
        int sel = 4;
        for (int i = 0; i < (int)(sizeof(kFpsValues) / sizeof(int)); ++i) {
            SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)std::to_wstring(kFpsValues[i]).c_str());
            if (kFpsValues[i] == s.fps) sel = i;
        }
        SendMessageW(c, CB_SETCURSEL, sel, 0);
    }
    SetCheck(ID_INTERACTIVE, s.interactive);
    SetCheck(ID_AUDIO, s.audioReactive);
    SetCheck(ID_PLAYLIST, s.playlist);
    {
        HWND c = Ctl(ID_PLAYLIST_MIN);
        SendMessageW(c, CB_RESETCONTENT, 0, 0);
        int sel = 4;
        for (int i = 0; i < (int)(sizeof(kMinuteValues) / sizeof(int)); ++i) {
            int v = kMinuteValues[i];
            std::wstring t = v < 60 ? FormatW(L"%d minute%s", v, v == 1 ? L"" : L"s")
                                    : FormatW(L"%d hour%s", v / 60, v == 60 ? L"" : L"s");
            SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)t.c_str());
            if (v == s.playlistMinutes) sel = i;
        }
        SendMessageW(c, CB_SETCURSEL, sel, 0);
    }
    SetCheck(ID_SHUFFLE, s.shuffle);
    auto policy = {L"Keep running", L"Pause", L"Stop (free memory)"};
    ComboFill(ID_FULLSCREEN, policy, (int)s.onFullscreen);
    ComboFill(ID_MAXIMIZED, policy, (int)s.onMaximized);
    ComboFill(ID_FOCUSED, policy, (int)s.onFocused);
    ComboFill(ID_BATTERY, policy, (int)s.onBattery);
    SetCheck(ID_EFFICIENCY, s.efficiencyMode);
    SetCheck(ID_NATIVE, s.nativeStill);
    SetCheck(ID_STARTUP, SettingsStore::StartWithWindows());
    ComboFill(ID_ATTACH, {L"Automatic", L"WorkerW", L"Progman"}, (int)s.attach);
    SetCheck(ID_PAUSE, s.userPaused);
    RefreshCurrent();
    g_ui.updating = false;
}

std::vector<std::wstring> PickFiles(bool folders, const wchar_t* title, bool multi, bool imagesOnly = false) {
    std::vector<std::wstring> result;
    ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return result;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    opts |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
    if (folders) opts |= FOS_PICKFOLDERS;
    if (multi) opts |= FOS_ALLOWMULTISELECT;
    dlg->SetOptions(opts);
    dlg->SetTitle(title);
    if (!folders) {
        COMDLG_FILTERSPEC all[] = {
            {L"Wallpapers", L"*.mp4;*.m4v;*.mov;*.webm;*.mkv;*.avi;*.wmv;*.gif;*.jpg;*.jpeg;*.png;*.bmp;*.webp;*.tif;*.tiff;*.jxr;*.heic;*.avif;*.html;*.htm"},
            {L"Videos", L"*.mp4;*.m4v;*.mov;*.webm;*.mkv;*.avi;*.wmv"},
            {L"Images", L"*.jpg;*.jpeg;*.png;*.bmp;*.webp;*.tif;*.tiff;*.gif;*.jxr;*.heic;*.avif"},
            {L"Web pages", L"*.html;*.htm"},
            {L"All files", L"*.*"},
        };
        COMDLG_FILTERSPEC images[] = {{L"Images", L"*.jpg;*.jpeg;*.png;*.bmp;*.webp;*.tif;*.tiff;*.jxr;*.heic;*.avif"}};
        if (imagesOnly) dlg->SetFileTypes(1, images);
        else dlg->SetFileTypes(5, all);
    }
    if (FAILED(dlg->Show(g_ui.hwnd))) return result;
    ComPtr<IShellItemArray> arr;
    if (FAILED(dlg->GetResults(&arr))) return result;
    DWORD n = 0;
    arr->GetCount(&n);
    for (DWORD i = 0; i < n; ++i) {
        ComPtr<IShellItem> si;
        PWSTR p = nullptr;
        if (SUCCEEDED(arr->GetItemAt(i, &si)) && SUCCEEDED(si->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
            result.push_back(p);
            CoTaskMemFree(p);
        }
    }
    return result;
}

void AddPaths(const std::vector<std::wstring>& paths) {
    App& app = *g_ui.app;
    std::wstring errors;
    int last = 0;
    for (auto& p : paths) {
        std::wstring err;
        int id = app.library().AddPath(p, &err);
        if (id) last = id;
        else errors += FileName(p) + L": " + err + L"\n";
    }
    app.library().Save();
    FillLibrary(last);
    if (!errors.empty()) MessageBoxW(g_ui.hwnd, errors.c_str(), L"Walley", MB_ICONWARNING);
}

void ApplyFromControls(int changedId) {
    if (g_ui.updating) return;
    App& app = *g_ui.app;
    Settings& s = app.settings();
    bool reload = false;
    switch (changedId) {
        case ID_LAYOUT: {
            auto l = (LayoutMode)ComboSel(ID_LAYOUT);
            if (l != s.layout) {
                // Carry the current wallpaper over to the new layout.
                int current = app.AssignedItem(0);
                s.layout = l;
                if (l != LayoutMode::PerMonitor && current && !s.assignment.count(L"*")) s.assignment[L"*"] = current;
                if (l == LayoutMode::PerMonitor && s.assignment.count(L"*"))
                    for (auto& m : app.monitors())
                        if (!s.assignment.count(m.device)) s.assignment[m.device] = s.assignment[L"*"];
                reload = true;
            }
            break;
        }
        case ID_MUTE: s.muted = Checked(ID_MUTE); break;
        case ID_FIT: s.fit = (FitMode)ComboSel(ID_FIT); break;
        case ID_FPS: s.fps = kFpsValues[std::max(0, ComboSel(ID_FPS))]; break;
        case ID_INTERACTIVE: s.interactive = Checked(ID_INTERACTIVE); break;
        case ID_AUDIO: s.audioReactive = Checked(ID_AUDIO); break;
        case ID_PLAYLIST: s.playlist = Checked(ID_PLAYLIST); break;
        case ID_PLAYLIST_MIN: s.playlistMinutes = kMinuteValues[std::max(0, ComboSel(ID_PLAYLIST_MIN))]; break;
        case ID_SHUFFLE: s.shuffle = Checked(ID_SHUFFLE); break;
        case ID_FULLSCREEN: s.onFullscreen = (Policy)ComboSel(ID_FULLSCREEN); break;
        case ID_MAXIMIZED: s.onMaximized = (Policy)ComboSel(ID_MAXIMIZED); break;
        case ID_FOCUSED: s.onFocused = (Policy)ComboSel(ID_FOCUSED); break;
        case ID_BATTERY: s.onBattery = (Policy)ComboSel(ID_BATTERY); break;
        case ID_EFFICIENCY: s.efficiencyMode = Checked(ID_EFFICIENCY); break;
        case ID_NATIVE: s.nativeStill = Checked(ID_NATIVE); reload = true; break;
        case ID_ATTACH: s.attach = (AttachMode)ComboSel(ID_ATTACH); reload = true; break;
        case ID_STARTUP: SettingsStore::SetStartWithWindows(Checked(ID_STARTUP)); return;
        default: return;
    }
    app.SettingsChanged(reload);
    if (changedId == ID_LAYOUT) {
        FillDisplays();
        FillLibrary(SelectedItemId());
        RefreshCurrent();
    }
    UiRefreshStatus();
}

void ShowSceneMenu() {
    RECT r;
    GetWindowRect(Ctl(ID_ADD_SCENE), &r);
    HMENU menu = CreatePopupMenu();
    for (int i = 0; i < (int)SceneKind::Count; ++i)
        AppendMenuW(menu, MF_STRING, ID_SCENE_BASE + i, SceneName((SceneKind)i));
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, r.left, r.bottom, 0, g_ui.hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd < ID_SCENE_BASE) return;
    auto kind = (SceneKind)(cmd - ID_SCENE_BASE);
    std::wstring bg;
    if (MessageBoxW(g_ui.hwnd, L"Use a background image behind the scene?", L"Walley", MB_YESNO | MB_ICONQUESTION) == IDYES) {
        auto files = PickFiles(false, L"Background image", false, true);
        if (!files.empty()) bg = files[0];
    }
    App& app = *g_ui.app;
    int id = app.library().AddScene(kind, bg);
    app.library().Save();
    FillLibrary(id);
}

void CreateControls() {
    g_ui.controls.clear();
    for (auto& c : kControls) {
        HWND h = CreateWindowExW(0, c.cls, c.text, WS_CHILD | WS_VISIBLE | c.style, 0, 0, 10, 10, g_ui.hwnd,
                                 (HMENU)(INT_PTR)c.id, GetModuleHandleW(nullptr), nullptr);
        g_ui.controls.push_back(h);
    }
    HWND list = Ctl(ID_LIST);
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    LVCOLUMNW col{};
    col.mask = LVCF_TEXT | LVCF_WIDTH;
    col.pszText = const_cast<wchar_t*>(L"Title");
    ListView_InsertColumn(list, 0, &col);
    col.pszText = const_cast<wchar_t*>(L"Type");
    ListView_InsertColumn(list, 1, &col);
    col.pszText = const_cast<wchar_t*>(L"Display");
    ListView_InsertColumn(list, 2, &col);
}

void Layout() {
    UINT dpi = g_ui.dpi;
    if (g_ui.font) DeleteObject(g_ui.font);
    NONCLIENTMETRICSW ncm{sizeof(ncm)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, dpi);
    g_ui.font = CreateFontIndirectW(&ncm.lfMessageFont);
    SendMessageW(g_ui.hwnd, WM_SETFONT, (WPARAM)g_ui.font, FALSE);
    for (size_t i = 0; i < g_ui.controls.size(); ++i) {
        const CtlDef& c = kControls[i];
        HWND h = g_ui.controls[i];
        if (!h) continue;
        SetWindowPos(h, nullptr, Scale(c.x, dpi), Scale(c.y, dpi), Scale(c.w, dpi), Scale(c.h, dpi),
                     SWP_NOZORDER | SWP_NOACTIVATE);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_ui.font, TRUE);
        if (wcscmp(c.cls, WC_COMBOBOXW) == 0) SendMessageW(h, CB_SETMINVISIBLE, 12, 0);
    }
    HWND list = Ctl(ID_LIST);
    ListView_SetColumnWidth(list, 0, Scale(260, dpi));
    ListView_SetColumnWidth(list, 1, Scale(100, dpi));
    ListView_SetColumnWidth(list, 2, Scale(56, dpi));
}

LRESULT CALLBACK UiProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            g_ui.hwnd = hwnd;
            g_ui.dpi = GetDpiForWindow(hwnd);
            CreateControls();
            Layout();
            LoadControls();
            FillLibrary();
            UiRefreshStatus();
            DragAcceptFiles(hwnd, TRUE);
            ChangeWindowMessageFilterEx(hwnd, WM_DROPFILES, MSGFLT_ALLOW, nullptr);
            ChangeWindowMessageFilterEx(hwnd, WM_COPYGLOBALDATA, MSGFLT_ALLOW, nullptr);
            return 0;
        }
        case WM_DPICHANGED: {
            g_ui.dpi = HIWORD(wp);
            auto* r = reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            Layout();
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            SetBkMode((HDC)wp, TRANSPARENT);
            return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
        case WM_DROPFILES: {
            HDROP drop = (HDROP)wp;
            UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            std::vector<std::wstring> paths;
            for (UINT i = 0; i < n; ++i) {
                wchar_t buf[MAX_PATH * 2];
                if (DragQueryFileW(drop, i, buf, MAX_PATH * 2)) paths.push_back(buf);
            }
            DragFinish(drop);
            AddPaths(paths);
            return 0;
        }
        case WM_HSCROLL:
            if ((HWND)lp == Ctl(ID_VOLUME)) {
                g_ui.app->settings().volume = (int)SendMessageW(Ctl(ID_VOLUME), TBM_GETPOS, 0, 0);
                if (LOWORD(wp) == TB_ENDTRACK || LOWORD(wp) == TB_THUMBPOSITION || LOWORD(wp) == TB_THUMBTRACK)
                    g_ui.app->SettingsChanged();
            }
            return 0;
        case WM_NOTIFY: {
            auto* nm = reinterpret_cast<NMHDR*>(lp);
            // A click (or double-click) on a library entry applies it right away.
            if (nm->idFrom == ID_LIST && (nm->code == NM_CLICK || nm->code == NM_DBLCLK) &&
                reinterpret_cast<NMITEMACTIVATE*>(lp)->iItem >= 0) {
                int id = SelectedItemId();
                if (id) {
                    g_ui.app->SetWallpaper(id, SelectedMonitor());
                    FillLibrary(id);
                    RefreshCurrent();
                    UiRefreshStatus();
                }
            }
            if (nm->idFrom == ID_LIST && nm->code == LVN_KEYDOWN &&
                reinterpret_cast<NMLVKEYDOWN*>(lp)->wVKey == VK_DELETE)
                PostMessageW(hwnd, WM_COMMAND, ID_REMOVE, 0);
            return 0;
        }
        case WM_COMMAND: {
            int id = LOWORD(wp), code = HIWORD(wp);
            App& app = *g_ui.app;
            if (code == CBN_SELCHANGE) {
                if (id == ID_DISPLAY) RefreshCurrent();
                else ApplyFromControls(id);
                return 0;
            }
            switch (id) {
                case ID_ADD_FILES: AddPaths(PickFiles(false, L"Add wallpapers", true)); break;
                case ID_ADD_FOLDER: AddPaths(PickFiles(true, L"Add a Wallpaper Engine project or web wallpaper folder", true)); break;
                case ID_ADD_SCENE: ShowSceneMenu(); break;
                case ID_REMOVE: {
                    int sel = SelectedItemId();
                    const Item* it = app.library().Find(sel);
                    if (it && it->builtin) {
                        MessageBoxW(hwnd, L"Built-in scenes cannot be removed.", L"Walley", MB_ICONINFORMATION);
                        break;
                    }
                    if (sel && app.library().Remove(sel)) {
                        app.library().Save();
                        if (app.settings().layout != LayoutMode::PerMonitor) {
                            if (app.AssignedItem(0) == sel) app.ClearWallpaper(-1);
                        } else {
                            for (int m = 0; m < (int)app.monitors().size(); ++m)
                                if (app.AssignedItem(m) == sel) app.ClearWallpaper(m);
                        }
                        FillLibrary();
                        RefreshCurrent();
                    }
                    break;
                }
                case ID_SET_SELECTED:
                case ID_SET_ALL: {
                    int sel = SelectedItemId();
                    if (!sel) {
                        MessageBoxW(hwnd, L"Select a wallpaper in the library first.", L"Walley", MB_ICONINFORMATION);
                        break;
                    }
                    app.SetWallpaper(sel, id == ID_SET_ALL ? -1 : SelectedMonitor());
                    FillLibrary(sel);
                    RefreshCurrent();
                    break;
                }
                case ID_CLEAR:
                    app.ClearWallpaper(SelectedMonitor());
                    FillLibrary(SelectedItemId());
                    RefreshCurrent();
                    break;
                case ID_NEXT:
                    app.NextWallpaper();
                    FillLibrary(SelectedItemId());
                    RefreshCurrent();
                    break;
                case ID_PAUSE: app.SetUserPaused(Checked(ID_PAUSE)); break;
                case ID_HIDE: DestroyWindow(hwnd); break;
                case ID_OPEN_LOG: OpenLogFile(); break;
                case ID_EXIT: app.Quit(); break;
                default:
                    if (code == BN_CLICKED) ApplyFromControls(id);
            }
            UiRefreshStatus();
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (g_ui.font) DeleteObject(g_ui.font);
            g_ui.font = nullptr;
            g_ui.hwnd = nullptr;
            g_ui.controls.clear();
            TrimMemory();
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

void ShowSettingsWindow(App& app) {
    g_ui.app = &app;
    if (g_ui.hwnd) {
        ShowWindow(g_ui.hwnd, SW_RESTORE);
        SetForegroundWindow(g_ui.hwnd);
        return;
    }
    static bool registered = false;
    if (!registered) {
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&icc);
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = UiProc;
        wc.hInstance = app.instance();
        wc.lpszClassName = kUiClass;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
        wc.hIcon = LoadIconW(app.instance(), MAKEINTRESOURCEW(1));
        wc.hIconSm = (HICON)LoadImageW(app.instance(), MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                       GetSystemMetrics(SM_CYSMICON), 0);
        RegisterClassExW(&wc);
        registered = true;
    }
    // Size the window for the DPI of the monitor it will appear on.
    POINT pt;
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    UINT dpi = 96;
    {
        HDC dc = GetDC(nullptr);
        dpi = (UINT)GetDeviceCaps(dc, LOGPIXELSX);
        ReleaseDC(nullptr, dc);
    }
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT r = {0, 0, Scale(kClientW, dpi), Scale(kClientH, dpi)};
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, dpi);
    int w = r.right - r.left, h = r.bottom - r.top;
    int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2;
    int y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - h) / 2;
    HWND hwnd = CreateWindowExW(0, kUiClass, L"Walley - Wallpapers", style, x, y, w, h, nullptr, nullptr, app.instance(), nullptr);
    if (!hwnd) return;
    UINT real = GetDpiForWindow(hwnd);
    if (real != dpi) {
        r = {0, 0, Scale(kClientW, real), Scale(kClientH, real)};
        AdjustWindowRectExForDpi(&r, style, FALSE, 0, real);
        SetWindowPos(hwnd, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
    }
    ShowWindow(hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd);
}

void CloseSettingsWindow() {
    if (g_ui.hwnd) DestroyWindow(g_ui.hwnd);
}

bool UiPreTranslateMessage(MSG* msg) {
    return g_ui.hwnd && IsDialogMessageW(g_ui.hwnd, msg);
}

void UiRefreshStatus() {
    if (!g_ui.hwnd || !g_ui.app) return;
    SetWindowTextW(Ctl(ID_STATUS), g_ui.app->StatusText().c_str());
}

void UiSettingsChangedExternally() {
    if (!g_ui.hwnd) return;
    LoadControls();
    UiRefreshStatus();
}

void UiLibraryChanged() {
    if (!g_ui.hwnd) return;
    FillLibrary();
    RefreshCurrent();
}

void UiMonitorsChanged() {
    if (!g_ui.hwnd) return;
    FillDisplays();
    FillLibrary(SelectedItemId());
    RefreshCurrent();
}

}  // namespace walley
