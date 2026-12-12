// Background video: H.264 MP4 decoded by Windows Media Foundation on a worker thread, looped.
#define COBJMACROS
#define _WIN32_WINNT 0x0601
#define WINVER 0x0601
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <shlwapi.h>
#include <propvarutil.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include "video.h"

// not declared by the mingw headers, but exported by mfplat.dll (Windows 7+)
HRESULT WINAPI MFCreateMFByteStreamOnStream(IStream *pStream, IMFByteStream **ppByteStream);

static const GUID kGuidNull = { 0 };
static SDL_Thread *sThread;
static SDL_mutex *sLock;
static volatile int sQuit, sPaused;
static unsigned char *sFrame; // BGRA, sW*sH
static int sW, sH, sNew, sOk;
static const void *sData;
static size_t sLen;

static int copy_sample(IMFSample *sample, int fw, int fh, LONG stride)
{
    IMFMediaBuffer *buf = NULL;
    if (FAILED(IMFSample_ConvertToContiguousBuffer(sample, &buf))) return 0;
    BYTE *p = NULL;
    DWORD max = 0, cur = 0;
    if (SUCCEEDED(IMFMediaBuffer_Lock(buf, &p, &max, &cur))) {
        int w = fw < sW ? fw : sW;
        int h = fh < sH ? fh : sH;
        LONG st = stride ? stride : fw * 4;
        BYTE *src0 = p;
        if (st < 0) src0 = p + (size_t)(-st) * (fh - 1);
        SDL_LockMutex(sLock);
        for (int y = 0; y < h; y++) {
            const BYTE *src = src0 + (ptrdiff_t)st * y;
            if (src < p || src + w * 4 > p + cur) break;
            memcpy(sFrame + (size_t)y * sW * 4, src, (size_t)w * 4);
        }
        sNew = 1;
        SDL_UnlockMutex(sLock);
        IMFMediaBuffer_Unlock(buf);
    }
    IMFMediaBuffer_Release(buf);
    return 1;
}

static int worker(void *arg)
{
    (void)arg;
    if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED))) return 0;
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) { CoUninitialize(); return 0; }

    IStream *stream = SHCreateMemStream((const BYTE *)sData, (UINT)sLen);
    IMFByteStream *bs = NULL;
    IMFAttributes *attr = NULL;
    IMFSourceReader *rd = NULL;
    IMFMediaType *mt = NULL, *cur = NULL;
    if (!stream || FAILED(MFCreateMFByteStreamOnStream(stream, &bs))) goto out;
    MFCreateAttributes(&attr, 2);
    IMFAttributes_SetUINT32(attr, &MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    if (FAILED(MFCreateSourceReaderFromByteStream(bs, attr, &rd))) goto out;
    IMFSourceReader_SetStreamSelection(rd, MF_SOURCE_READER_ALL_STREAMS, FALSE);
    IMFSourceReader_SetStreamSelection(rd, MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
    MFCreateMediaType(&mt);
    IMFMediaType_SetGUID(mt, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    IMFMediaType_SetGUID(mt, &MF_MT_SUBTYPE, &MFVideoFormat_RGB32);
    if (FAILED(IMFSourceReader_SetCurrentMediaType(rd, MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, mt))) goto out;
    if (FAILED(IMFSourceReader_GetCurrentMediaType(rd, MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur))) goto out;
    UINT64 fs = 0;
    IMFMediaType_GetUINT64(cur, &MF_MT_FRAME_SIZE, &fs);
    int fw = (int)(fs >> 32), fh = (int)(fs & 0xFFFFFFFF);
    UINT32 st32 = 0;
    LONG stride = 0;
    if (SUCCEEDED(IMFMediaType_GetUINT32(cur, &MF_MT_DEFAULT_STRIDE, &st32))) stride = (LONG)st32;
    else stride = fw * 4;
    if (fw <= 0 || fh <= 0) goto out;
    sOk = 1;

    Uint64 freq = SDL_GetPerformanceFrequency();
    Uint64 start = SDL_GetPerformanceCounter();
    LONGLONG base_ts = -1;
    Uint64 paused_at = 0;
    while (!sQuit) {
        if (sPaused) {
            if (!paused_at) paused_at = SDL_GetPerformanceCounter();
            SDL_Delay(50);
            continue;
        }
        if (paused_at) {
            start += SDL_GetPerformanceCounter() - paused_at;
            paused_at = 0;
        }
        DWORD idx = 0, flags = 0;
        LONGLONG ts = 0;
        IMFSample *s = NULL;
        HRESULT hr = IMFSourceReader_ReadSample(rd, MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &idx, &flags, &ts, &s);
        if (FAILED(hr)) break;
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            if (s) IMFSample_Release(s);
            PROPVARIANT pv;
            PropVariantInit(&pv);
            pv.vt = VT_I8;
            pv.hVal.QuadPart = 0;
            IMFSourceReader_SetCurrentPosition(rd, &kGuidNull, &pv);
            start = SDL_GetPerformanceCounter();
            base_ts = -1;
            continue;
        }
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
            IMFMediaType *nt = NULL;
            if (SUCCEEDED(IMFSourceReader_GetCurrentMediaType(rd, MF_SOURCE_READER_FIRST_VIDEO_STREAM, &nt))) {
                IMFMediaType_GetUINT64(nt, &MF_MT_FRAME_SIZE, &fs);
                fw = (int)(fs >> 32);
                fh = (int)(fs & 0xFFFFFFFF);
                if (SUCCEEDED(IMFMediaType_GetUINT32(nt, &MF_MT_DEFAULT_STRIDE, &st32))) stride = (LONG)st32;
                else stride = fw * 4;
                IMFMediaType_Release(nt);
            }
        }
        if (!s) continue;
        if (base_ts < 0) base_ts = ts;
        // wait until this frame's time (ts is in 100 ns units)
        double due = (double)(ts - base_ts) / 1e7;
        for (;;) {
            if (sQuit || sPaused) break;
            double now = (double)(SDL_GetPerformanceCounter() - start) / (double)freq;
            if (now >= due) break;
            double left = due - now;
            SDL_Delay(left > 0.02 ? 10 : 1);
        }
        copy_sample(s, fw, fh, stride);
        IMFSample_Release(s);
    }
out:
    if (cur) IMFMediaType_Release(cur);
    if (mt) IMFMediaType_Release(mt);
    if (rd) IMFSourceReader_Release(rd);
    if (attr) IMFAttributes_Release(attr);
    if (bs) IMFByteStream_Release(bs);
    if (stream) IStream_Release(stream);
    MFShutdown();
    CoUninitialize();
    return 0;
}

int video_start(const void *data, size_t len, int w, int h)
{
    sData = data;
    sLen = len;
    sW = w;
    sH = h;
    sFrame = calloc((size_t)w * h, 4);
    sLock = SDL_CreateMutex();
    sQuit = 0;
    sThread = SDL_CreateThread(worker, "video", NULL);
    return sThread ? 0 : -1;
}

void video_pause(int p) { sPaused = p; }

int video_upload(SDL_Texture *tex)
{
    int did = 0;
    if (!sLock) return 0;
    SDL_LockMutex(sLock);
    if (sNew) {
        SDL_UpdateTexture(tex, NULL, sFrame, sW * 4);
        sNew = 0;
        did = 1;
    }
    SDL_UnlockMutex(sLock);
    return did;
}

void video_stop(void)
{
    if (!sThread) return;
    sQuit = 1;
    SDL_WaitThread(sThread, NULL);
    sThread = NULL;
}
