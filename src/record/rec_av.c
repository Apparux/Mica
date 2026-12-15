/* Recording A/V session lifecycle: dynamic DLL loading, BGRA->NV12 conversion,
 * open/close teardown, and the timed frame/audio capture loop (`rec_session_run`). */
#include "record/rec_av_internal.h"

void rec_log(const WCHAR *stage, HRESULT hr)
{
    WCHAR path[MAX_PATH];
    LOGF("rec", "%S hr=0x%08X", stage, (unsigned)hr);
    DWORD n = GetEnvironmentVariableW(L"MICA_RECORD_LOG", path, COUNTOF(path));
    if (!n || n >= COUNTOF(path))
        return;
    HANDLE f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    WCHAR buf[256];
    int len = wsprintfW(buf, L"%s hr=0x%08X\r\n", stage, (unsigned)hr);
    DWORD written;
    WriteFile(f, buf, (DWORD)len * sizeof(WCHAR), &written, NULL);
    CloseHandle(f);
}

/* ---- pixels --------------------------------------------------------------------- */

static inline uint8_t rec_y(uint32_t c)
{
    int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
    int v = ((47 * r + 157 * g + 16 * b + 128) >> 8) + 16;
    return (uint8_t)CLAMPI(v, 0, 255);
}

static void bgra_to_nv12(Rec *r, const uint32_t *src)
{
    const int w = r->out_w, h = r->out_h;
    uint8_t *y = r->nv12, *uv = r->nv12 + (size_t)w * (size_t)h;
    for (int j = 0; j < h; j += 2) {
        const uint32_t *p0 = src + (size_t)j * (size_t)w;
        const uint32_t *p1 = p0 + w;
        uint8_t *y0 = y + (size_t)j * (size_t)w;
        uint8_t *y1 = y0 + w;
        uint8_t *u = uv + (size_t)(j / 2) * (size_t)w;
        for (int i = 0; i < w; i += 2) {
            const uint32_t c00 = p0[i], c01 = p0[i + 1], c10 = p1[i], c11 = p1[i + 1];
            y0[i] = rec_y(c00);
            y0[i + 1] = rec_y(c01);
            y1[i] = rec_y(c10);
            y1[i + 1] = rec_y(c11);
            int rv = (((c00 >> 16) & 255) + ((c01 >> 16) & 255) + ((c10 >> 16) & 255) + ((c11 >> 16) & 255) + 2) >> 2;
            int gv = (((c00 >> 8) & 255) + ((c01 >> 8) & 255) + ((c10 >> 8) & 255) + ((c11 >> 8) & 255) + 2) >> 2;
            int bv = ((c00 & 255) + (c01 & 255) + (c10 & 255) + (c11 & 255) + 2) >> 2;
            u[i] = (uint8_t)CLAMPI(((-26 * rv - 87 * gv + 112 * bv + 128) >> 8) + 128, 0, 255);
            u[i + 1] = (uint8_t)CLAMPI(((112 * rv - 102 * gv - 10 * bv + 128) >> 8) + 128, 0, 255);
        }
    }
}

/* ---- lifecycle ------------------------------------------------------------------- */

static HRESULT rec_close(Rec *r)
{
    HRESULT result = S_OK;
    if (r->writer) {
        HRESULT hr = IMFSinkWriter_Finalize(r->writer);
        if (FAILED(hr)) {
            rec_log(L"finalize", hr);
            result = hr;
        }
        IMFSinkWriter_Release(r->writer);
        r->writer = NULL;
    }
    if (r->genc) {
        HRESULT hr = IWICBitmapEncoder_Commit(r->genc);
        if (FAILED(hr)) {
            rec_log(L"gif_commit", hr);
            result = hr;
        }
        IWICBitmapEncoder_Release(r->genc);
        r->genc = NULL;
    }
    if (r->gstream) { IWICStream_Release(r->gstream); r->gstream = NULL; }
    if (r->wic) { IWICImagingFactory_Release(r->wic); r->wic = NULL; }
    rec_aud_src_close(&r->aud_sys);
    rec_aud_src_close(&r->aud_mic);
    if (r->vsample) { IMFSample_Release(r->vsample); r->vsample = NULL; }
    if (r->vbuf) { IMFMediaBuffer_Release(r->vbuf); r->vbuf = NULL; }
    if (r->asample) { IMFSample_Release(r->asample); r->asample = NULL; }
    if (r->abuf) { IMFMediaBuffer_Release(r->abuf); r->abuf = NULL; }
    rec_release_display(r);
    img_destroy(&r->gdi);
    r->gdi_mode = false;
    mem_free(r->clean_bgra);
    mem_free(r->work_bgra);
    mem_free(r->nv12);
    r->clean_bgra = r->work_bgra = NULL;
    r->nv12 = NULL;
    rec_cursor_free(&r->cur);
    if (r->mf_started && r->mf_shutdown) r->mf_shutdown();
    if (r->com_owned && r->co_uninit) r->co_uninit();
    if (r->mfreadwrite) FreeLibrary(r->mfreadwrite);
    if (r->mfplat) FreeLibrary(r->mfplat);
    if (r->d3d11) FreeLibrary(r->d3d11);
    if (r->dxgi) FreeLibrary(r->dxgi);
    if (r->ole32) FreeLibrary(r->ole32);
    return result;
}

static HRESULT rec_open(Rec *r, const RecParams *p)
{
    memset(r, 0, sizeof *r);
    r->format = p->format;
    r->fps = CLAMPI(p->fps, 5, 60);
    r->ole32 = LoadLibraryW(L"ole32.dll");
    r->dxgi = LoadLibraryW(L"dxgi.dll");
    r->d3d11 = LoadLibraryW(L"d3d11.dll");
    if (!r->ole32)
        return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    PFN_CoInitializeEx co_init = (PFN_CoInitializeEx)(void *)GetProcAddress(r->ole32, "CoInitializeEx");
    r->co_uninit = (PFN_CoUninitialize)(void *)GetProcAddress(r->ole32, "CoUninitialize");
    r->co_create = (PFN_CoCreateInstance)(void *)GetProcAddress(r->ole32, "CoCreateInstance");
    r->co_free = (PFN_CoTaskMemFree)(void *)GetProcAddress(r->ole32, "CoTaskMemFree");
    if (r->dxgi)
        r->create_factory = (PFN_CreateDXGIFactory1)(void *)GetProcAddress(r->dxgi, "CreateDXGIFactory1");
    if (r->d3d11)
        r->create_device = (PFN_D3D11CreateDevice)(void *)GetProcAddress(r->d3d11, "D3D11CreateDevice");
    if (!co_init || !r->co_uninit || !r->co_create)
        return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);

    HRESULT hr = co_init(NULL, COINIT_MULTITHREADED);
    r->com_owned = hr == S_OK || hr == S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
        return hr;

    if (r->format == REC_FMT_MP4) {
        r->mfplat = LoadLibraryW(L"mfplat.dll");
        r->mfreadwrite = LoadLibraryW(L"mfreadwrite.dll");
        if (!r->mfplat || !r->mfreadwrite)
            return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
        PFN_MFStartup mf_start = (PFN_MFStartup)(void *)GetProcAddress(r->mfplat, "MFStartup");
        r->mf_shutdown = (PFN_MFShutdown)(void *)GetProcAddress(r->mfplat, "MFShutdown");
        r->create_media_type = (PFN_MFCreateMediaType)(void *)GetProcAddress(r->mfplat, "MFCreateMediaType");
        r->create_memory_buffer = (PFN_MFCreateMemoryBuffer)(void *)GetProcAddress(r->mfplat, "MFCreateMemoryBuffer");
        r->create_sample = (PFN_MFCreateSample)(void *)GetProcAddress(r->mfplat, "MFCreateSample");
        r->create_writer =
            (PFN_MFCreateSinkWriterFromURL)(void *)GetProcAddress(r->mfreadwrite, "MFCreateSinkWriterFromURL");
        if (!mf_start || !r->mf_shutdown || !r->create_media_type || !r->create_memory_buffer ||
            !r->create_sample || !r->create_writer)
            return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
        hr = mf_start(REC_MF_VERSION, 0);
        if (FAILED(hr))
            return hr;
        r->mf_started = true;
    }

    POINT mid = {p->region.left + (p->region.right - p->region.left) / 2,
                 p->region.top + (p->region.bottom - p->region.top) / 2};
    r->scale = dpi_scale_at(mid);
    if (r->scale < 1.f)
        r->scale = 1.f;
    r->mon = MonitorFromRect(&p->region, MONITOR_DEFAULTTONEAREST);
    r->region = p->region;
    hr = rec_open_capture(r);
    if (FAILED(hr))
        return hr;

    size_t npx = (size_t)r->out_w * (size_t)r->out_h;
    r->clean_bgra = mem_alloc(npx * 4);
    r->work_bgra = mem_alloc(npx * 4);
    if (!r->clean_bgra || !r->work_bgra)
        return E_OUTOFMEMORY;

    if (r->format == REC_FMT_GIF)
        return rec_gif_open(r, p->path);

    r->nv12 = mem_alloc(npx * 3 / 2);
    if (!r->nv12)
        return E_OUTOFMEMORY;
    bool want_aud = rec_aud_open(r, p->audio);
    hr = rec_open_writer_try(r, p->path, r->fps, want_aud);
    if (FAILED(hr) && want_aud) {
        /* Graceful degradation to video-only if AAC stream setup fails. */
        rec_aud_src_close(&r->aud_sys);
        rec_aud_src_close(&r->aud_mic);
        DeleteFileW(p->path);
        hr = rec_open_writer_try(r, p->path, r->fps, false);
    }
    return hr;
}

HRESULT rec_session_run(const RecParams *p, HANDLE stop, HANDLE pause, int max_ms,
                        HWND notify_wnd, UINT msg_started, bool *out_audio_active)
{
    Rec r;
    HRESULT hr = rec_open(&r, p);
    if (FAILED(hr)) {
        rec_log(L"open", hr);
        (void)rec_close(&r);
        DeleteFileW(p->path);
        return hr;
    }
    if (out_audio_active)
        *out_audio_active = r.audio_on;
    if (notify_wnd && msg_started)
        PostMessageW(notify_wnd, msg_started, r.audio_on ? 1 : 0, 0);

    double start = now_ms(), paused_at = 0, paused_total = 0, retry_at = 0;
    int last = -1;
    bool have = false, paused = false;
    r.btn_l = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    r.btn_r = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;

    for (;;) {
        bool stopping = stop && WaitForSingleObject(stop, 0) == WAIT_OBJECT_0;
        bool want_paused = pause && WaitForSingleObject(pause, 0) == WAIT_OBJECT_0;
        double now = now_ms();
        if (want_paused != paused) {
            if (want_paused)
                paused_at = now;
            else
                paused_total += now - paused_at;
            paused = want_paused;
        }
        bool muted = p->mute && InterlockedCompareExchange((volatile LONG *)p->mute, 0, 0) != 0;
        if (paused) {
            rec_audio_pump(&r, now - start - paused_total, true, muted);
            if (stopping)
                break;
            Sleep(10);
            continue;
        }
        double elapsed = now - start - paused_total;
        if (max_ms > 0 && elapsed >= max_ms)
            break;
        if (have) {
            rec_audio_pump(&r, elapsed, false, muted);
            if (stopping)
                break; /* Finalize the encoded frames without requiring another desktop read. */
        }

        int frame = (int)(elapsed * r.fps / 1000.0);
        if (frame <= last) {
            Sleep(1);
            continue;
        }
        bool got = false;
        if (!r.gdi_mode && !r.dupl)
            hr = DXGI_ERROR_ACCESS_LOST;
        else
            hr = have ? rec_grab(&r, 0, &got) : rec_grab_first(&r, &got);
        if (hr == DXGI_ERROR_ACCESS_LOST) {
            if (now_ms() >= retry_at) {
                retry_at = now_ms() + 250;
                if (rec_reopen(&r, false) == E_ABORT)
                    break;
            }
            if (!have) {
                if (stopping)
                    break;
                Sleep(10);
                continue;
            }
            hr = S_OK;
        }
        if (FAILED(hr))
            break;
        if (got)
            have = true;
        if (!have) {
            if (stopping)
                break;
            continue;
        }
        /* Composite onto clean frame every tick so cursor & ripples stay fluid on static screens. */
        memcpy(r.work_bgra, r.clean_bgra, (size_t)r.out_w * (size_t)r.out_h * 4);
        bool show_cur = !p->cursor || InterlockedCompareExchange((volatile LONG *)p->cursor, 0, 0) != 0;
        rec_ripple_poll_and_draw(&r, p->click_fx && show_cur, now);
        if (show_cur)
            rec_cursor_composite(&r);

        if (r.format == REC_FMT_GIF) {
            hr = rec_gif_write_frame(&r);
        } else {
            bgra_to_nv12(&r, r.work_bgra);
            hr = rec_write_video(&r, (LONGLONG)frame * 10000000LL / r.fps);
        }
        if (FAILED(hr))
            break;
        last = frame;
        if (stopping)
            break;
    }

    if (SUCCEEDED(hr) && !have)
        hr = E_FAIL;
    HRESULT close_hr = rec_close(&r);
    if (SUCCEEDED(hr))
        hr = close_hr;
    if (FAILED(hr)) {
        rec_log(L"run", hr);
        DeleteFileW(p->path);
    }
    return hr;
}
