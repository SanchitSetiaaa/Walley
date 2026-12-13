// Finding the window behind the desktop icons that wallpapers are parented to.
//
// Two layouts exist:
//  * Classic (Windows 10, Windows 11 before 24H2): after message 0x052C, Explorer moves the
//    icons (SHELLDLL_DefView) into a top-level WorkerW and creates a second WorkerW behind it.
//    Wallpaper hosts become children of that second WorkerW.
//  * Raised desktop (Windows 11 24H2+): Progman has no GDI redirection surface
//    (WS_EX_NOREDIRECTIONBITMAP); the icons and the wallpaper WorkerW are children of Progman.
//    Hosts become children of Progman placed directly below the icon view.
// In both layouts hosts present only through DirectComposition.
#pragma once

#include "settings.h"

namespace walley {

struct DesktopTarget {
    HWND progman = nullptr;
    HWND parent = nullptr;        // window to parent host windows to
    HWND insertAfter = nullptr;   // sibling the host goes right below (HWND_BOTTOM / icon view)
    HWND defView = nullptr;       // the icon view (SHELLDLL_DefView)
    HWND workerw = nullptr;       // WorkerW that paints the regular wallpaper
    bool raised = false;          // true on the 24H2+ desktop layout
};

DesktopTarget FindDesktopTarget(AttachMode mode);

// Still valid (Explorer not restarted, windows not recreated)?
bool DesktopTargetAlive(const DesktopTarget& target);

// Positions a host window over a screen rectangle inside the desktop target.
void PlaceHost(HWND host, const DesktopTarget& target, const RECT& screenRect);

// True if the window belongs to the desktop itself (icons, wallpaper, taskbar).
bool IsDesktopWindow(HWND hwnd);

// Repaints the normal Windows wallpaper (used when Walley hides or exits).
void RefreshSystemWallpaper();

}  // namespace walley
