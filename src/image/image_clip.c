/* Encode bottom-up 24bpp DIBs and top-down 32bpp straight-BGRA buffers as PNG, plus RGBA save/clipboard. */
#include "image/image.h"
#include <wincodec.h>

static HGLOBAL encode_png_rows(UINT width, UINT height, UINT row_bytes, WICPixelFormatGUID fmt,
                               const uint8_t *bottom_up_dib, const uint32_t *top_down_px, int px_stride,
                               ULONG *out_size)
{
    IWICImagingFactory *factory = NULL;
    IStream *stream = NULL;
    IWICBitmapEncoder *encoder = NULL;
    IWICBitmapFrameEncode *frame = NULL;
    uint8_t *rows = NULL;
    HGLOBAL png = NULL;
    bool ok = false;
    if (FAILED(com_create(&CLSID_WICImagingFactory, &IID_IWICImagingFactory, (void **)&factory)))
        goto done;
    typedef HRESULT (WINAPI *CreateStreamFn)(HGLOBAL, BOOL, IStream **);
    CreateStreamFn create_stream = (CreateStreamFn)(void *)GetProcAddress(GetModuleHandleW(L"ole32.dll"),
                                                                       "CreateStreamOnHGlobal");
    if (!create_stream || FAILED(create_stream(NULL, TRUE, &stream)))
        goto done;
    if (FAILED(IWICImagingFactory_CreateEncoder(factory, &GUID_ContainerFormatPng, NULL, &encoder)) ||
        FAILED(IWICBitmapEncoder_Initialize(encoder, stream, WICBitmapEncoderNoCache)) ||
        FAILED(IWICBitmapEncoder_CreateNewFrame(encoder, &frame, NULL)) ||
        FAILED(IWICBitmapFrameEncode_Initialize(frame, NULL)))
        goto done;
    WICPixelFormatGUID got_fmt = fmt;
    if (FAILED(IWICBitmapFrameEncode_SetSize(frame, width, height)) ||
        FAILED(IWICBitmapFrameEncode_SetPixelFormat(frame, &got_fmt)) ||
        memcmp(&got_fmt, &fmt, sizeof fmt))
        goto done;
    if (top_down_px && px_stride == (int)width) {
        if (FAILED(IWICBitmapFrameEncode_WritePixels(frame, height, row_bytes, row_bytes * height,
                                                     (BYTE *)(void *)top_down_px)))
            goto done;
    } else {
        rows = mem_alloc((size_t)row_bytes * MINI(height, 128u));
        if (!rows)
            goto done;
        for (UINT y = 0; y < height;) {
            UINT n = MINI(height - y, 128u);
            for (UINT j = 0; j < n; ++j) {
                if (bottom_up_dib) {
                    memcpy(rows + (size_t)j * row_bytes,
                           bottom_up_dib + (size_t)(height - 1 - y - j) * row_bytes, row_bytes);
                } else {
                    memcpy(rows + (size_t)j * row_bytes,
                           top_down_px + (size_t)(y + j) * px_stride, (size_t)width * 4);
                }
            }
            if (FAILED(IWICBitmapFrameEncode_WritePixels(frame, n, row_bytes, row_bytes * n, rows)))
                goto done;
            y += n;
        }
    }
    if (FAILED(IWICBitmapFrameEncode_Commit(frame)) || FAILED(IWICBitmapEncoder_Commit(encoder)))
        goto done;
    STATSTG stat;
    LARGE_INTEGER zero = {0};
    if (FAILED(IStream_Stat(stream, &stat, STATFLAG_NONAME)) || stat.cbSize.HighPart || !stat.cbSize.LowPart ||
        FAILED(IStream_Seek(stream, zero, STREAM_SEEK_SET, NULL)))
        goto done;
    png = GlobalAlloc(GMEM_MOVEABLE, stat.cbSize.LowPart);
    if (!png)
        goto done;
    void *bytes = GlobalLock(png);
    if (!bytes)
        goto done;
    ULONG read = 0;
    HRESULT hr = IStream_Read(stream, bytes, stat.cbSize.LowPart, &read);
    GlobalUnlock(png);
    ok = SUCCEEDED(hr) && read == stat.cbSize.LowPart;
    if (ok && out_size)
        *out_size = stat.cbSize.LowPart;
done:
    mem_free(rows);
    if (frame) IWICBitmapFrameEncode_Release(frame);
    if (encoder) IWICBitmapEncoder_Release(encoder);
    if (stream) IStream_Release(stream); /* also frees the stream's private HGLOBAL */
    if (factory) IWICImagingFactory_Release(factory);
    if (!ok && png) {
        GlobalFree(png);
        png = NULL;
    }
    return png;
}

HGLOBAL image_clip_png(HGLOBAL dib)
{
    BITMAPINFOHEADER *bh = GlobalLock(dib);
    if (!bh)
        return NULL;
    UINT w = (UINT)bh->biWidth, h = (UINT)bh->biHeight;
    UINT rb = (w * 3u + 3u) & ~3u;
    const uint8_t *pixels = (const uint8_t *)bh + bh->biSize;
    HGLOBAL png = encode_png_rows(w, h, rb, GUID_WICPixelFormat24bppBGR, pixels, NULL, 0, NULL);
    GlobalUnlock(dib);
    return png;
}

void image_flatten_matte(uint32_t *px, int stride, int w, int h, uint32_t matte_rgb)
{
    if (!px || w <= 0 || h <= 0 || stride < w)
        return;
    uint32_t mr = (matte_rgb >> 16) & 255u;
    uint32_t mg = (matte_rgb >> 8) & 255u;
    uint32_t mb = matte_rgb & 255u;
    uint32_t opaque = 0xFF000000u | (matte_rgb & 0xFFFFFFu);
    for (int y = 0; y < h; y++) {
        uint32_t *row = px + (size_t)y * stride;
        for (int x = 0; x < w; x++) {
            uint32_t p = row[x];
            uint32_t a = p >> 24;
            if (a == 255u) {
                row[x] = p | 0xFF000000u;
            } else if (a == 0u) {
                row[x] = opaque;
            } else {
                uint32_t inv = 255u - a;
                uint32_t r = (((p >> 16) & 255u) * a + mr * inv + 127u) / 255u;
                uint32_t g = (((p >> 8) & 255u) * a + mg * inv + 127u) / 255u;
                uint32_t b = ((p & 255u) * a + mb * inv + 127u) / 255u;
                row[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
        }
    }
}

bool image_save_rgba(const WCHAR *path, const uint32_t *px, int stride, int w, int h)
{
    if (!path || !px || w <= 0 || h <= 0 || stride < w)
        return false;
    const WCHAR *dot = wcsrchr(path, L'.');
    if (dot && !lstrcmpiW(dot, L".png")) {
        ULONG bytes = 0;
        HGLOBAL png = encode_png_rows((UINT)w, (UINT)h, (UINT)w * 4u, GUID_WICPixelFormat32bppBGRA,
                                      NULL, px, stride, &bytes);
        if (!png)
            return false;
        void *data = GlobalLock(png);
        bool ok = false;
        if (data && bytes) {
            HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (f != INVALID_HANDLE_VALUE) {
                DWORD wr = 0;
                ok = WriteFile(f, data, bytes, &wr, NULL) && wr == bytes;
                CloseHandle(f);
                if (!ok)
                    DeleteFileW(path);
            }
        }
        if (data)
            GlobalUnlock(png);
        GlobalFree(png);
        return ok;
    }
    uint32_t *tmp = mem_alloc((size_t)w * (size_t)h * 4u);
    if (!tmp)
        return false;
    for (int y = 0; y < h; y++)
        memcpy(tmp + (size_t)y * w, px + (size_t)y * stride, (size_t)w * 4u);
    image_flatten_matte(tmp, w, w, h, 0xFFFFFFu);
    bool ok = image_save(path, tmp, w, w, h);
    mem_free(tmp);
    return ok;
}

static bool open_clipboard_retry(HWND owner)
{
    for (int i = 0; i < 10; i++) {
        if (OpenClipboard(owner))
            return true;
        Sleep(10);
    }
    return false;
}

bool clip_put_image_rgba(HWND owner, const uint32_t *px, int stride, int w, int h)
{
    if (!px || w <= 0 || h <= 0 || stride < w)
        return false;
    HGLOBAL h_png = encode_png_rows((UINT)w, (UINT)h, (UINT)w * 4u, GUID_WICPixelFormat32bppBGRA,
                                    NULL, px, stride, NULL);
    UINT rb = ((UINT)w * 3u + 3u) & ~3u;
    size_t pix_bytes = (size_t)rb * (size_t)h;
    HGLOBAL h_dib = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + pix_bytes);
    if (h_dib) {
        BITMAPINFOHEADER *bh = GlobalLock(h_dib);
        if (!bh) {
            GlobalFree(h_dib);
            h_dib = NULL;
        } else {
            memset(bh, 0, sizeof *bh);
            bh->biSize = sizeof *bh;
            bh->biWidth = w;
            bh->biHeight = h;
            bh->biPlanes = 1;
            bh->biBitCount = 24;
            bh->biSizeImage = (DWORD)pix_bytes;
            uint8_t *dst = (uint8_t *)bh + sizeof *bh;
            int pad_bytes = (int)rb - w * 3;
            for (int y = 0; y < h; y++) {
                const uint32_t *src = px + (size_t)(h - 1 - y) * stride;
                uint8_t *d = dst + (size_t)y * rb;
                for (int x = 0; x < w; x++) {
                    uint32_t p = src[x];
                    uint32_t a = p >> 24;
                    uint32_t inv = 255u - a;
                    *d++ = (uint8_t)((((p & 255u) * a + 255u * inv + 127u) / 255u));
                    *d++ = (uint8_t)(((((p >> 8) & 255u) * a + 255u * inv + 127u) / 255u));
                    *d++ = (uint8_t)(((((p >> 16) & 255u) * a + 255u * inv + 127u) / 255u));
                }
                for (int k = 0; k < pad_bytes; k++)
                    *d++ = 0;
            }
            GlobalUnlock(h_dib);
        }
    }
    UINT fmt_png = h_png ? RegisterClipboardFormatW(L"PNG") : 0;
    bool ok = false;
    if ((h_png && fmt_png) || h_dib) {
        if (open_clipboard_retry(owner)) {
            if (EmptyClipboard()) {
                if (h_png && fmt_png && SetClipboardData(fmt_png, h_png)) {
                    h_png = NULL;
                    ok = true;
                }
                if (h_dib && SetClipboardData(CF_DIB, h_dib)) {
                    h_dib = NULL;
                    ok = true;
                }
            }
            CloseClipboard();
        }
    }
    if (h_dib)
        GlobalFree(h_dib);
    if (h_png)
        GlobalFree(h_png);
    return ok;
}
