// Diagnostic log: %LOCALAPPDATA%\Walley\walley.log (recreated at every start, capped in size).
#pragma once

#include "common.h"

namespace walley {

void LogInit();
void Log(const wchar_t* fmt, ...);
std::wstring LogPath();
void OpenLogFile();  // opens the log in Notepad
std::wstring WindowsVersionString();
std::wstring DescribeWindow(HWND hwnd);  // "0x1234 Progman ex=0x... visible"

}  // namespace walley
