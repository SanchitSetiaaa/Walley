#include "audio.h"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>

#include <cmath>
#include <complex>

namespace walley {

namespace {

constexpr int kFftSize = 1024;
// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, defined here to avoid an extra import library.
const GUID kSubtypeFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
constexpr int kBands = 64;

void Fft(std::complex<float>* a, int n) {
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (int len = 2; len <= n; len <<= 1) {
        float ang = -2.0f * 3.14159265f / (float)len;
        std::complex<float> wl(cosf(ang), sinf(ang));
        for (int i = 0; i < n; i += len) {
            std::complex<float> w(1, 0);
            for (int j = 0; j < len / 2; ++j) {
                std::complex<float> u = a[i + j], v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

}  // namespace

void AudioCapture::Start() {
    if (thread_) return;
    if (!lockInit_) {
        InitializeCriticalSection(&lock_);
        lockInit_ = true;
    }
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    thread_ = CreateThread(nullptr, 0, ThreadProc, this, 0, nullptr);
}

void AudioCapture::Stop() {
    if (!thread_) return;
    SetEvent(stopEvent_);
    WaitForSingleObject(thread_, 3000);
    CloseHandle(thread_);
    CloseHandle(stopEvent_);
    thread_ = nullptr;
    stopEvent_ = nullptr;
    if (lockInit_) {
        EnterCriticalSection(&lock_);
        std::fill(std::begin(bands_), std::end(bands_), 0.0f);
        LeaveCriticalSection(&lock_);
    }
}

void AudioCapture::Latest(float* out) {
    InterlockedExchange(&pending_, 0);
    EnterCriticalSection(&lock_);
    std::copy(std::begin(bands_), std::end(bands_), out);
    LeaveCriticalSection(&lock_);
}

DWORD WINAPI AudioCapture::ThreadProc(void* self) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    static_cast<AudioCapture*>(self)->Run();
    CoUninitialize();
    return 0;
}

void AudioCapture::Analyze(const float* samples, int count, float* out) {
    // samples: the most recent kFftSize mono samples of one channel.
    std::complex<float> buf[kFftSize];
    for (int i = 0; i < kFftSize; ++i) {
        float w = 0.5f * (1 - cosf(2 * 3.14159265f * i / (kFftSize - 1)));  // Hann
        buf[i] = std::complex<float>(i < count ? samples[i] * w : 0, 0);
    }
    Fft(buf, kFftSize);
    // Logarithmic bands between ~40 Hz and ~16 kHz (at 48 kHz, bin width = 46.9 Hz).
    const float minBin = 1, maxBin = kFftSize / 2 * 0.68f;
    for (int b = 0; b < kBands; ++b) {
        float lo = minBin * powf(maxBin / minBin, (float)b / kBands);
        float hi = minBin * powf(maxBin / minBin, (float)(b + 1) / kBands);
        int i0 = (int)lo, i1 = std::max(i0 + 1, (int)hi);
        float peak = 0;
        for (int i = i0; i < i1 && i < kFftSize / 2; ++i) peak = std::max(peak, std::abs(buf[i]));
        float mag = peak / (kFftSize / 4.0f);
        float db = 20 * log10f(mag + 1e-9f);
        float v = (db + 60) / 60;                      // -60 dB .. 0 dB -> 0 .. 1
        v *= 0.8f + 0.6f * (float)b / kBands;          // lift highs a little, like WE
        out[b] = std::clamp(v, 0.0f, 1.2f);
    }
}

void AudioCapture::Run() {
    std::vector<float> left(kFftSize, 0), right(kFftSize, 0);
    float smoothed[128] = {};

    while (WaitForSingleObject(stopEvent_, 0) != WAIT_OBJECT_0) {
        ComPtr<IMMDeviceEnumerator> enumerator;
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> capture;
        WAVEFORMATEX* fmt = nullptr;
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
        if (SUCCEEDED(hr)) hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        if (SUCCEEDED(hr)) hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf()));
        if (SUCCEEDED(hr)) hr = client->GetMixFormat(&fmt);
        if (SUCCEEDED(hr)) hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 1000000, 0, fmt, nullptr);
        if (SUCCEEDED(hr)) hr = client->GetService(IID_PPV_ARGS(&capture));
        if (SUCCEEDED(hr)) hr = client->Start();
        if (FAILED(hr)) {
            if (fmt) CoTaskMemFree(fmt);
            // No output device (or it is being switched): try again later.
            if (WaitForSingleObject(stopEvent_, 2000) == WAIT_OBJECT_0) return;
            continue;
        }

        bool isFloat = fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
        if (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
            auto* ext = reinterpret_cast<WAVEFORMATEXTENSIBLE*>(fmt);
            isFloat = IsEqualGUID(ext->SubFormat, kSubtypeFloat);
        }
        const int channels = fmt->nChannels;
        const int bits = fmt->wBitsPerSample;
        double lastAnalysis = 0;
        int silentFrames = 0;
        LARGE_INTEGER freq;
        QueryPerformanceFrequency(&freq);

        while (WaitForSingleObject(stopEvent_, 15) != WAIT_OBJECT_0) {
            UINT32 packet = 0;
            hr = capture->GetNextPacketSize(&packet);
            if (FAILED(hr)) break;  // device changed: re-initialise
            bool gotAudio = false;
            while (packet > 0) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
                bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
                // Shift history and append the new frames.
                UINT32 keep = frames >= (UINT32)kFftSize ? 0 : kFftSize - frames;
                UINT32 skip = frames > (UINT32)kFftSize ? frames - kFftSize : 0;
                std::move(left.end() - keep, left.end(), left.begin());
                std::move(right.end() - keep, right.end(), right.begin());
                for (UINT32 f = skip; f < frames; ++f) {
                    float l = 0, r = 0;
                    if (!silent) {
                        if (isFloat && bits == 32) {
                            const float* s = reinterpret_cast<const float*>(data) + (size_t)f * channels;
                            l = s[0];
                            r = channels > 1 ? s[1] : s[0];
                        } else if (bits == 16) {
                            const int16_t* s = reinterpret_cast<const int16_t*>(data) + (size_t)f * channels;
                            l = s[0] / 32768.0f;
                            r = (channels > 1 ? s[1] : s[0]) / 32768.0f;
                        }
                    }
                    left[keep + f - skip] = l;
                    right[keep + f - skip] = r;
                    if (l != 0 || r != 0) gotAudio = true;
                }
                capture->ReleaseBuffer(frames);
                if (FAILED(capture->GetNextPacketSize(&packet))) break;
            }

            silentFrames = gotAudio ? 0 : silentFrames + 1;
            LARGE_INTEGER now;
            QueryPerformanceCounter(&now);
            double t = (double)now.QuadPart / (double)freq.QuadPart;
            if (t - lastAnalysis < 1.0 / 30) continue;
            lastAnalysis = t;

            // After ~1 s of silence stop waking the UI thread until sound returns.
            if (silentFrames > 70) {
                bool allZero = true;
                for (float v : smoothed) if (v > 0.001f) { allZero = false; break; }
                if (allZero) continue;
            }

            float bands[128];
            Analyze(left.data(), kFftSize, bands);
            Analyze(right.data(), kFftSize, bands + 64);
            for (int i = 0; i < 128; ++i)
                smoothed[i] = bands[i] > smoothed[i] ? bands[i] : smoothed[i] * 0.75f + bands[i] * 0.25f;

            EnterCriticalSection(&lock_);
            std::copy(std::begin(smoothed), std::end(smoothed), bands_);
            LeaveCriticalSection(&lock_);
            // Only one notification in flight; the UI reads the latest values.
            if (InterlockedCompareExchange(&pending_, 1, 0) == 0) PostMessageW(notify_, WM_WALLEY_AUDIO, 0, 0);
        }

        client->Stop();
        CoTaskMemFree(fmt);
    }
}

}  // namespace walley
