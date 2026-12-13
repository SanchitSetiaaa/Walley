// Walley entry point: single instance, command-line forwarding, message loop.
#include "app.h"
#include "log.h"

namespace {

const wchar_t kMutexName[] = L"Local\\Walley.SingleInstance.7f3c";

bool HasArg(const wchar_t* cmd, const wchar_t* arg) { return wcsstr(cmd, arg) != nullptr; }

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    const wchar_t* cmd = GetCommandLineW();

    HANDLE mutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // Forward our command line to the running instance and exit.
        HWND other = nullptr;
        for (int i = 0; i < 50 && !other; ++i) {
            other = FindWindowW(L"WalleyMsgWnd", nullptr);
            if (!other) Sleep(100);
        }
        if (other) {
            std::wstring line = cmd;
            COPYDATASTRUCT cds{};
            cds.dwData = 0x57414C4C;  // 'WALL'
            cds.cbData = (DWORD)((line.size() + 1) * sizeof(wchar_t));
            cds.lpData = (void*)line.c_str();
            DWORD_PTR result = 0;
            AllowSetForegroundWindow(ASFW_ANY);
            SendMessageTimeoutW(other, WM_COPYDATA, 0, (LPARAM)&cds, SMTO_ABORTIFHUNG, 5000, &result);
        }
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    if (HasArg(cmd, L"--quit") || HasArg(cmd, L"--exit")) {
        if (mutex) CloseHandle(mutex);
        return 0;  // nothing running
    }

    // Per-monitor DPI awareness is declared in the manifest; this is a fallback.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    walley::LogInit();
    walley::App app;
    bool background = HasArg(cmd, L"--background");
    if (!app.Init(instance, !background && !HasArg(cmd, L"--set"))) {
        MessageBoxW(nullptr, L"Walley could not start.", L"Walley", MB_ICONERROR);
        return 1;
    }
    app.HandleCommandLine(cmd, false);
    int rc = app.Run();

    CoUninitialize();
    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return rc;
}
