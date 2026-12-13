#include "log.h"

#include <cstdarg>

#include <shellapi.h>

namespace walley {

namespace {
HANDLE g_log = INVALID_HANDLE_VALUE;
DWORD g_written = 0;
constexpr DWORD kMaxLog = 2 * 1024 * 1024;
}  // namespace

std::wstring LogPath() { return JoinPath(LocalDataDirectory(), L"walley.log"); }

void OpenLogFile() {
    if (g_log != INVALID_HANDLE_VALUE) FlushFileBuffers(g_log);
    std::wstring args = L"\"" + LogPath() + L"\"";
    ShellExecuteW(nullptr, L"open", L"notepad.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

void LogInit() {
    g_log = CreateFileW(LogPath().c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_log != INVALID_HANDLE_VALUE) {
        const unsigned char bom[3] = {0xEF, 0xBB, 0xBF};
        DWORD w;
        WriteFile(g_log, bom, 3, &w, nullptr);
    }
    Log(L"Walley started. %ls", WindowsVersionString().c_str());
}

void Log(const wchar_t* fmt, ...) {
    if (g_log == INVALID_HANDLE_VALUE || g_written > kMaxLog) return;
    wchar_t msg[2048];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(msg, 2047, fmt, ap);
    va_end(ap);
    msg[2047] = 0;
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::wstring line = FormatW(L"%02d:%02d:%02d.%03d  ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds) + msg + L"\r\n";
    std::string utf8 = WideToUtf8(line);
    DWORD w = 0;
    WriteFile(g_log, utf8.data(), (DWORD)utf8.size(), &w, nullptr);
    g_written += w;
}

std::wstring WindowsVersionString() {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW v{sizeof(v)};
    if (auto fn = (RtlGetVersionFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")) fn(&v);
    DWORD ubr = 0, size = sizeof(ubr);
    RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR", RRF_RT_REG_DWORD,
                 nullptr, &ubr, &size);
    return FormatW(L"Windows %lu.%lu build %lu.%lu", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber, ubr);
}

std::wstring DescribeWindow(HWND hwnd) {
    if (!hwnd) return L"(null)";
    wchar_t cls[64] = L"?";
    GetClassNameW(hwnd, cls, 64);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    RECT r{};
    GetWindowRect(hwnd, &r);
    return FormatW(L"%p %ls pid=%lu style=0x%08lX ex=0x%08lX %ls rect=(%ld,%ld,%ld,%ld)", (void*)hwnd, cls, pid,
                   (unsigned long)GetWindowLongPtrW(hwnd, GWL_STYLE), (unsigned long)GetWindowLongPtrW(hwnd, GWL_EXSTYLE),
                   IsWindowVisible(hwnd) ? L"visible" : L"hidden", r.left, r.top, r.right, r.bottom);
}

}  // namespace walley
