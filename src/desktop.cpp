#include "desktop.h"

namespace walley {

namespace {

bool ClassIs(HWND hwnd, const wchar_t* name) {
    wchar_t cls[64];
    if (!GetClassNameW(hwnd, cls, 64)) return false;
    return wcscmp(cls, name) == 0;
}

struct EnumState {
    HWND workerw = nullptr;
};

BOOL CALLBACK FindWorkerW(HWND top, LPARAM lp) {
    auto* st = reinterpret_cast<EnumState*>(lp);
    if (FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr)) {
        // The WorkerW that follows the icon host is the one behind the icons.
        st->workerw = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
        return FALSE;
    }
    return TRUE;
}

}  // namespace

DesktopTarget FindDesktopTarget(AttachMode mode) {
    DesktopTarget t;
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman) return t;

    // Ask Explorer to create the WorkerW window that sits between the icons and the wallpaper.
    DWORD_PTR result = 0;
    SendMessageTimeoutW(progman, 0x052C, 0xD, 0x1, SMTO_NORMAL, 1000, &result);
    SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, &result);

    HWND defView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    if (defView) {
        // Windows 11 24H2+: icons and WorkerW are children of Progman.
        t.raised = true;
        t.workerw = FindWindowExW(progman, nullptr, L"WorkerW", nullptr);
        t.layered = true;
        if (mode == AttachMode::WorkerW && t.workerw) {
            t.parent = t.workerw;
        } else {
            t.parent = progman;
            t.insertAfter = defView;  // directly below the icons
        }
        return t;
    }

    EnumState st;
    EnumWindows(FindWorkerW, reinterpret_cast<LPARAM>(&st));
    t.workerw = st.workerw;
    if (mode == AttachMode::Progman || !st.workerw) {
        t.parent = progman;
    } else {
        t.parent = st.workerw;
    }
    return t;
}

void PlaceHost(HWND host, const DesktopTarget& target, const RECT& screenRect) {
    if (!target.parent) return;
    if (GetParent(host) != target.parent) SetParent(host, target.parent);
    RECT r = screenRect;
    MapWindowPoints(HWND_DESKTOP, target.parent, reinterpret_cast<POINT*>(&r), 2);
    UINT flags = SWP_NOACTIVATE;
    HWND after = target.insertAfter;
    if (!after) flags |= SWP_NOZORDER;
    SetWindowPos(host, after, r.left, r.top, r.right - r.left, r.bottom - r.top, flags);
    if (target.raised && target.workerw && target.parent != target.workerw) {
        // Keep the wallpaper-painting WorkerW underneath us.
        SetWindowPos(target.workerw, host, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

bool IsDesktopWindow(HWND hwnd) {
    if (!hwnd) return true;
    HWND root = GetAncestor(hwnd, GA_ROOT);
    if (!root) root = hwnd;
    return ClassIs(root, L"Progman") || ClassIs(root, L"WorkerW") || ClassIs(root, L"Shell_TrayWnd") ||
           ClassIs(root, L"Shell_SecondaryTrayWnd") || ClassIs(hwnd, L"WalleyHost");
}

void RefreshSystemWallpaper() {
    wchar_t path[MAX_PATH] = {};
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, path, 0);
    SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, path, SPIF_SENDCHANGE);
}

}  // namespace walley
