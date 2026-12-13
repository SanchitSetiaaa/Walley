// Media Foundation Media Engine declarations.
// The Windows SDK ships <mfmediaengine.h>; MinGW does not, so a minimal, ABI-identical
// declaration is provided for that toolchain (vtable order taken from the SDK IDL).
#pragma once

#include "common.h"

#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>

// winbase.h defines GetCurrentTime() as a macro, which clashes with IMFMediaEngine::GetCurrentTime.
#ifdef GetCurrentTime
#undef GetCurrentTime
#endif

#if defined(_MSC_VER) && __has_include(<mfmediaengine.h>)
#include <mfmediaengine.h>
#define WALLEY_HAVE_SDK_MEDIAENGINE 1
#else
#include <evr.h>

enum {
    MF_MEDIA_ENGINE_EVENT_ERROR = 5,
    MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA = 10,
    MF_MEDIA_ENGINE_EVENT_PLAYING = 13,
    MF_MEDIA_ENGINE_EVENT_ENDED = 19,
    MF_MEDIA_ENGINE_EVENT_FORMATCHANGE = 1000,
};

static const GUID CLSID_MFMediaEngineClassFactory = {0xb44392da, 0x499b, 0x446b, {0xa4, 0xcb, 0x00, 0x5f, 0xea, 0xd0, 0xe6, 0xd5}};
static const GUID MF_MEDIA_ENGINE_CALLBACK = {0xc60381b8, 0x83a4, 0x41f8, {0xa3, 0xd0, 0xde, 0x05, 0x07, 0x68, 0x49, 0xa9}};
static const GUID MF_MEDIA_ENGINE_PLAYBACK_HWND = {0xd988879b, 0x67c9, 0x4d92, {0xba, 0xa7, 0x6e, 0xad, 0xd4, 0x46, 0x03, 0x9d}};
static const GUID MF_MEDIA_ENGINE_DXGI_MANAGER = {0x065702da, 0x1094, 0x486d, {0x86, 0x17, 0xee, 0x7c, 0xc4, 0xee, 0x46, 0x48}};
static const GUID MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT = {0x5066893c, 0x8cf9, 0x42bc, {0x8b, 0x8a, 0x47, 0x22, 0x12, 0xe5, 0x27, 0x26}};
static const GUID IID_IMFMediaEngineClassFactory_W = {0x4d645ace, 0x26aa, 0x4688, {0x9b, 0xe1, 0xdf, 0x35, 0x16, 0x99, 0x0b, 0x93}};
static const GUID IID_IMFMediaEngineNotify_W = {0xfee7c112, 0xe776, 0x42b5, {0x9b, 0xbf, 0x00, 0x48, 0x52, 0x4e, 0x2b, 0xd5}};
static const GUID IID_IMFMediaEngineEx_W = {0x83015ead, 0xb1e6, 0x40d0, {0xa9, 0x8a, 0x37, 0x14, 0x5f, 0xfe, 0x1a, 0xd1}};

struct IMFMediaEngine : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetError(IUnknown** error) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetErrorCode(int error) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetSourceElements(IUnknown* elements) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetSource(BSTR url) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCurrentSource(BSTR* url) = 0;
    virtual USHORT STDMETHODCALLTYPE GetNetworkState() = 0;
    virtual int STDMETHODCALLTYPE GetPreload() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPreload(int preload) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetBuffered(IUnknown** buffered) = 0;
    virtual HRESULT STDMETHODCALLTYPE Load() = 0;
    virtual HRESULT STDMETHODCALLTYPE CanPlayType(BSTR type, int* answer) = 0;
    virtual USHORT STDMETHODCALLTYPE GetReadyState() = 0;
    virtual BOOL STDMETHODCALLTYPE IsSeeking() = 0;
    virtual double STDMETHODCALLTYPE GetCurrentTime() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetCurrentTime(double time) = 0;
    virtual double STDMETHODCALLTYPE GetStartTime() = 0;
    virtual double STDMETHODCALLTYPE GetDuration() = 0;
    virtual BOOL STDMETHODCALLTYPE IsPaused() = 0;
    virtual double STDMETHODCALLTYPE GetDefaultPlaybackRate() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultPlaybackRate(double rate) = 0;
    virtual double STDMETHODCALLTYPE GetPlaybackRate() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPlaybackRate(double rate) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPlayed(IUnknown** played) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSeekable(IUnknown** seekable) = 0;
    virtual BOOL STDMETHODCALLTYPE IsEnded() = 0;
    virtual BOOL STDMETHODCALLTYPE GetAutoPlay() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetAutoPlay(BOOL autoplay) = 0;
    virtual BOOL STDMETHODCALLTYPE GetLoop() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetLoop(BOOL loop) = 0;
    virtual HRESULT STDMETHODCALLTYPE Play() = 0;
    virtual HRESULT STDMETHODCALLTYPE Pause() = 0;
    virtual BOOL STDMETHODCALLTYPE GetMuted() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetMuted(BOOL muted) = 0;
    virtual double STDMETHODCALLTYPE GetVolume() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetVolume(double volume) = 0;
    virtual BOOL STDMETHODCALLTYPE HasVideo() = 0;
    virtual BOOL STDMETHODCALLTYPE HasAudio() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNativeVideoSize(DWORD* cx, DWORD* cy) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetVideoAspectRatio(DWORD* cx, DWORD* cy) = 0;
    virtual HRESULT STDMETHODCALLTYPE Shutdown() = 0;
    virtual HRESULT STDMETHODCALLTYPE TransferVideoFrame(IUnknown* surface, const MFVideoNormalizedRect* src,
                                                         const RECT* dst, const MFARGB* color) = 0;
    virtual HRESULT STDMETHODCALLTYPE OnVideoStreamTick(LONGLONG* time) = 0;
};

struct IMFMediaEngineEx : public IMFMediaEngine {
    virtual HRESULT STDMETHODCALLTYPE SetSourceFromByteStream(IMFByteStream* bytestream, BSTR url) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetStatistics(int stat_id, PROPVARIANT* stat) = 0;
    virtual HRESULT STDMETHODCALLTYPE UpdateVideoStream(const MFVideoNormalizedRect* src, const RECT* dst,
                                                        const MFARGB* border_color) = 0;
    // Further methods are not used.
};

struct IMFMediaEngineClassFactory : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateInstance(DWORD flags, IMFAttributes* attributes, IMFMediaEngine** engine) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateTimeRange(IUnknown** range) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateError(IUnknown** error) = 0;
};

struct IMFMediaEngineNotify : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE EventNotify(DWORD event, DWORD_PTR param1, DWORD param2) = 0;
};
#endif

namespace walley {
#if defined(WALLEY_HAVE_SDK_MEDIAENGINE)
inline const IID& IidMediaEngineClassFactory() { return __uuidof(IMFMediaEngineClassFactory); }
inline const IID& IidMediaEngineNotify() { return __uuidof(IMFMediaEngineNotify); }
inline const IID& IidMediaEngineEx() { return __uuidof(IMFMediaEngineEx); }
#else
inline const IID& IidMediaEngineClassFactory() { return IID_IMFMediaEngineClassFactory_W; }
inline const IID& IidMediaEngineNotify() { return IID_IMFMediaEngineNotify_W; }
inline const IID& IidMediaEngineEx() { return IID_IMFMediaEngineEx_W; }
#endif
}  // namespace walley
