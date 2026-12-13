#include "desktop.h"

#include "log.h"

namespace walley {

namespace {

bool ClassIs(HWND hwnd, const wchar_t* name) {
    wchar_t cls[64];
    if (!GetClassNameW(hwnd, cls, 64)) return false;
    return wcscmp(cls, name) == 0;
}

DWORD ProcessOf(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    return pid;
}

struct ClassicSearch {
    DWORD shellPid = 0;
    HWND iconHost = nullptr;  // top-level window that holds SHELLDLL_DefView
    HWND defView = nullptr;
};

BOOL CALLBACK FindIconHost(HWND top, LPARAM lp) {
    auto* st = reinterpret_cast<ClassicSearch*>(lp);
    if (ProcessOf(top) != st->shellPid) return TRUE;
    HWND dv = FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr);
    if (dv) {
        st->iconHost = top;
        st->defView = dv;
        return FALSE;
    }
    return TRUE;
}

// The wallpaper WorkerW in the classic layout: the visible shell WorkerW without icons that
// follows the icon host in z-order.
HWND FindClassicWorkerW(const ClassicSearch& st) {
    for (HWND w = FindWindowExW(nullptr, st.iconHost, L"WorkerW", nullptr); w;
         w = FindWindowExW(nullptr, w, L"WorkerW", nullptr)) {
        if (ProcessOf(w) != st.shellPid) continue;
        if (!IsWindowVisible(w)) continue;
        if (FindWindowExW(w, nullptr, L"SHELLDLL_DefView", nullptr)) continue;
        return w;
    }
    return nullptr;
}

}  // namespace

DesktopTarget FindDesktopTarget(AttachMode mode) {
    DesktopTarget t;
    HWND progman = GetShellWindow();
    if (!progman || !ClassIs(progman, L"Progman")) progman = FindWindowW(L"Progman", nullptr);
    if (!progman) {
        Log(L"Desktop: Progman not found (is Explorer running?)");
        return t;
    }
    t.progman = progman;
    DWORD shellPid = ProcessOf(progman);

    // Ask Explorer to create the WorkerW window that sits between the icons and the wallpaper.
    DWORD_PTR result = 0;
    SendMessageTimeoutW(progman, 0x052C, 0xD, 0x1, SMTO_NORMAL, 1000, &result);
    SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, &result);

    LONG_PTR progEx = GetWindowLongPtrW(progman, GWL_EXSTYLE);
    HWND defViewInProgman = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    t.raised = (progEx & WS_EX_NOREDIRECTIONBITMAP) != 0 ||
               (defViewInProgman && FindWindowExW(progman, nullptr, L"WorkerW", nullptr));

    if (t.raised) {
        t.defView = defViewInProgman;
        t.workerw = FindWindowExW(progman, nullptr, L"WorkerW", nullptr);
        t.parent = progman;
        t.insertAfter = t.defView ? t.defView : HWND_TOP;
        if (mode == AttachMode::WorkerW && t.workerw) {
            t.parent = t.workerw;
            t.insertAfter = HWND_TOP;
        }
        Log(L"Desktop: raised layout (24H2+). Progman=%ls DefView=%ls WorkerW=%ls", DescribeWindow(progman).c_str(),
            DescribeWindow(t.defView).c_str(), DescribeWindow(t.workerw).c_str());
        return t;
    }

    ClassicSearch st;
    st.shellPid = shellPid;
    EnumWindows(FindIconHost, reinterpret_cast<LPARAM>(&st));
    t.defView = st.defView;
    if (st.iconHost && st.iconHost != progman) t.workerw = FindClassicWorkerW(st);

    if (t.workerw && mode != AttachMode::Progman) {
        t.parent = t.workerw;
        t.insertAfter = HWND_TOP;
    } else {
        // No split happened (or the user asked for Progman): sit below the icons inside Progman.
        t.parent = progman;
        t.insertAfter = (defViewInProgman ? defViewInProgman : HWND_TOP);
    }
    Log(L"Desktop: classic layout. Progman=%ls IconHost=%ls WorkerW=%ls -> parent %ls", DescribeWindow(progman).c_str(),
        DescribeWindow(st.iconHost).c_str(), DescribeWindow(t.workerw).c_str(), DescribeWindow(t.parent).c_str());
    return t;
}

bool DesktopTargetAlive(const DesktopTarget& target) {
    if (!target.parent || !IsWindow(target.parent)) return false;
    if (target.progman && !IsWindow(target.progman)) return false;
    if (target.defView && !IsWindow(target.defView)) return false;
    return true;
}

void PlaceHost(HWND host, const DesktopTarget& target, const RECT& screenRect) {
    if (!target.parent) return;
    if (GetParent(host) != target.parent) SetParent(host, target.parent);
    RECT r = screenRect;
    MapWindowPoints(HWND_DESKTOP, target.parent, reinterpret_cast<POINT*>(&r), 2);
    HWND after = target.insertAfter ? target.insertAfter : HWND_TOP;
    SetWindowPos(host, after, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
    if (target.raised && target.workerw && target.parent == target.progman) {
        // The WorkerW paints the normal wallpaper; keep it beneath everything else.
        if (GetWindow(target.workerw, GW_HWNDLAST) != target.workerw)
            SetWindowPos(target.workerw, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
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
