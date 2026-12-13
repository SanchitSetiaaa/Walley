// Walley - lightweight animated wallpaper engine for Windows.
// Shared includes and small helpers.
#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <wrl/client.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace walley {

// Private window messages shared between components.
enum : UINT {
    WM_WALLEY_TRAY = WM_APP + 1,      // tray icon callback
    WM_WALLEY_VIDEO_EVENT,            // media engine event (wParam = event, lParam = param)
    WM_WALLEY_AUDIO,                  // new audio spectrum available
    WM_WALLEY_MOUSE,                  // desktop mouse event from the low-level hook
    WM_WALLEY_RELOAD,                 // rebuild hosts (display change, explorer restart)
    WM_WALLEY_EVALUATE,               // re-evaluate pause policy
    WM_WALLEY_LIBRARY_CHANGED,        // library or settings changed by the UI
};

std::wstring Utf8ToWide(const std::string& s);
std::string WideToUtf8(const std::wstring& s);
std::wstring ToLower(std::wstring s);
std::wstring FileExtension(const std::wstring& path);   // lower case, with dot
std::wstring FileName(const std::wstring& path);         // without directory
std::wstring FileStem(const std::wstring& path);         // without directory and extension
std::wstring DirectoryOf(const std::wstring& path);
std::wstring JoinPath(const std::wstring& a, const std::wstring& b);
bool FileExists(const std::wstring& path);
bool DirectoryExists(const std::wstring& path);
bool ReadFileUtf8(const std::wstring& path, std::string& out);
std::wstring ExePath();
std::wstring ExeDirectory();
std::wstring AppDataDirectory();      // %APPDATA%\Walley (created)
std::wstring LocalDataDirectory();    // %LOCALAPPDATA%\Walley (created)
std::wstring FormatW(const wchar_t* fmt, ...);

// Trims the working set so idle memory is handed back to Windows.
void TrimMemory();

// Scales a 96-dpi value to the given dpi.
inline int Scale(int v, UINT dpi) { return MulDiv(v, (int)dpi, 96); }

}  // namespace walley
