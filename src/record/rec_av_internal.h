/* Private A/V engine types, constants, and internal declarations for src/record/. */
#pragma once
#include "core/common.h"
#include "core/config.h"
#include "record/rec.h"
#include <audioclient.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wincodec.h>

#define REC_MF_VERSION 0x00020070
#define REC_AUD_RATE   48000
#define REC_AUD_CHUNK  960   /* 20ms at 48kHz */
#define REC_AUD_RING   48000 /* 1s stereo int16 ring buffer */
#define REC_MAX_RIPPLE 8

typedef HRESULT(WINAPI *PFN_CreateDXGIFactory1)(REFIID, void **);
typedef HRESULT(WINAPI *PFN_D3D11CreateDevice)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT,
                                               const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **,
                                               D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
typedef HRESULT(WINAPI *PFN_MFStartup)(UINT32, UINT32);
typedef HRESULT(WINAPI *PFN_MFShutdown)(void);
typedef HRESULT(WINAPI *PFN_MFCreateMediaType)(IMFMediaType **);
typedef HRESULT(WINAPI *PFN_MFCreateMemoryBuffer)(DWORD, IMFMediaBuffer **);
typedef HRESULT(WINAPI *PFN_MFCreateSample)(IMFSample **);
typedef HRESULT(WINAPI *PFN_MFCreateSinkWriterFromURL)(const WCHAR *, IMFByteStream *, IMFAttributes *,
                                                       IMFSinkWriter **);
typedef HRESULT(WINAPI *PFN_CoInitializeEx)(void *, DWORD);
typedef void(WINAPI *PFN_CoUninitialize)(void);
typedef HRESULT(WINAPI *PFN_CoCreateInstance)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);
typedef void(WINAPI *PFN_CoTaskMemFree)(LPVOID);

typedef struct {
    HCURSOR handle;
    int w, h, hot_x, hot_y;
    uint32_t *px;
    uint8_t *alpha;
    bool visible;
    int x, y; /* top-left relative to cropped output frame */
} RecCursor;

typedef struct {
    bool active, right;
    int x, y;   /* relative to cropped output frame */
    double t0;
} RecRipple;

typedef struct {
    IAudioClient *client;
    IAudioCaptureClient *cap;
    int rate, ch, bits;
    bool is_float;
    int16_t *ring; /* REC_AUD_RING stereo frames */
    int rd, wr, count;
    double frac;
    float prev_l, prev_r;
} RecAudSrc;

typedef struct {
    HMODULE dxgi, d3d11, mfplat, mfreadwrite, ole32;
    PFN_MFShutdown mf_shutdown;
    PFN_CoUninitialize co_uninit;
    PFN_CoCreateInstance co_create;
    PFN_CoTaskMemFree co_free;
    PFN_CreateDXGIFactory1 create_factory;
    PFN_D3D11CreateDevice create_device;
    PFN_MFCreateMediaType create_media_type;
    PFN_MFCreateMemoryBuffer create_memory_buffer;
    PFN_MFCreateSample create_sample;
    PFN_MFCreateSinkWriterFromURL create_writer;
    bool com_owned, mf_started;

    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    IDXGIOutputDuplication *dupl;
    ID3D11Texture2D *staging;
    int tex_w, tex_h, mon_x, mon_y;
    float scale;
    int src_x, src_y, out_w, out_h;
    HMONITOR mon;
    RECT region;
    int format, fps;
    bool gdi_mode;
    Img gdi;

    uint32_t *clean_bgra; /* unmodified cropped desktop frame */
    uint32_t *work_bgra;  /* composited with ripples + cursor */
    uint8_t *nv12;

    /* MP4 writer */
    IMFSinkWriter *writer;
    DWORD vstream, astream;
    IMFSample *vsample, *asample;
    IMFMediaBuffer *vbuf, *abuf;
    bool audio_on;
    RecAudSrc aud_sys, aud_mic;
    int64_t aud_written;

    /* WIC GIF writer */
    IWICImagingFactory *wic;
    IWICStream *gstream;
    IWICBitmapEncoder *genc;
    struct GifState *gif;

    RecCursor cur;
    RecRipple rip[REC_MAX_RIPPLE];
    bool btn_l, btn_r;
} Rec;

/* rec_capture.c */
void rec_cursor_free(RecCursor *c);
void rec_ripple_poll_and_draw(Rec *r, bool enabled, double now);
void rec_cursor_composite(Rec *r);
void rec_release_display(Rec *r);
HRESULT rec_open_capture(Rec *r);
HRESULT rec_reopen(Rec *r, bool gdi_only);
HRESULT rec_grab(Rec *r, UINT timeout, bool *got);
HRESULT rec_grab_first(Rec *r, bool *got);

/* rec_audio.c */
void rec_aud_src_close(RecAudSrc *s);
bool rec_aud_open(Rec *r, int mode);
void rec_audio_pump(Rec *r, double elapsed_ms, bool paused, bool muted);

/* rec_encode.c */
HRESULT rec_gif_open(Rec *r, const WCHAR *path);
HRESULT rec_gif_write_frame(Rec *r, int tick);
HRESULT rec_gif_close(Rec *r);
HRESULT rec_open_writer_try(Rec *r, const WCHAR *path, int fps, bool with_audio);
HRESULT rec_write_video(Rec *r, LONGLONG ts);
