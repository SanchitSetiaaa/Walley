// System audio spectrum via WASAPI loopback capture. Runs only while at least one
// visible wallpaper asks for audio; otherwise the capture thread does not exist.
#pragma once

#include "common.h"

namespace walley {

class AudioCapture {
public:
    explicit AudioCapture(HWND notify) : notify_(notify) {}
    ~AudioCapture() { Stop(); }

    void Start();
    void Stop();
    bool running() const { return thread_ != nullptr; }

    // Copies the latest 128 bands (64 left + 64 right, roughly 0..1). Called on the UI thread
    // after WM_WALLEY_AUDIO arrives.
    void Latest(float* out128);

private:
    static DWORD WINAPI ThreadProc(void* self);
    void Run();
    void Analyze(const float* samples, int count, float* bandsOut);

    HWND notify_;
    HANDLE thread_ = nullptr;
    HANDLE stopEvent_ = nullptr;
    CRITICAL_SECTION lock_;
    bool lockInit_ = false;
    float bands_[128] = {};
    volatile LONG pending_ = 0;
};

}  // namespace walley
