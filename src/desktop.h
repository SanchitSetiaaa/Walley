// Finding the window behind the desktop icons that wallpapers are parented to.
#pragma once

#include "settings.h"

namespace walley {

struct DesktopTarget {
    HWND parent = nullptr;        // window to parent host windows to
    HWND insertAfter = nullptr;   // z-order hint (Windows 11 24H2+ "raised desktop")
    HWND workerw = nullptr;       // WorkerW that paints the regular wallpaper
    bool raised = false;          // true on the 24H2+ desktop layout
    bool layered = false;         // host windows must be WS_EX_LAYERED to be composited
};

DesktopTarget FindDesktopTarget(AttachMode mode);

// Positions a host window over a screen rectangle inside the desktop target.
void PlaceHost(HWND host, const DesktopTarget& target, const RECT& screenRect);

// True if the window belongs to the desktop itself (icons, wallpaper, taskbar).
bool IsDesktopWindow(HWND hwnd);

// Repaints the normal Windows wallpaper (used when Walley hides or exits).
void RefreshSystemWallpaper();

}  // namespace walley
