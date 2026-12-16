/* Exercise the production WIC writer with deterministic pixels, without capture. */
#include "record/rec_encode.c"

enum { W = 80, H = 60 };
static const WCHAR path[] = L"build\\rec-gif-check\\delta.gif";
static uint32_t canvas[H][W], expected[H][W];
static BYTE indices[W * H];
static int failures;

static void check(bool ok, const char *what)
{
    if (ok)
        return;
    char buf[180];
    DWORD written;
    int len = wsprintfA(buf, "FAIL: %s\r\n", what);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), buf, len, &written, NULL);
    ++failures;
}

static void paint(int scene)
{
    memset(expected, 0, sizeof expected);
    expected[0][0] = 0x00ff00;
    expected[0][1] = 0xffffff;
    if (scene == 1) {
        expected[10][20] = expected[13][27] = 0x00ff00;
    } else if (scene == 2) {
        expected[10][21] = 0xff0000;
    } else if (scene == 4) {
        expected[H - 1][W - 1] = 0xffffff;
    } else if (scene == 5) {
        for (int y = 20; y < H; ++y)
            for (int x = 11; x < W; ++x)
                if ((x + y) & 1)
                    expected[y][x] = (x << 16) | (y << 8) | 255;
    }
}

static HRESULT encode(void)
{
    Rec r = {0};
    r.co_create = CoCreateInstance;
    r.out_w = W;
    r.out_h = H;
    r.fps = 15;
    r.work_bgra = mem_alloc(sizeof expected);
    if (!r.work_bgra)
        return E_OUTOFMEMORY;
    HRESULT hr = rec_gif_open(&r, path);
    static const int ticks[] = {0, 1, 2, 4, 5, 8, 9, 10, 9840};
    static const int scenes[] = {0, 0, 1, 2, 3, 4, 5, 5, 5};
    for (int i = 0; i < (int)COUNTOF(ticks) && SUCCEEDED(hr); ++i) {
        paint(scenes[i]);
        memcpy(r.work_bgra, expected, sizeof expected);
        r.work_bgra[0] |= (uint32_t)i << 24; /* BGRX padding is not visible. */
        hr = rec_gif_write_frame(&r, ticks[i]);
    }
    if (r.gif) {
        HRESULT close_hr = rec_gif_close(&r);
        if (SUCCEEDED(hr))
            hr = close_hr;
    }
    mem_free(r.work_bgra);
    return hr;
}

static int field(IWICMetadataQueryReader *reader, const WCHAR *key)
{
    PROPVARIANT v = {0};
    if (FAILED(IWICMetadataQueryReader_GetMetadataByName(reader, key, &v)))
        return -1;
    if (v.vt == VT_BOOL) return v.boolVal != 0;
    if (v.vt == VT_UI1) return v.bVal;
    if (v.vt == VT_UI2) return v.uiVal;
    return -1;
}

static HRESULT verify_frame(IWICBitmapFrameDecode *frame, IWICPalette *pal, UINT index)
{
    static const int delays[] = {13, 14, 6, 20, 7, 65535, 12};
    IWICMetadataQueryReader *reader = NULL;
    HRESULT hr = IWICBitmapFrameDecode_GetMetadataQueryReader(frame, &reader);
    if (FAILED(hr))
        return hr;
    int left = field(reader, L"/imgdesc/Left"), top = field(reader, L"/imgdesc/Top");
    int transparent = field(reader, L"/grctlext/TransparencyFlag") == 1
                    ? field(reader, L"/grctlext/TransparentColorIndex") : -1;
    check(field(reader, L"/grctlext/Disposal") == 1, "keep canvas between frames");
    check(field(reader, L"/grctlext/Delay") == delays[index], "tick rounding, skipped ticks and long holds");
    if (index == 1)
        check(field(reader, L"/imgdesc/LocalColorTableFlag") == 0, "reuse the global table");
    IWICMetadataQueryReader_Release(reader);

    UINT w, h, count;
    WICColor colors[256];
    hr = IWICBitmapFrameDecode_GetSize(frame, &w, &h);
    if (FAILED(hr) || left < 0 || top < 0 || left + w > W || top + h > H)
        return E_FAIL;
    if (!index)
        check(w == W && h == H && transparent < 0, "opaque full first frame");
    if (index == 1)
        check(w == 8 && h == 4 && transparent >= 0, "sparse subrectangle with transparent holes");
    if (index == 3 || index == 4)
        check(w == 1 && h == 1 && transparent < 0, "single pixel erase and bottom-right update");
    hr = IWICBitmapFrameDecode_CopyPalette(frame, pal);
    if (SUCCEEDED(hr)) hr = IWICPalette_GetColors(pal, 256, colors, &count);
    if (SUCCEEDED(hr)) hr = IWICBitmapFrameDecode_CopyPixels(frame, NULL, w, w * h, indices);
    if (FAILED(hr))
        return hr;
    for (UINT y = 0; y < h; ++y) {
        for (UINT x = 0; x < w; ++x) {
            BYTE c = indices[y * w + x];
            if (c >= count)
                return E_FAIL;
            if (c != transparent)
                canvas[top + y][left + x] = colors[c] & 0xffffff;
        }
    }
    if (index < 5) {
        paint(index);
        check(!memcmp(canvas, expected, sizeof canvas), "composited RGB after palette changes and erasure");
    } else {
        /* Quantization can shift black slightly. The hole must stay exactly black. */
        check(transparent >= 0 && (canvas[20][11] & 255) > 200 && !canvas[20][12] &&
              !(canvas[H - 1][W - 1] & 0xe0e0e0),
              "quantized crop preserves holes and erases old pixels");
    }
    return S_OK;
}

static HRESULT decode(void)
{
    IWICImagingFactory *wic = NULL;
    IWICBitmapDecoder *dec = NULL;
    IWICPalette *pal = NULL;
    HRESULT hr = CoCreateInstance(&k_clsid_wic, NULL, CLSCTX_INPROC_SERVER, &k_iid_wic, (void **)&wic);
    if (SUCCEEDED(hr)) hr = IWICImagingFactory_CreatePalette(wic, &pal);
    if (SUCCEEDED(hr))
        hr = IWICImagingFactory_CreateDecoderFromFilename(wic, path, NULL, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &dec);
    UINT count = 0;
    if (SUCCEEDED(hr)) hr = IWICBitmapDecoder_GetFrameCount(dec, &count);
    check(count == 7, "duplicate frames merged, last delay split without overflow");
    for (UINT i = 0; i < count && i < 7 && SUCCEEDED(hr); ++i) {
        IWICBitmapFrameDecode *frame = NULL;
        hr = IWICBitmapDecoder_GetFrame(dec, i, &frame);
        if (SUCCEEDED(hr)) hr = verify_frame(frame, pal, i);
        if (frame) IWICBitmapFrameDecode_Release(frame);
    }
    if (dec) IWICBitmapDecoder_Release(dec);
    if (pal) IWICPalette_Release(pal);
    if (wic) IWICImagingFactory_Release(wic);
    return hr;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show)
{
    if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED)))
        return 1;
    HRESULT hr = encode();
    check(SUCCEEDED(hr), "write GIF");
    if (SUCCEEDED(hr)) check(SUCCEEDED(decode()), "decode GIF");
    CoUninitialize();
    return failures ? 1 : 0;
}
