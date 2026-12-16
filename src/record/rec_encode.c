/* Recording encoders: WIC animated GIF writer and Media Foundation H.264/AAC writer. */
#include "record/rec_av_internal.h"

static const GUID k_mt_major = {0x48eba18e, 0xf8c9, 0x4687, {0xbf, 0x11, 0x0a, 0x74, 0xc9, 0xf9, 0x6a, 0x8f}};
static const GUID k_mt_subtype = {0xf7e34c9a, 0x42e8, 0x4714, {0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5}};
static const GUID k_mt_bitrate = {0x20332624, 0xfb0d, 0x4d9e, {0xbd, 0x0d, 0xcb, 0xf6, 0x78, 0x6c, 0x10, 0x2e}};
static const GUID k_mt_interlace = {0xe2724bb8, 0xe676, 0x4806, {0xb4, 0xb2, 0xa8, 0xd6, 0xef, 0xb4, 0x4c, 0xcd}};
static const GUID k_mt_frame_size = {0x1652c33d, 0xd6b2, 0x4012, {0xb8, 0x34, 0x72, 0x03, 0x08, 0x49, 0xa3, 0x7d}};
static const GUID k_mt_frame_rate = {0xc459a2e8, 0x3d2c, 0x4e44, {0xb1, 0x32, 0xfe, 0xe5, 0x15, 0x6c, 0x7b, 0xb0}};
static const GUID k_mt_par = {0xc6376a1e, 0x8d0a, 0x4027, {0xbe, 0x45, 0x6d, 0x9a, 0x0a, 0xd3, 0x9b, 0xb6}};
static const GUID k_mt_stride = {0x644b4e48, 0x1e02, 0x4516, {0xb0, 0xeb, 0xc0, 0x1c, 0xa9, 0xd4, 0x9a, 0xc6}};
static const GUID k_mt_indep = {0xc9173739, 0x5e56, 0x461c, {0xb7, 0x13, 0x46, 0xfb, 0x99, 0x5c, 0xb9, 0x5f}};
static const GUID k_mt_fixed = {0xb8ebefaf, 0xb718, 0x4e04, {0xb0, 0xa9, 0x11, 0x67, 0x75, 0xe3, 0x32, 0x1b}};
static const GUID k_mt_video = {0x73646976, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_h264 = {0x34363248, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_nv12 = {0x3231564e, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

static const GUID k_mt_audio = {0x73647561, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_aac = {0x00001610, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_pcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_mt_aud_ch = {0x37e48bf5, 0x645e, 0x4c5b, {0x89, 0xde, 0xad, 0xa9, 0xe2, 0x9b, 0x69, 0x6a}};
static const GUID k_mt_aud_rate = {0x5faeeae7, 0x0290, 0x4c31, {0x9e, 0x8a, 0xc5, 0x34, 0xf6, 0x8d, 0x9d, 0xba}};
static const GUID k_mt_aud_avg = {0x1aab75c8, 0xcfef, 0x451c, {0xab, 0x95, 0xac, 0x03, 0x4b, 0x8e, 0x17, 0x31}};
static const GUID k_mt_aud_align = {0x322de230, 0x9eeb, 0x43bd, {0xab, 0x7a, 0xff, 0x41, 0x22, 0x51, 0x54, 0x1d}};
static const GUID k_mt_aud_bits = {0xf2deb57f, 0x40fa, 0x4764, {0xaa, 0x33, 0xed, 0x4f, 0x2d, 0x1f, 0xf6, 0x69}};
static const GUID k_mt_aac_pt = {0xbfbabe79, 0x7434, 0x4d1c, {0x94, 0xf0, 0x72, 0xa3, 0xb9, 0xe1, 0x71, 0x88}};

static const GUID k_clsid_wic = {0xcacaf262, 0x9370, 0x4615, {0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a}};
static const GUID k_iid_wic = {0xec5ec8a9, 0xc395, 0x4314, {0x9c, 0x77, 0x54, 0xd7, 0xa9, 0x35, 0xff, 0x70}};
static const GUID k_fmt_gif = {0x1f8a5601, 0x7d4d, 0x4cbd, {0x9c, 0x82, 0x1b, 0xc8, 0xd4, 0xee, 0xb9, 0xa5}};
static const GUID k_wic_bgr32 = {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x0e}};
static const GUID k_wic_idx8 = {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x04}};

/* ---- WIC animated GIF writer ---------------------------------------------------- */

/* Hold one indexed frame until its duration is known. Compare pre-quantization
 * RGB, not dithered pixels or the unused high byte of a desktop BGRX surface. */
typedef struct GifState {
    uint32_t *previous;
    BYTE *indices;
    UINT left, top, width, height;
    WICColor colors[256], global[256];
    UINT count, global_count;
    int transparent;
    int64_t start_cs, end_cs;
    bool pending, local;
} GifState;

HRESULT rec_gif_open(Rec *r, const WCHAR *path)
{
    size_t pixels = (size_t)r->out_w * r->out_h;
    if (r->out_w > 65535 || r->out_h > 65535 || pixels > UINT32_MAX / 4)
        return E_INVALIDARG;
    GifState *g = r->gif = mem_alloc(sizeof *g);
    if (!g)
        return E_OUTOFMEMORY;
    g->previous = mem_alloc(pixels * 4);
    g->indices = mem_alloc(pixels);
    if (!g->previous || !g->indices)
        return E_OUTOFMEMORY;
    HRESULT hr = r->co_create(&k_clsid_wic, NULL, CLSCTX_INPROC_SERVER, &k_iid_wic, (void **)&r->wic);
    if (FAILED(hr))
        return hr;
    hr = IWICImagingFactory_CreateStream(r->wic, &r->gstream);
    if (FAILED(hr))
        return hr;
    hr = IWICStream_InitializeFromFilename(r->gstream, path, GENERIC_WRITE);
    if (FAILED(hr))
        return hr;
    hr = IWICImagingFactory_CreateEncoder(r->wic, &k_fmt_gif, NULL, &r->genc);
    if (FAILED(hr))
        return hr;
    hr = IWICBitmapEncoder_Initialize(r->genc, (IStream *)r->gstream, WICBitmapEncoderNoCache);
    if (FAILED(hr))
        return hr;
    IWICMetadataQueryWriter *mqw = NULL;
    if (SUCCEEDED(IWICBitmapEncoder_GetMetadataQueryWriter(r->genc, &mqw)) && mqw) {
        static const BYTE kApp[11] = {'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0'};
        static const BYTE kData[5] = {3, 1, 0, 0, 0};
        PROPVARIANT pv;
        memset(&pv, 0, sizeof pv);
        pv.vt = VT_UI1 | VT_VECTOR;
        pv.caub.cElems = 11;
        pv.caub.pElems = (BYTE *)kApp;
        IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/appext/Application", &pv);
        pv.caub.cElems = 5;
        pv.caub.pElems = (BYTE *)kData;
        IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/appext/Data", &pv);
        IWICMetadataQueryWriter_Release(mqw);
    }
    return S_OK;
}

static HRESULT gif_metadata(IWICBitmapFrameEncode *frame, const GifState *g, USHORT delay)
{
    IWICMetadataQueryWriter *mqw = NULL;
    HRESULT hr = IWICBitmapFrameEncode_GetMetadataQueryWriter(frame, &mqw);
    if (FAILED(hr))
        return hr;
    PROPVARIANT pv = {0};
    pv.vt = VT_UI2;
    pv.uiVal = (USHORT)g->left;
    hr = IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/imgdesc/Left", &pv);
    pv.uiVal = (USHORT)g->top;
    if (SUCCEEDED(hr))
        hr = IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/imgdesc/Top", &pv);
    pv.uiVal = delay;
    if (SUCCEEDED(hr))
        hr = IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/grctlext/Delay", &pv);
    pv.vt = VT_UI1;
    pv.bVal = 1; /* Keep the composited canvas for the next delta. */
    if (SUCCEEDED(hr))
        hr = IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/grctlext/Disposal", &pv);
    if (SUCCEEDED(hr) && g->transparent >= 0) {
        pv.bVal = (BYTE)g->transparent;
        hr = IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/grctlext/TransparentColorIndex", &pv);
        pv.vt = VT_BOOL;
        pv.boolVal = VARIANT_TRUE;
        if (SUCCEEDED(hr))
            hr = IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/grctlext/TransparencyFlag", &pv);
    }
    IWICMetadataQueryWriter_Release(mqw);
    return hr;
}

static HRESULT gif_emit(Rec *r, USHORT delay)
{
    GifState *g = r->gif;
    IWICBitmapFrameEncode *frame = NULL;
    IWICPalette *pal = NULL;
    WICPixelFormatGUID fmt = k_wic_idx8;
    HRESULT hr = IWICBitmapEncoder_CreateNewFrame(r->genc, &frame, NULL);
    if (FAILED(hr))
        return hr;
    hr = IWICBitmapFrameEncode_Initialize(frame, NULL);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_SetSize(frame, g->width, g->height);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_SetPixelFormat(frame, &fmt);
    if (SUCCEEDED(hr) && g->local) {
        hr = IWICImagingFactory_CreatePalette(r->wic, &pal);
        if (SUCCEEDED(hr))
            hr = IWICPalette_InitializeCustom(pal, g->colors, g->count);
        if (SUCCEEDED(hr))
            hr = IWICBitmapFrameEncode_SetPalette(frame, pal);
    }
    if (SUCCEEDED(hr))
        hr = gif_metadata(frame, g, delay);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_WritePixels(frame, g->height, g->width, g->width * g->height, g->indices);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_Commit(frame);
    if (pal) IWICPalette_Release(pal);
    IWICBitmapFrameEncode_Release(frame);
    return hr;
}

static HRESULT gif_flush(Rec *r, int64_t end_cs)
{
    GifState *g = r->gif;
    g->pending = false;
    int64_t duration = MAXI(2, end_cs - g->start_cs);
    /* Replaying a keep-disposal delta is idempotent. Leave at least 2 cs
     * for the final chunk when a static hold exceeds the GIF delay field. */
    while (duration > 65535) {
        USHORT chunk = duration == 65536 ? 65534 : 65535;
        HRESULT hr = gif_emit(r, chunk);
        if (FAILED(hr))
            return hr;
        duration -= chunk;
    }
    return gif_emit(r, (USHORT)duration);
}

/* Preserve exact UI colors when they fit. Zero in the hash table means empty. */
static bool gif_index_exact(Rec *r, UINT limit)
{
    GifState *g = r->gif;
    USHORT slots[512] = {0};
    g->count = 0;
    BYTE *dst = g->indices;
    for (UINT y = 0; y < g->height; ++y) {
        UINT base = (g->top + y) * r->out_w + g->left;
        for (UINT x = 0; x < g->width; ++x) {
            UINT i = base + x;
            WICColor c = r->work_bgra[i] | 0xff000000u;
            if (limit == 255 && c == (g->previous[i] | 0xff000000u)) {
                *dst++ = 255;
                continue;
            }
            UINT slot = (c * 2654435761u) >> 23;
            while (slots[slot] && g->colors[slots[slot] - 1] != c)
                slot = (slot + 1) & 511;
            if (!slots[slot]) {
                if (g->count == limit)
                    return false;
                g->colors[g->count++] = c;
                slots[slot] = (USHORT)g->count;
            }
            *dst++ = (BYTE)(slots[slot] - 1);
        }
    }
    return true;
}

static HRESULT gif_quantize(Rec *r, UINT limit)
{
    GifState *g = r->gif;
    IWICBitmap *bmp = NULL;
    IWICPalette *pal = NULL;
    IWICFormatConverter *conv = NULL;
    UINT stride = (UINT)r->out_w * 4, area = g->width * g->height;
    uint32_t *src = r->work_bgra + g->top * r->out_w + g->left;
    HRESULT hr = IWICImagingFactory_CreateBitmapFromMemory(r->wic, g->width, g->height, &k_wic_bgr32, stride,
                         (g->height - 1) * stride + g->width * 4, (BYTE *)src, &bmp);
    if (FAILED(hr))
        goto done;
    hr = IWICImagingFactory_CreatePalette(r->wic, &pal);
    if (FAILED(hr))
        goto done;
    hr = IWICPalette_InitializeFromBitmap(pal, (IWICBitmapSource *)bmp, limit, FALSE);
    if (FAILED(hr))
        goto done;
    hr = IWICPalette_GetColors(pal, limit, g->colors, &g->count);
    if (FAILED(hr))
        goto done;
    hr = IWICImagingFactory_CreateFormatConverter(r->wic, &conv);
    if (FAILED(hr))
        goto done;
    hr = IWICFormatConverter_Initialize(conv, (IWICBitmapSource *)bmp, &k_wic_idx8,
                                        WICBitmapDitherTypeErrorDiffusion, pal, 0.0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(hr))
        hr = IWICFormatConverter_CopyPixels(conv, NULL, g->width, area, g->indices);
    if (SUCCEEDED(hr) && limit == 255) {
        for (UINT y = 0; y < g->height; ++y) {
            UINT base = (g->top + y) * r->out_w + g->left;
            for (UINT x = 0; x < g->width; ++x)
                if (!((r->work_bgra[base + x] ^ g->previous[base + x]) & 0xffffff))
                    g->indices[y * g->width + x] = 255;
        }
    }
done:
    if (conv) IWICFormatConverter_Release(conv);
    if (pal) IWICPalette_Release(pal);
    if (bmp) IWICBitmap_Release(bmp);
    return hr;
}

/* Only reuse global entries that match exactly, including a spare slot for
 * transparency. Do not pin later scenes to the first frame's colors. */
static bool gif_use_global(GifState *g, bool holes)
{
    BYTE map[256], used[256] = {0};
    for (UINT i = 0; i < g->count; ++i) {
        UINT j = 0;
        while (j < g->global_count && g->global[j] != g->colors[i])
            ++j;
        if (j == g->global_count)
            return false;
        used[j] = 1;
        map[i] = (BYTE)j;
    }
    if (holes) {
        UINT j = 0;
        while (j < g->global_count && used[j])
            ++j;
        if (j == g->global_count)
            return false;
        g->transparent = (int)j;
        map[255] = (BYTE)j;
    }
    for (UINT i = 0; i < g->width * g->height; ++i)
        g->indices[i] = map[g->indices[i]];
    return true;
}

static HRESULT gif_palette(Rec *r, bool holes)
{
    GifState *g = r->gif;
    g->transparent = -1;
    if (!g->global_count) {
        IWICPalette *pal = NULL;
        g->global_count = MAXI(2, g->count);
        memcpy(g->global, g->colors, g->global_count * sizeof(WICColor));
        HRESULT hr = IWICImagingFactory_CreatePalette(r->wic, &pal);
        if (SUCCEEDED(hr))
            hr = IWICPalette_InitializeCustom(pal, g->global, g->global_count);
        if (SUCCEEDED(hr))
            hr = IWICBitmapEncoder_SetPalette(r->genc, pal);
        if (pal) IWICPalette_Release(pal);
        return hr;
    }
    /* After a local table, WIC may carry it forward on frames without an
     * explicit palette. Stay local from that point to avoid stale colors. */
    if (!g->local && gif_use_global(g, holes))
        return S_OK;
    g->local = true;
    if (holes) {
        g->transparent = (int)g->count;
        g->colors[g->count++] = 0;
        for (UINT i = 0; i < g->width * g->height; ++i)
            if (g->indices[i] == 255)
                g->indices[i] = (BYTE)g->transparent;
    }
    g->count = MAXI(2, g->count);
    return S_OK;
}

HRESULT rec_gif_write_frame(Rec *r, int tick)
{
    GifState *g = r->gif;
    UINT w = r->out_w, h = r->out_h;
    UINT left = 0, top = 0, right = w, bottom = h, changed = w * h;
    /* Round absolute ticks, not individual delays (15 fps alternates 6/7 cs). */
    int64_t start = ((int64_t)tick * 100 + r->fps / 2) / r->fps;
    g->end_cs = ((int64_t)tick * 100 + 100 + r->fps / 2) / r->fps;
    if (g->pending) {
        left = w; top = h; right = bottom = changed = 0;
        for (UINT y = 0; y < h; ++y) {
            for (UINT x = 0; x < w; ++x) {
                UINT i = y * w + x;
                if (!((g->previous[i] ^ r->work_bgra[i]) & 0xffffff))
                    continue;
                left = MINI(left, x);
                right = MAXI(right, x + 1);
                top = MINI(top, y);
                bottom = y + 1;
                ++changed;
            }
        }
        if (!changed)
            return S_OK;
        HRESULT hr = gif_flush(r, start);
        if (FAILED(hr))
            return hr;
    }
    g->left = left;
    g->top = top;
    g->width = right - left;
    g->height = bottom - top;
    bool holes = changed < g->width * g->height;
    UINT limit = holes ? 255 : 256;
    HRESULT hr = S_OK;
    if (!gif_index_exact(r, limit))
        hr = gif_quantize(r, limit);
    if (SUCCEEDED(hr))
        hr = gif_palette(r, holes);
    if (SUCCEEDED(hr)) {
        /* The capture loop refills work_bgra from clean_bgra every tick. */
        uint32_t *tmp = g->previous;
        g->previous = r->work_bgra;
        r->work_bgra = tmp;
        g->start_cs = start;
        g->pending = true;
    }
    return hr;
}

HRESULT rec_gif_close(Rec *r)
{
    GifState *g = r->gif;
    HRESULT hr = S_OK;
    if (g->pending) {
        hr = gif_flush(r, g->end_cs);
        if (SUCCEEDED(hr))
            hr = IWICBitmapEncoder_Commit(r->genc);
    }
    if (r->genc) { IWICBitmapEncoder_Release(r->genc); r->genc = NULL; }
    if (r->gstream) { IWICStream_Release(r->gstream); r->gstream = NULL; }
    if (r->wic) { IWICImagingFactory_Release(r->wic); r->wic = NULL; }
    mem_free(g->previous);
    mem_free(g->indices);
    mem_free(g);
    r->gif = NULL;
    return hr;
}

/* ---- Media Foundation H.264 + optional AAC writer ------------------------------- */

HRESULT rec_open_writer_try(Rec *r, const WCHAR *path, int fps, bool with_audio)
{
    IMFMediaType *vout = NULL, *vin = NULL, *aout = NULL, *ain = NULL;
    HRESULT hr = r->create_writer(path, NULL, NULL, &r->writer);
    if (FAILED(hr))
        goto done;
    hr = r->create_media_type(&vout);
    if (FAILED(hr))
        goto done;
    IMFMediaType_SetGUID(vout, &k_mt_major, &k_mt_video);
    IMFMediaType_SetGUID(vout, &k_mt_subtype, &k_fmt_h264);
    IMFMediaType_SetUINT32(vout, &k_mt_bitrate,
                           (UINT32)CLAMPI((int)((int64_t)r->out_w * r->out_h * fps / 10), 1000000, 40000000));
    IMFMediaType_SetUINT32(vout, &k_mt_interlace, 2);
    IMFMediaType_SetUINT64(vout, &k_mt_frame_size, ((UINT64)r->out_w << 32) | (UINT32)r->out_h);
    IMFMediaType_SetUINT64(vout, &k_mt_frame_rate, ((UINT64)fps << 32) | 1);
    IMFMediaType_SetUINT64(vout, &k_mt_par, (1ULL << 32) | 1);
    hr = IMFSinkWriter_AddStream(r->writer, vout, &r->vstream);
    if (FAILED(hr))
        goto done;

    hr = r->create_media_type(&vin);
    if (FAILED(hr))
        goto done;
    IMFMediaType_SetGUID(vin, &k_mt_major, &k_mt_video);
    IMFMediaType_SetGUID(vin, &k_mt_subtype, &k_fmt_nv12);
    IMFMediaType_SetUINT32(vin, &k_mt_interlace, 2);
    IMFMediaType_SetUINT32(vin, &k_mt_stride, (UINT32)r->out_w);
    IMFMediaType_SetUINT32(vin, &k_mt_indep, 1);
    IMFMediaType_SetUINT32(vin, &k_mt_fixed, 1);
    IMFMediaType_SetUINT64(vin, &k_mt_frame_size, ((UINT64)r->out_w << 32) | (UINT32)r->out_h);
    IMFMediaType_SetUINT64(vin, &k_mt_frame_rate, ((UINT64)fps << 32) | 1);
    IMFMediaType_SetUINT64(vin, &k_mt_par, (1ULL << 32) | 1);
    hr = IMFSinkWriter_SetInputMediaType(r->writer, r->vstream, vin, NULL);
    if (FAILED(hr))
        goto done;

    if (with_audio) {
        hr = r->create_media_type(&aout);
        if (FAILED(hr))
            goto done;
        IMFMediaType_SetGUID(aout, &k_mt_major, &k_mt_audio);
        IMFMediaType_SetGUID(aout, &k_mt_subtype, &k_fmt_aac);
        IMFMediaType_SetUINT32(aout, &k_mt_aud_ch, 2);
        IMFMediaType_SetUINT32(aout, &k_mt_aud_rate, REC_AUD_RATE);
        IMFMediaType_SetUINT32(aout, &k_mt_aud_bits, 16);
        IMFMediaType_SetUINT32(aout, &k_mt_aud_avg, 16000); /* 128 kbps */
        IMFMediaType_SetUINT32(aout, &k_mt_aac_pt, 0);
        hr = IMFSinkWriter_AddStream(r->writer, aout, &r->astream);
        if (FAILED(hr))
            goto done;

        hr = r->create_media_type(&ain);
        if (FAILED(hr))
            goto done;
        IMFMediaType_SetGUID(ain, &k_mt_major, &k_mt_audio);
        IMFMediaType_SetGUID(ain, &k_mt_subtype, &k_fmt_pcm);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_ch, 2);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_rate, REC_AUD_RATE);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_bits, 16);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_align, 4);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_avg, REC_AUD_RATE * 4);
        hr = IMFSinkWriter_SetInputMediaType(r->writer, r->astream, ain, NULL);
        if (FAILED(hr))
            goto done;
    }

    hr = IMFSinkWriter_BeginWriting(r->writer);
    if (FAILED(hr))
        goto done;

    hr = r->create_sample(&r->vsample);
    if (SUCCEEDED(hr))
        hr = r->create_memory_buffer((DWORD)((size_t)r->out_w * (size_t)r->out_h * 3 / 2), &r->vbuf);
    if (SUCCEEDED(hr))
        hr = IMFSample_AddBuffer(r->vsample, r->vbuf);
    if (SUCCEEDED(hr) && with_audio) {
        hr = r->create_sample(&r->asample);
        if (SUCCEEDED(hr))
            hr = r->create_memory_buffer(REC_AUD_CHUNK * 4, &r->abuf);
        if (SUCCEEDED(hr))
            hr = IMFSample_AddBuffer(r->asample, r->abuf);
    }
    if (SUCCEEDED(hr))
        r->audio_on = with_audio;
done:
    if (ain) IMFMediaType_Release(ain);
    if (aout) IMFMediaType_Release(aout);
    if (vin) IMFMediaType_Release(vin);
    if (vout) IMFMediaType_Release(vout);
    if (FAILED(hr)) {
        if (r->vsample) { IMFSample_Release(r->vsample); r->vsample = NULL; }
        if (r->vbuf) { IMFMediaBuffer_Release(r->vbuf); r->vbuf = NULL; }
        if (r->asample) { IMFSample_Release(r->asample); r->asample = NULL; }
        if (r->abuf) { IMFMediaBuffer_Release(r->abuf); r->abuf = NULL; }
        if (r->writer) { IMFSinkWriter_Release(r->writer); r->writer = NULL; }
    }
    return hr;
}

HRESULT rec_write_video(Rec *r, LONGLONG ts)
{
    const DWORD len = (DWORD)((size_t)r->out_w * (size_t)r->out_h * 3 / 2);
    BYTE *p = NULL;
    DWORD max = 0, cur = 0;
    HRESULT hr = IMFMediaBuffer_Lock(r->vbuf, &p, &max, &cur);
    if (FAILED(hr))
        return hr;
    memcpy(p, r->nv12, len);
    IMFMediaBuffer_SetCurrentLength(r->vbuf, len);
    IMFMediaBuffer_Unlock(r->vbuf);
    IMFSample_SetSampleTime(r->vsample, ts);
    IMFSample_SetSampleDuration(r->vsample, 10000000LL / r->fps);
    return IMFSinkWriter_WriteSample(r->writer, r->vstream, r->vsample);
}
