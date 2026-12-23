/* Desktop frame capture (DXGI Desktop Duplication + GDI fallback)
 * and software cursor / click-ripple compositing. */
#include "record/rec_av_internal.h"
#include "shared/draw/draw.h"

static const GUID k_iid_factory1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
static const GUID k_iid_output1 = {0x00cddea8, 0x939b, 0x4b83, {0xa3, 0x40, 0xa6, 0x85, 0x22, 0x66, 0x66, 0xcc}};
static const GUID k_iid_texture2d = {0x6f15aaf2, 0xd208, 0x4e89, {0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c}};

/* ---- cursor & click ripple ------------------------------------------------------ */

void rec_cursor_free(RecCursor *c)
{
    mem_free(c->px);
    mem_free(c->alpha);
    c->px = NULL;
    c->alpha = NULL;
    c->w = c->h = 0;
    c->visible = false;
}

static void rec_cursor_load(Rec *r, HCURSOR hcur)
{
    RecCursor *c = &r->cur;
    rec_cursor_free(c);
    c->handle = hcur;
    ICONINFO ii;
    if (!GetIconInfo(hcur, &ii))
        return;
    BITMAP bm = {0};
    int w = 0, h = 0;
    bool ok = false;
    if (ii.hbmColor && GetObjectW(ii.hbmColor, sizeof bm, &bm)) {
        w = bm.bmWidth;
        h = bm.bmHeight;
        if (w > 0 && h > 0 && w <= 256 && h <= 256) {
            uint32_t *px = mem_alloc((size_t)w * (size_t)h * 4);
            uint8_t *a = mem_alloc((size_t)w * (size_t)h);
            if (px && a) {
                BITMAPINFO bi = {0};
                bi.bmiHeader.biSize = sizeof bi.bmiHeader;
                bi.bmiHeader.biWidth = w;
                bi.bmiHeader.biHeight = -h;
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                HDC dc = GetDC(NULL);
                int got = dc && GetDIBits(dc, ii.hbmColor, 0, h, px, &bi, DIB_RGB_COLORS);
                if (dc)
                    ReleaseDC(NULL, dc);
                if (got) {
                    bool any = false;
                    for (int i = 0; i < w * h; i++) {
                        a[i] = (uint8_t)(px[i] >> 24);
                        any |= a[i] != 0;
                    }
                    if (!any && ii.hbmMask) {
                        BITMAP mb = {0};
                        if (GetObjectW(ii.hbmMask, sizeof mb, &mb) && mb.bmWidth == w && mb.bmHeight >= h * 2) {
                            int stride = ((w + 31) / 32) * 4;
                            uint8_t *bits = mem_alloc((size_t)stride * (size_t)h * 2);
                            if (bits) {
                                BITMAPINFO mi = {0};
                                mi.bmiHeader.biSize = sizeof mi.bmiHeader;
                                mi.bmiHeader.biWidth = w;
                                mi.bmiHeader.biHeight = -2 * h;
                                mi.bmiHeader.biPlanes = 1;
                                mi.bmiHeader.biBitCount = 1;
                                mi.bmiHeader.biCompression = BI_RGB;
                                HDC dc2 = GetDC(NULL);
                                int got2 = dc2 && GetDIBits(dc2, ii.hbmMask, 0, 2 * h, bits, &mi, DIB_RGB_COLORS);
                                if (dc2)
                                    ReleaseDC(NULL, dc2);
                                if (got2)
                                    for (int j = 0; j < h; j++)
                                        for (int i = 0; i < w; i++) {
                                            int byte = i >> 3, bit = 7 - (i & 7);
                                            int and_bit = (bits[j * stride + byte] >> bit) & 1;
                                            int xor_bit = (bits[(h + j) * stride + byte] >> bit) & 1;
                                            int k = j * w + i;
                                            if (and_bit) {
                                                a[k] = 0;
                                            } else {
                                                px[k] = xor_bit ? 0x00FFFFFF : 0;
                                                a[k] = 255;
                                            }
                                        }
                                mem_free(bits);
                            }
                        }
                    }
                    c->px = px;
                    c->alpha = a;
                    c->w = w;
                    c->h = h;
                    ok = true;
                }
            }
            if (!ok) {
                mem_free(px);
                mem_free(a);
            }
        }
    }
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    if (!ok)
        return;

    int ow = w, oh = h;
    UINT dpi = (UINT)(96.f * r->scale + 0.5f);
    int tw = GetSystemMetricsForDpi(SM_CXCURSOR, dpi);
    if (tw < 8 || tw > 256)
        tw = ow;
    int th = MAXI(1, oh * tw / ow);
    if (tw != ow || th != oh) {
        uint32_t *np = mem_alloc((size_t)tw * (size_t)th * 4);
        uint8_t *na = mem_alloc((size_t)tw * (size_t)th);
        if (np && na) {
            for (int j = 0; j < th; j++)
                for (int i = 0; i < tw; i++) {
                    int sx = i * ow / tw, sy = j * oh / th;
                    np[j * tw + i] = c->px[sy * ow + sx];
                    na[j * tw + i] = c->alpha[sy * ow + sx];
                }
            mem_free(c->px);
            mem_free(c->alpha);
            c->px = np;
            c->alpha = na;
            c->w = tw;
            c->h = th;
        } else {
            mem_free(np);
            mem_free(na);
        }
    }
    c->hot_x = (int)((int64_t)ii.xHotspot * c->w / ow);
    c->hot_y = (int)((int64_t)ii.yHotspot * c->h / oh);
}

static void rec_ripple_spawn(Rec *r, int sx, int sy, bool right, double now)
{
    int slot = 0;
    double oldest = 1e30;
    for (int i = 0; i < REC_MAX_RIPPLE; i++) {
        if (!r->rip[i].active) {
            slot = i;
            break;
        }
        if (r->rip[i].t0 < oldest) {
            oldest = r->rip[i].t0;
            slot = i;
        }
    }
    r->rip[slot].active = true;
    r->rip[slot].right = right;
    r->rip[slot].x = sx - r->mon_x - r->src_x;
    r->rip[slot].y = sy - r->mon_y - r->src_y;
    r->rip[slot].t0 = now;
}

void rec_ripple_poll_and_draw(Rec *r, bool enabled, double now)
{
    bool dl = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    bool dr = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    if (enabled && ((dl && !r->btn_l) || (dr && !r->btn_r))) {
        POINT pt;
        if (GetCursorPos(&pt)) {
            if (dl && !r->btn_l)
                rec_ripple_spawn(r, pt.x, pt.y, false, now);
            if (dr && !r->btn_r)
                rec_ripple_spawn(r, pt.x, pt.y, true, now);
        }
    }
    r->btn_l = dl;
    r->btn_r = dr;

    Surf s = {r->work_bgra, r->out_w, 0, 0, {0, 0, r->out_w, r->out_h}};
    for (int i = 0; i < REC_MAX_RIPPLE; i++) {
        RecRipple *rp = &r->rip[i];
        if (!rp->active)
            continue;
        double age = now - rp->t0;
        if (age < 0.0 || age >= 360.0) {
            rp->active = false;
            continue;
        }
        float t = (float)(age / 360.0);
        float ease = 1.f - (1.f - t) * (1.f - t);
        float rad = (6.f + 22.f * ease) * r->scale;
        int alpha = CLAMPI((int)((1.f - t) * 225.f), 0, 255);
        uint32_t col = rp->right ? 0xFF8C24u : 0x1A8CFFu;
        d_disc(&s, (float)rp->x + 0.5f, (float)rp->y + 0.5f, rad, col, alpha / 4);
        d_ellipse(&s, (float)rp->x + 0.5f, (float)rp->y + 0.5f, rad, rad, 2.2f * r->scale, col, alpha);
    }
}

void rec_cursor_composite(Rec *r)
{
    RecCursor *c = &r->cur;
    CURSORINFO ci = {sizeof ci};
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING)) {
        c->visible = false;
        return;
    }
    if (ci.hCursor != c->handle)
        rec_cursor_load(r, ci.hCursor);
    if (!c->px)
        return;
    c->visible = true;
    c->x = (int)ci.ptScreenPos.x - r->mon_x - r->src_x - c->hot_x;
    c->y = (int)ci.ptScreenPos.y - r->mon_y - r->src_y - c->hot_y;
    for (int j = 0; j < c->h; j++) {
        int y = c->y + j;
        if (y < 0 || y >= r->out_h)
            continue;
        uint32_t *row = r->work_bgra + (size_t)y * (size_t)r->out_w;
        for (int i = 0; i < c->w; i++) {
            int x = c->x + i;
            if (x < 0 || x >= r->out_w)
                continue;
            uint8_t a = c->alpha[j * c->w + i];
            if (!a)
                continue;
            uint32_t fg = c->px[j * c->w + i], bg = row[x];
            if (a == 255) {
                row[x] = (fg & 0xFFFFFFu) | 0xFF000000u;
            } else {
                int nb = 255 - a;
                int rr = (((fg >> 16) & 255) * a + ((bg >> 16) & 255) * nb + 127) / 255;
                int gg = (((fg >> 8) & 255) * a + ((bg >> 8) & 255) * nb + 127) / 255;
                int bb = ((fg & 255) * a + (bg & 255) * nb + 127) / 255;
                row[x] = 0xFF000000u | ((uint32_t)rr << 16) | ((uint32_t)gg << 8) | (uint32_t)bb;
            }
        }
    }
}

/* ---- DXGI & GDI capture --------------------------------------------------------- */

static bool rect_inside(const RECT *r, int x, int y)
{
    return x >= r->left && x < r->right && y >= r->top && y < r->bottom;
}

static HRESULT rec_open_output(Rec *r, HMONITOR mon, RECT region)
{
    if (!r->create_factory || !r->create_device)
        return E_NOINTERFACE;
    IDXGIFactory1 *factory = NULL;
    HRESULT hr = r->create_factory(&k_iid_factory1, (void **)&factory);
    if (FAILED(hr))
        return hr;
    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    bool found = false;
    for (UINT ai = 0; !found; ai++) {
        IDXGIAdapter1 *ad = NULL;
        hr = IDXGIFactory1_EnumAdapters1(factory, ai, &ad);
        if (FAILED(hr))
            break;
        ID3D11Device *dev = NULL;
        ID3D11DeviceContext *ctx = NULL;
        hr = r->create_device((IDXGIAdapter *)ad, D3D_DRIVER_TYPE_UNKNOWN, NULL,
                              D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 3, D3D11_SDK_VERSION, &dev, NULL, &ctx);
        if (FAILED(hr)) {
            IDXGIAdapter1_Release(ad);
            continue;
        }
        for (UINT oi = 0; !found; oi++) {
            IDXGIOutput *out = NULL;
            hr = IDXGIAdapter1_EnumOutputs(ad, oi, &out);
            if (FAILED(hr))
                break;
            DXGI_OUTPUT_DESC d;
            if (SUCCEEDED(IDXGIOutput_GetDesc(out, &d)) && d.AttachedToDesktop &&
                (d.Monitor == mon || rect_inside(&d.DesktopCoordinates, region.left, region.top))) {
                IDXGIOutput1 *out1 = NULL;
                if (SUCCEEDED(IDXGIOutput_QueryInterface(out, &k_iid_output1, (void **)&out1))) {
                    IDXGIOutputDuplication *dupl = NULL;
                    hr = IDXGIOutput1_DuplicateOutput(out1, (IUnknown *)dev, &dupl);
                    IDXGIOutput1_Release(out1);
                    if (SUCCEEDED(hr)) {
                        DXGI_OUTDUPL_DESC dd = {0};
                        IDXGIOutputDuplication_GetDesc(dupl, &dd);
                        if (dd.ModeDesc.Format != DXGI_FORMAT_B8G8R8A8_UNORM) {
                            IDXGIOutputDuplication_Release(dupl);
                            IDXGIOutput_Release(out);
                            continue;
                        }
                        int tw = d.DesktopCoordinates.right - d.DesktopCoordinates.left;
                        int th = d.DesktopCoordinates.bottom - d.DesktopCoordinates.top;
                        int x0 = CLAMPI(region.left - d.DesktopCoordinates.left, 0, tw);
                        int y0 = CLAMPI(region.top - d.DesktopCoordinates.top, 0, th);
                        int x1 = CLAMPI(region.right - d.DesktopCoordinates.left, 0, tw);
                        int y1 = CLAMPI(region.bottom - d.DesktopCoordinates.top, 0, th);
                        int ow = (x1 - x0) & ~1, oh = (y1 - y0) & ~1;
                        if (ow >= 2 && oh >= 2) {
                            r->dev = dev;
                            r->ctx = ctx;
                            r->dupl = dupl;
                            r->tex_w = tw;
                            r->tex_h = th;
                            r->mon_x = d.DesktopCoordinates.left;
                            r->mon_y = d.DesktopCoordinates.top;
                            r->src_x = x0;
                            r->src_y = y0;
                            r->out_w = ow;
                            r->out_h = oh;
                            found = true;
                        } else {
                            IDXGIOutputDuplication_Release(dupl);
                        }
                    }
                }
            }
            IDXGIOutput_Release(out);
        }
        IDXGIAdapter1_Release(ad);
        if (!found) {
            ID3D11DeviceContext_Release(ctx);
            ID3D11Device_Release(dev);
        }
    }
    IDXGIFactory1_Release(factory);
    return found ? S_OK : E_FAIL;
}

static HRESULT rec_open_gdi(Rec *r, HMONITOR mon, RECT region)
{
    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(mon, &mi))
        return E_FAIL;
    RECT selected;
    if (!IntersectRect(&selected, &region, &mi.rcMonitor))
        return E_INVALIDARG;
    int w = (selected.right - selected.left) & ~1;
    int h = (selected.bottom - selected.top) & ~1;
    if (w < 2 || h < 2)
        return E_INVALIDARG;
    if (!img_create(&r->gdi, w, h))
        return E_OUTOFMEMORY;
    r->gdi_mode = true;
    r->out_w = w;
    r->out_h = h;
    r->mon_x = mi.rcMonitor.left;
    r->mon_y = mi.rcMonitor.top;
    r->src_x = selected.left - r->mon_x;
    r->src_y = selected.top - r->mon_y;
    r->region = (RECT){selected.left, selected.top, selected.left + w, selected.top + h};
    return S_OK;
}

static HRESULT rec_grab_gdi(Rec *r, bool *got)
{
    *got = false;
    HDC dc = GetDC(NULL);
    if (!dc) {
        rec_log(L"GDI GetDC", E_FAIL);
        return E_FAIL;
    }
    bool ok = BitBlt(r->gdi.dc, 0, 0, r->out_w, r->out_h, dc,
                     r->region.left, r->region.top, SRCCOPY) != FALSE;
    if (!ok) {
        DWORD err = GetLastError();
        rec_log(L"GDI BitBlt", err ? HRESULT_FROM_WIN32(err) : E_FAIL);
    }
    ReleaseDC(NULL, dc);
    if (!ok || !GdiFlush())
        return E_FAIL;
    /* Keep the desktop separate: both encoders use the existing optional cursor/ripple compositor. */
    memcpy(r->clean_bgra, r->gdi.px, (size_t)r->out_w * (size_t)r->out_h * 4);
    *got = true;
    return S_OK;
}

void rec_release_display(Rec *r)
{
    if (r->dupl) { IDXGIOutputDuplication_Release(r->dupl); r->dupl = NULL; }
    if (r->staging) { ID3D11Texture2D_Release(r->staging); r->staging = NULL; }
    if (r->ctx) { ID3D11DeviceContext_Release(r->ctx); r->ctx = NULL; }
    if (r->dev) { ID3D11Device_Release(r->dev); r->dev = NULL; }
}

static HRESULT rec_open_staging(Rec *r)
{
    D3D11_TEXTURE2D_DESC d = {0};
    d.Width = (UINT)r->tex_w;
    d.Height = (UINT)r->tex_h;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    return ID3D11Device_CreateTexture2D(r->dev, &d, NULL, &r->staging);
}

HRESULT rec_open_capture(Rec *r)
{
    HRESULT hr = rec_open_output(r, r->mon, r->region);
    if (SUCCEEDED(hr))
        hr = rec_open_staging(r);
    if (FAILED(hr)) {
        rec_log(L"DXGI unavailable, trying GDI", hr);
        rec_release_display(r);
        hr = rec_open_gdi(r, r->mon, r->region);
    }
    return hr;
}

HRESULT rec_reopen(Rec *r, bool gdi_only)
{
    int w = r->out_w, h = r->out_h;
    rec_release_display(r);
    HRESULT hr = gdi_only ? rec_open_gdi(r, r->mon, r->region) : rec_open_capture(r);
    if (SUCCEEDED(hr) && (r->out_w != w || r->out_h != h))
        hr = E_ABORT;
    r->out_w = w;
    r->out_h = h;
    if (FAILED(hr))
        rec_release_display(r);
    return hr;
}

/* Copies only the cropped desktop rect into clean_bgra when a new desktop image arrived. */
HRESULT rec_grab(Rec *r, UINT timeout, bool *got)
{
    if (r->gdi_mode)
        return rec_grab_gdi(r, got);
    *got = false;
    DXGI_OUTDUPL_FRAME_INFO fi = {0};
    IDXGIResource *res = NULL;
    HRESULT hr = IDXGIOutputDuplication_AcquireNextFrame(r->dupl, timeout, &fi, &res);
    if (hr == DXGI_ERROR_WAIT_TIMEOUT)
        return S_FALSE;
    if (FAILED(hr))
        return hr;
    ID3D11Texture2D *tex = NULL;
    bool copied = false;
    if (res && fi.LastPresentTime.QuadPart != 0 &&
        SUCCEEDED(IDXGIResource_QueryInterface(res, &k_iid_texture2d, (void **)&tex))) {
        ID3D11DeviceContext_CopyResource(r->ctx, (ID3D11Resource *)r->staging, (ID3D11Resource *)tex);
        ID3D11Texture2D_Release(tex);
        copied = true;
    }
    if (res)
        IDXGIResource_Release(res);
    IDXGIOutputDuplication_ReleaseFrame(r->dupl);
    if (!copied)
        return S_FALSE;

    D3D11_MAPPED_SUBRESOURCE map;
    hr = ID3D11DeviceContext_Map(r->ctx, (ID3D11Resource *)r->staging, 0, D3D11_MAP_READ, 0, &map);
    if (FAILED(hr))
        return hr;
    const uint8_t *src = (const uint8_t *)map.pData;
    const size_t row_bytes = (size_t)r->out_w * 4;
    for (int j = 0; j < r->out_h; j++) {
        const uint32_t *srow = (const uint32_t *)(src + (size_t)(r->src_y + j) * (size_t)map.RowPitch) + r->src_x;
        memcpy(r->clean_bgra + (size_t)j * (size_t)r->out_w, srow, row_bytes);
    }
    ID3D11DeviceContext_Unmap(r->ctx, (ID3D11Resource *)r->staging, 0);
    *got = true;
    return S_OK;
}

/* A duplication session may only deliver pointer updates on a static desktop.
 * Give DXGI one first-frame timeout, then use GDI for the rest of this recording. */
HRESULT rec_grab_first(Rec *r, bool *got)
{
    double deadline = now_ms() + 100.0;
    UINT wait = 100;
    for (;;) {
        HRESULT hr = rec_grab(r, wait, got);
        if (hr != S_FALSE)
            return hr;
        double left = deadline - now_ms();
        if (left < 1.0)
            break;
        wait = (UINT)left;
    }
    rec_log(L"DXGI no first frame, trying GDI", S_FALSE);
    HRESULT hr = rec_reopen(r, true);
    return FAILED(hr) ? hr : rec_grab_gdi(r, got);
}
