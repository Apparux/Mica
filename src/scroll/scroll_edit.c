/* Scrollable annotation window for finished long screenshots.
 * Renders annotations on demand over just the visible slice for display and once
 * over the full canvas on export, without WDA_EXCLUDEFROMCAPTURE so remote desktop sees it. */
#include "scroll/scroll_edit_internal.h"
#include "core/config.h"
#include "ui/font_list.h"
#include "image/image.h"
#include "core/lang.h"
#include "overlay/overlay.h"
#include "overlay/ov_text.h"
#include "resource.h"
#include <dwmapi.h>
#include <windowsx.h>

ScrollEditState SE;

static void anno_clear(SeAnno *a)
{
    mem_free(a->pts);
    mem_free(a->text);
    memset(a, 0, sizeof *a);
}

static void clear_redo(void)
{
    for (int i = SE.nann; i < SE.n_all; i++)
        anno_clear(&SE.ann[i]);
    SE.n_all = SE.nann;
}

static bool push_anno(const SeAnno *src)
{
    clear_redo();
    if (SE.nann >= SE.cap) {
        int ncap = SE.cap ? SE.cap * 2 : 32;
        SeAnno *p = mem_grow(SE.ann, (size_t)ncap * sizeof(SeAnno));
        if (!p)
            return false;
        SE.ann = p;
        SE.cap = ncap;
    }
    SE.ann[SE.nann++] = *src;
    SE.n_all = SE.nann;
    return true;
}

static bool push_pt(SeAnno *a, POINT pt)
{
    if (a->npts && a->pts[a->npts - 1].x == pt.x && a->pts[a->npts - 1].y == pt.y)
        return true;
    if (a->npts >= a->cap) {
        int ncap = a->cap ? a->cap * 2 : SE_PEN_GROW;
        POINT *p = mem_grow(a->pts, (size_t)ncap * sizeof(POINT));
        if (!p)
            return false;
        a->pts = p;
        a->cap = ncap;
    }
    a->pts[a->npts++] = pt;
    return true;
}

static int next_number(void)
{
    int max_n = 0;
    for (int i = 0; i < SE.nann; i++)
        if (SE.ann[i].tool == SE_T_NUMBER && SE.ann[i].num > max_n)
            max_n = SE.ann[i].num;
    return max_n + 1;
}

/* ---- geometry, scrollbars, and zoom ------------------------------------------------------ */

void se_view_metrics(int *vp_w, int *vp_h, int *disp_w, int *disp_h, int *off_x, int *off_y)
{
    RECT rc = {0};
    if (SE.view)
        GetClientRect(SE.view, &rc);
    int vw = MAXI(1, (int)rc.right);
    int vh = MAXI(1, (int)rc.bottom);
    int dw = MAXI(1, (int)lroundf((float)SE.w * SE.zoom));
    int dh = MAXI(1, (int)lroundf((float)SE.h * SE.zoom));
    int max_sx = MAXI(0, dw - vw);
    int max_sy = MAXI(0, dh - vh);
    SE.scroll_x = CLAMPI(SE.scroll_x, 0, max_sx);
    SE.scroll_y = CLAMPI(SE.scroll_y, 0, max_sy);
    if (vp_w) *vp_w = vw;
    if (vp_h) *vp_h = vh;
    if (disp_w) *disp_w = dw;
    if (disp_h) *disp_h = dh;
    if (off_x) *off_x = dw < vw ? (vw - dw) / 2 : -SE.scroll_x;
    if (off_y) *off_y = dh < vh ? (vh - dh) / 2 : -SE.scroll_y;
}

static void sync_scrollbars(void)
{
    if (!SE.view)
        return;
    int vw, vh, dw, dh;
    se_view_metrics(&vw, &vh, &dw, &dh, NULL, NULL);
    SCROLLINFO si = {sizeof si, SIF_RANGE | SIF_PAGE | SIF_POS, 0, 0, 0, 0, 0};
    si.nMax = MAXI(0, dw - 1);
    si.nPage = (UINT)vw;
    si.nPos = SE.scroll_x;
    SetScrollInfo(SE.view, SB_HORZ, &si, TRUE);
    si.nMax = MAXI(0, dh - 1);
    si.nPage = (UINT)vh;
    si.nPos = SE.scroll_y;
    SetScrollInfo(SE.view, SB_VERT, &si, TRUE);
}

static POINT view_to_img(POINT pt)
{
    int ox, oy;
    se_view_metrics(NULL, NULL, NULL, NULL, &ox, &oy);
    int ix = se_floor(((float)pt.x - (float)ox) / SE.zoom);
    int iy = se_floor(((float)pt.y - (float)oy) / SE.zoom);
    return (POINT){CLAMPI(ix, 0, MAXI(0, SE.w - 1)), CLAMPI(iy, 0, MAXI(0, SE.h - 1))};
}

static POINT constrain_pt(int tool, POINT a, POINT b)
{
    if (GetKeyState(VK_SHIFT) >= 0)
        return b;
    int dx = b.x - a.x, dy = b.y - a.y;
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (tool == SE_T_RECT || tool == SE_T_ELLIPSE || tool == SE_T_MOSAIC) {
        int d = MAXI(ax, ay);
        return (POINT){CLAMPI(a.x + (dx < 0 ? -d : d), 0, SE.w - 1), CLAMPI(a.y + (dy < 0 ? -d : d), 0, SE.h - 1)};
    }
    if (tool == SE_T_LINE || tool == SE_T_ARROW) {
        if (ax * 2 < ay)
            return (POINT){a.x, b.y};
        if (ay * 2 < ax)
            return (POINT){b.x, a.y};
        int d = MAXI(ax, ay);
        return (POINT){CLAMPI(a.x + (dx < 0 ? -d : d), 0, SE.w - 1), CLAMPI(a.y + (dy < 0 ? -d : d), 0, SE.h - 1)};
    }
    return b;
}

static bool uses_points(int tool)
{
    return tool == SE_T_PEN || tool == SE_T_MARKER || tool == SE_T_MOSAIC_BRUSH;
}

/* ---- text editor ------------------------------------------------------------------------- */

static void text_commit(void)
{
    if (!SE.te_wnd || SE.te_committing)
        return;
    SE.te_committing = true;
    if (!SE.te_cancel) {
        int len = GetWindowTextLengthW(SE.te_wnd);
        if (len > 0) {
            WCHAR *buf = mem_alloc(((size_t)len + 1) * sizeof(WCHAR));
            if (buf) {
                GetWindowTextW(SE.te_wnd, buf, len + 1);
                bool any = false;
                for (int i = 0; i < len; i++)
                    if (buf[i] > L' ') { any = true; break; }
                if (any) {
                    SeAnno a = {0};
                    a.tool = SE_T_TEXT;
                    a.color = kColors[SE.color_idx];
                    a.size_idx = SE.size_idx;
                    a.a = SE.te_img_pt;
                    a.text = buf;
                    a.ntext = len;
                    if (!push_anno(&a))
                        mem_free(buf);
                } else {
                    mem_free(buf);
                }
            }
        }
    }
    HWND w = SE.te_wnd;
    SE.te_wnd = NULL;
    if (w && IsWindow(w))
        DestroyWindow(w);
    if (SE.te_font) {
        DeleteObject(SE.te_font);
        SE.te_font = NULL;
    }
    SE.te_cancel = false;
    SE.te_committing = false;
    if (SE.hwnd) InvalidateRect(SE.hwnd, NULL, FALSE);
    if (SE.view) InvalidateRect(SE.view, NULL, FALSE);
}

static LRESULT CALLBACK te_subclass_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    WNDPROC orig = SE.te_orig_proc;
    if (m == WM_KEYDOWN) {
        if (wp == VK_ESCAPE) {
            SE.te_cancel = true;
            SetFocus(SE.view);
            return 0;
        }
        if (wp == VK_RETURN && GetKeyState(VK_CONTROL) < 0) {
            SetFocus(SE.view);
            return 0;
        }
    } else if (m == WM_KILLFOCUS) {
        PostMessageW(SE.view, WM_APP + 20, 0, 0);
    }
    return CallWindowProcW(orig, h, m, wp, lp);
}

static void text_begin(POINT view_pt, POINT img_pt)
{
    text_commit();
    int vw, vh;
    se_view_metrics(&vw, &vh, NULL, NULL, NULL, NULL);
    int ew = MAXI(se_px(160), MINI(se_px(320), vw - view_pt.x - 4));
    int fpx = MAXI(10, (int)lroundf((float)kFont[SE.size_idx] * SE.zoom));
    int eh = MAXI(se_px(34), fpx * 2 + 12);
    int ex = CLAMPI(view_pt.x, 2, MAXI(2, vw - ew - 2));
    int ey = CLAMPI(view_pt.y, 2, MAXI(2, vh - eh - 2));
    SE.te_cancel = false;
    SE.te_img_pt = img_pt;
    SE.te_wnd = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOHSCROLL | ES_AUTOVSCROLL | ES_WANTRETURN,
                                ex, ey, ew, eh, SE.view, NULL, GetModuleHandleW(NULL), NULL);
    if (!SE.te_wnd)
        return;
    SE.te_font = CreateFontW(-fpx, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                             annot_font_resolve(SE.anno_font_id));
    SendMessageW(SE.te_wnd, WM_SETFONT, (WPARAM)(SE.te_font ? SE.te_font : GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    SE.te_orig_proc = (WNDPROC)SetWindowLongPtrW(SE.te_wnd, GWLP_WNDPROC, (LONG_PTR)te_subclass_proc);
    SetFocus(SE.te_wnd);
}

/* ---- export & commands ------------------------------------------------------------------- */

static bool export_image(Img *out)
{
    text_commit();
    if (!img_create(out, SE.w, SE.h))
        return false;
    se_render_slice(out, 0, 0, SE.w, SE.h);
    return true;
}

/* The picture goes back to its owner, which takes it; the editor is over. */
static void give_back(Img *out)
{
    void (*done)(Img *) = SE.done;
    SE.done = NULL;
    done(out);
    scroll_edit_close();
}

static void se_command(int id)
{
    if (id >= 0 && id < SE_TOOL_COUNT) {
        text_commit();
        SE.tool = id;
        InvalidateRect(SE.hwnd, NULL, FALSE);
        return;
    }
    if (id >= SE_B_SIZE0 && id <= SE_B_SIZE2) {
        SE.size_idx = id - SE_B_SIZE0;
        InvalidateRect(SE.hwnd, NULL, FALSE);
        return;
    }
    if (id >= SE_B_COLOR0 && id < SE_B_COLOR0 + 8) {
        SE.color_idx = id - SE_B_COLOR0;
        InvalidateRect(SE.hwnd, NULL, FALSE);
        return;
    }
    if (id == SE_B_ZOOM) {
        text_commit();
        SE.zoom = 1.0f;
        sync_scrollbars();
        InvalidateRect(SE.hwnd, NULL, FALSE);
        InvalidateRect(SE.view, NULL, FALSE);
        return;
    }
    if (id == SE_B_UNDO) {
        text_commit();
        if (SE.nann > 0) {
            SE.nann--;
            InvalidateRect(SE.hwnd, NULL, FALSE);
            InvalidateRect(SE.view, NULL, FALSE);
        }
        return;
    }
    if (id == SE_B_REDO) {
        text_commit();
        if (SE.nann < SE.n_all) {
            SE.nann++;
            InvalidateRect(SE.hwnd, NULL, FALSE);
            InvalidateRect(SE.view, NULL, FALSE);
        }
        return;
    }
    if (id == SE_B_CLOSE) {
        if (SE.nann > 0 && !leave_ok(SE.hwnd))
            return;
        scroll_edit_close();
        return;
    }
    if (id == SE_B_PIN || id == SE_B_SAVE || id == SE_B_OK || id == SE_B_COPY) {
        Img out = {0};
        if (!export_image(&out)) {
            MessageBeep(MB_ICONWARNING);
            return;
        }
        RECT wr = {0};
        GetWindowRect(SE.hwnd, &wr);
        POINT at = {(wr.left + wr.right) / 2, (wr.top + wr.bottom) / 2};
        if (SE.given && id != SE_B_SAVE) {
            if (id == SE_B_COPY)
                clip_put_image(SE.daemon, out.px, out.w, out.w, out.h);
            give_back(&out);
            return;
        }
        if (id == SE_B_PIN) {
            Img copy = {0};
            bool ok = img_create(&copy, out.w, out.h);
            if (ok) {
                memcpy(copy.px, out.px, (size_t)out.w * out.h * 4);
                ok = capture_pin(&copy, 0, 0, true);
            }
            if (!ok) {
                img_destroy(&copy);
                img_destroy(&out);
                MessageBeep(MB_ICONWARNING);
                return;
            }
            scroll_edit_close();
            also_save(out.px, out.w, out.h, at.x, at.y);
            img_destroy(&out);
            return;
        }
        if (id == SE_B_SAVE) {
            WCHAR path[MAX_PATH * 2];
            ShowWindow(SE.hwnd, SW_HIDE);
            bool picked = save_dialog(path, COUNTOF(path), at.x, at.y);
            if (!SE.hwnd) {
                img_destroy(&out);
                return;
            }
            if (!picked) {
                img_destroy(&out);
                ShowWindow(SE.hwnd, SW_SHOW);
                SetForegroundWindow(SE.hwnd);
                return;
            }
            if (!(SE.given ? image_save : capture_saved)(path, out.px, out.w, out.w, out.h)) {
                img_destroy(&out);
                ShowWindow(SE.hwnd, SW_SHOW);
                SetForegroundWindow(SE.hwnd);
                MessageBoxW(SE.hwnd, T(OV_SAVE_FAILED), L"Mica", MB_OK | MB_ICONWARNING);
                return;
            }
            if (SE.given) {
                give_back(&out);
                return;
            }
            img_destroy(&out);
            scroll_edit_close();
            return;
        }
        bool ok = capture_copy(SE.daemon, out.px, out.w, out.w, out.h);
        if (!ok) {
            img_destroy(&out);
            MessageBeep(MB_ICONWARNING);
            return;
        }
        scroll_edit_close();
        also_save(out.px, out.w, out.h, at.x, at.y);
        img_destroy(&out);
    }
}

/* ---- viewport interaction ---------------------------------------------------------------- */

static void scroll_by(int dx, int dy)
{
    int vw, vh, dw, dh;
    se_view_metrics(&vw, &vh, &dw, &dh, NULL, NULL);
    int nx = CLAMPI(SE.scroll_x + dx, 0, MAXI(0, dw - vw));
    int ny = CLAMPI(SE.scroll_y + dy, 0, MAXI(0, dh - vh));
    if (nx != SE.scroll_x || ny != SE.scroll_y) {
        text_commit();
        SE.scroll_x = nx;
        SE.scroll_y = ny;
        sync_scrollbars();
        InvalidateRect(SE.view, NULL, FALSE);
    }
}

static void zoom_at(float factor, POINT vp_pt)
{
    text_commit();
    int ox, oy;
    se_view_metrics(NULL, NULL, NULL, NULL, &ox, &oy);
    float img_x = ((float)vp_pt.x - (float)ox) / SE.zoom;
    float img_y = ((float)vp_pt.y - (float)oy) / SE.zoom;
    float nz = CLAMPI(SE.zoom * factor, 0.2f, 4.0f);
    if (se_absf(nz - 1.0f) < 0.03f)
        nz = 1.0f;
    if (se_absf(nz - SE.zoom) < 0.001f)
        return;
    SE.zoom = nz;
    int vw, vh, dw, dh;
    se_view_metrics(&vw, &vh, &dw, &dh, NULL, NULL);
    if (dw > vw)
        SE.scroll_x = CLAMPI((int)lroundf(img_x * nz - (float)vp_pt.x), 0, dw - vw);
    if (dh > vh)
        SE.scroll_y = CLAMPI((int)lroundf(img_y * nz - (float)vp_pt.y), 0, dh - vh);
    sync_scrollbars();
    InvalidateRect(SE.hwnd, NULL, FALSE);
    InvalidateRect(SE.view, NULL, FALSE);
}

static int scroll_bar_cmd(int cur, int page, int max_val, UINT code, HWND sb, int bar)
{
    int step = se_px(40);
    switch (code) {
    case SB_LINEUP: return CLAMPI(cur - step, 0, max_val);
    case SB_LINEDOWN: return CLAMPI(cur + step, 0, max_val);
    case SB_PAGEUP: return CLAMPI(cur - MAXI(step, page - step), 0, max_val);
    case SB_PAGEDOWN: return CLAMPI(cur + MAXI(step, page - step), 0, max_val);
    case SB_TOP: return 0;
    case SB_BOTTOM: return max_val;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: {
        SCROLLINFO si = {sizeof si, SIF_TRACKPOS, 0, 0, 0, 0, 0};
        GetScrollInfo(sb, bar, &si);
        return CLAMPI(si.nTrackPos, 0, max_val);
    }
    default: return cur;
    }
}

static LRESULT CALLBACK view_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        se_paint_view(h);
        return 0;
    case WM_SIZE:
        sync_scrollbars();
        return 0;
    case WM_APP + 20:
        text_commit();
        return 0;
    case WM_VSCROLL: {
        int vw, vh, dw, dh;
        se_view_metrics(&vw, &vh, &dw, &dh, NULL, NULL);
        int ny = scroll_bar_cmd(SE.scroll_y, vh, MAXI(0, dh - vh), LOWORD(wp), h, SB_VERT);
        scroll_by(0, ny - SE.scroll_y);
        return 0;
    }
    case WM_HSCROLL: {
        int vw, vh, dw, dh;
        se_view_metrics(&vw, &vh, &dw, &dh, NULL, NULL);
        int nx = scroll_bar_cmd(SE.scroll_x, vw, MAXI(0, dw - vw), LOWORD(wp), h, SB_HORZ);
        scroll_by(nx - SE.scroll_x, 0);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) {
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(h, &pt);
            zoom_at(delta > 0 ? 1.15f : (1.0f / 1.15f), pt);
        } else {
            int vw, vh, dw, dh, by = -(delta * se_px(80) / WHEEL_DELTA);
            se_view_metrics(&vw, &vh, &dw, &dh, NULL, NULL);
            bool across = (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) || (dh <= vh && dw > vw); /* a wide picture */
            scroll_by(across ? by : 0, across ? 0 : by);
        }
        return 0;
    }
    case WM_MOUSEHWHEEL:
        scroll_by(GET_WHEEL_DELTA_WPARAM(wp) * se_px(80) / WHEEL_DELTA, 0);
        return 0;
    case WM_MBUTTONDOWN:
        SE.panning = true;
        SE.pan_start = (POINT){GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        SE.pan_sx = SE.scroll_x;
        SE.pan_sy = SE.scroll_y;
        SetCapture(h);
        SetCursor(LoadCursorW(NULL, IDC_SIZEALL));
        return 0;
    case WM_MBUTTONUP:
        if (SE.panning) {
            SE.panning = false;
            if (GetCapture() == h) ReleaseCapture();
        }
        return 0;
    case WM_LBUTTONDOWN: {
        SetFocus(h);
        POINT vp = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (SE.space_down) {
            SE.panning = true;
            SE.pan_start = vp;
            SE.pan_sx = SE.scroll_x;
            SE.pan_sy = SE.scroll_y;
            SetCapture(h);
            SetCursor(LoadCursorW(NULL, IDC_SIZEALL));
            return 0;
        }
        POINT ip = view_to_img(vp);
        if (SE.tool == SE_T_TEXT) {
            text_begin(vp, ip);
            return 0;
        }
        text_commit();
        if (SE.tool == SE_T_NUMBER) {
            SeAnno a = {0};
            a.tool = SE_T_NUMBER;
            a.color = kColors[SE.color_idx];
            a.size_idx = SE.size_idx;
            a.a = ip;
            a.num = next_number();
            push_anno(&a);
            InvalidateRect(SE.hwnd, NULL, FALSE);
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        memset(&SE.live, 0, sizeof SE.live);
        SE.live.tool = SE.tool;
        SE.live.color = kColors[SE.color_idx];
        SE.live.size_idx = SE.size_idx;
        SE.live.a = SE.live.b = ip;
        if (uses_points(SE.tool))
            push_pt(&SE.live, ip);
        SE.drawing = true;
        SetCapture(h);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT vp = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (SE.panning) {
            int vw, vh, dw, dh;
            se_view_metrics(&vw, &vh, &dw, &dh, NULL, NULL);
            SE.scroll_x = CLAMPI(SE.pan_sx - (vp.x - SE.pan_start.x), 0, MAXI(0, dw - vw));
            SE.scroll_y = CLAMPI(SE.pan_sy - (vp.y - SE.pan_start.y), 0, MAXI(0, dh - vh));
            sync_scrollbars();
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        if (!SE.drawing)
            return 0;
        POINT ip = view_to_img(vp);
        if (uses_points(SE.live.tool))
            push_pt(&SE.live, ip);
        else
            SE.live.b = constrain_pt(SE.live.tool, SE.live.a, ip);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_LBUTTONUP:
        if (SE.panning) {
            SE.panning = false;
            if (GetCapture() == h) ReleaseCapture();
            return 0;
        }
        if (SE.drawing) {
            POINT ip = view_to_img((POINT){GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            if (uses_points(SE.live.tool))
                push_pt(&SE.live, ip);
            else
                SE.live.b = constrain_pt(SE.live.tool, SE.live.a, ip);
            SE.drawing = false;
            if (GetCapture() == h) ReleaseCapture();
            bool valid = (uses_points(SE.live.tool))
                         ? SE.live.npts >= 1
                         : (SE.live.a.x != SE.live.b.x || SE.live.a.y != SE.live.b.y);
            if (!valid || !push_anno(&SE.live))
                anno_clear(&SE.live);
            else
                memset(&SE.live, 0, sizeof SE.live);
            InvalidateRect(SE.hwnd, NULL, FALSE);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (SE.panning)
            SE.panning = false;
        if (SE.drawing) {
            SE.drawing = false;
            anno_clear(&SE.live);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            SetCursor(LoadCursorW(NULL, SE.panning || SE.space_down ? IDC_SIZEALL
                                        : SE.tool == SE_T_TEXT      ? IDC_IBEAM
                                                                    : IDC_CROSS));
            return TRUE;
        }
        break;
    case WM_KEYDOWN:
    case WM_KEYUP:
        return SendMessageW(SE.hwnd, m, wp, lp);
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* ---- main window procedure & lifecycle --------------------------------------------------- */

static LRESULT CALLBACK se_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        se_paint_header(h);
        return 0;
    case WM_SIZE: {
        se_layout_header();
        if (SE.view)
            SetWindowPos(SE.view, NULL, 0, SE.header_h, LOWORD(lp), MAXI(1, (int)HIWORD(lp) - SE.header_h),
                         SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize.x = se_px(660);
        mm->ptMinTrackSize.y = se_px(380);
        return 0;
    }
    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE: {
        UINT dpi = (m == WM_DPICHANGED) ? HIWORD(wp) : GetDpiForWindow(h);
        if (dpi)
            SE.s = (float)dpi / 96.0f;
        if (!IsZoomed(h) && !IsIconic(h))
            window_fit_work(h, m == WM_DPICHANGED ? (const RECT *)lp : NULL, 0);
        RECT cr;
        GetClientRect(h, &cr);
        se_layout_header();
        if (SE.view) {
            SetWindowPos(SE.view, NULL, 0, SE.header_h, MAXI(1, cr.right), MAXI(1, cr.bottom - SE.header_h),
                         SWP_NOZORDER | SWP_NOACTIVATE);
            sync_scrollbars();
            InvalidateRect(SE.view, NULL, FALSE);
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int at = se_hit_header(pt);
        if (at != SE.hover) {
            SE.hover = at;
            InvalidateRect(h, NULL, FALSE);
        }
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (SE.hover != -1) {
            SE.hover = -1;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        SE.down = se_hit_header(pt);
        if (SE.down >= 0)
            SetCapture(h);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int was = SE.down, at = se_hit_header(pt);
        SE.down = -1;
        if (GetCapture() == h)
            ReleaseCapture();
        if (was >= 0 && was == at)
            se_command(at);
        else
            InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_KEYDOWN: {
        bool ctrl = GetKeyState(VK_CONTROL) < 0;
        bool shift = GetKeyState(VK_SHIFT) < 0;
        if (wp == VK_SPACE) {
            SE.space_down = true;
            return 0;
        }
        if (wp == VK_ESCAPE) {
            if (SE.te_wnd) {
                SE.te_cancel = true;
                SetFocus(SE.view);
            } else {
                se_command(SE_B_CLOSE);
            }
            return 0;
        }
        if (wp == VK_RETURN && !SE.te_wnd) {
            se_command(SE_B_OK);
            return 0;
        }
        if (ctrl && wp == 'Z') {
            se_command(shift ? SE_B_REDO : SE_B_UNDO);
            return 0;
        }
        if (ctrl && wp == 'Y') {
            se_command(SE_B_REDO);
            return 0;
        }
        if (ctrl && wp == 'C' && !SE.te_wnd) {
            se_command(SE_B_COPY);
            return 0;
        }
        if (ctrl && wp == 'S') {
            se_command(SE_B_SAVE);
            return 0;
        }
        if (ctrl && wp == 'T') {
            se_command(SE_B_PIN);
            return 0;
        }
        if (ctrl && wp == '0') {
            se_command(SE_B_ZOOM);
            return 0;
        }
        if (!SE.te_wnd && wp >= '1' && wp <= '9') {
            se_command((int)(wp - '1'));
            return 0;
        }
        return 0;
    }
    case WM_KEYUP:
        if (wp == VK_SPACE) {
            SE.space_down = false;
            return 0;
        }
        return 0;
    case WM_CLOSE:
        se_command(SE_B_CLOSE);
        return 0;
    case WM_DESTROY: {
        bool notify = !SE.closing;
        SE.closing = true;
        text_commit();
        for (int i = 0; i < SE.n_all; i++)
            anno_clear(&SE.ann[i]);
        mem_free(SE.ann);
        anno_clear(&SE.live);
        if (SE.orig)
            VirtualFree(SE.orig, 0, MEM_RELEASE);
        img_destroy(&SE.slice);
        img_destroy(&SE.vp_buf);
        img_destroy(&SE.hdr_buf);
        ov_text_free();
        if (SE.ui_font)
            DeleteObject(SE.ui_font);
        if (SE.mono_font)
            DeleteObject(SE.mono_font);
        if (SE.icon_big)
            DestroyIcon(SE.icon_big);
        if (SE.icon_small)
            DestroyIcon(SE.icon_small);
        bool given = SE.given;
        void (*done)(Img *) = SE.done;
        memset(&SE, 0, sizeof SE);
        (void)notify;
        if (!given)
            capture_note(END_LONG_DONE, NULL, true);
        else if (done)
            done(NULL);
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

bool scroll_edit_active(void) { return SE.hwnd != NULL; }

void scroll_edit_close(void)
{
    if (SE.hwnd)
        DestroyWindow(SE.hwnd);
}

bool scroll_edit_open(uint32_t *canvas, int w, int h, POINT center, HWND daemon, void (*done)(Img *img))
{
    if (!canvas || w <= 0 || h <= 0)
        return false;
    scroll_edit_close();

    HINSTANCE inst = GetModuleHandleW(NULL);
    HICON icon_big = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                       GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
    HICON icon_small = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                         GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = se_proc;
    wc.hInstance = inst;
    wc.hIcon = icon_big;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = SE_CLASS;
    RegisterClassW(&wc);

    WNDCLASSW vwc = {0};
    vwc.lpfnWndProc = view_proc;
    vwc.hInstance = inst;
    vwc.hCursor = LoadCursorW(NULL, IDC_CROSS);
    vwc.lpszClassName = SE_VIEW_CLASS;
    RegisterClassW(&vwc);

    memset(&SE, 0, sizeof SE);
    {
        Config cfg;
        config_load(&cfg);
        SE.anno_font_id = annot_font_intern(cfg.anno.text_font);
    }
    SE.icon_big = icon_big;
    SE.icon_small = icon_small;
    SE.orig = canvas;
    SE.w = w;
    SE.h = h;
    SE.daemon = daemon;
    SE.given = done != NULL;
    SE.s = dpi_scale_at(center);
    SE.zoom = 1.0f;
    SE.tool = SE_T_RECT;
    SE.color_idx = 0;
    SE.size_idx = 1;
    SE.hover = SE.down = -1;

    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST), &mi);
    RECT work = mi.rcWork;
    int ww = work.right - work.left, wh = work.bottom - work.top;
    int hdr = se_px(84);
    int win_w = CLAMPI(w + se_px(56), se_px(680), ww * 88 / 100);
    int win_h = CLAMPI(h + hdr + se_px(64), se_px(480), wh * 90 / 100);
    int x = CLAMPI(center.x - win_w / 2, work.left, MAXI(work.left, work.right - win_w));
    int y = CLAMPI(center.y - win_h / 2, work.top, MAXI(work.top, work.bottom - win_h));

    SE.hwnd = CreateWindowExW(0, SE_CLASS, done ? T(PIN_EDIT_TITLE) : T(LONG_EDIT_TITLE),
                              WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, win_w, win_h, NULL, NULL, inst, NULL);
    if (!SE.hwnd) {
        if (icon_big) DestroyIcon(icon_big);
        if (icon_small) DestroyIcon(icon_small);
        SE.orig = NULL;
        memset(&SE, 0, sizeof SE);
        return false;
    }
    if (icon_big)
        SendMessageW(SE.hwnd, WM_SETICON, ICON_BIG, (LPARAM)icon_big);
    if (icon_small)
        SendMessageW(SE.hwnd, WM_SETICON, ICON_SMALL, (LPARAM)icon_small);
    BOOL dark = se_is_dark_pal();
    DwmSetWindowAttribute(SE.hwnd, 20, &dark, sizeof dark);
    COLORREF caption = se_cref(se_theme().rail);
    DwmSetWindowAttribute(SE.hwnd, 35, &caption, sizeof caption);

    RECT cr = {0};
    GetClientRect(SE.hwnd, &cr);
    se_layout_header();
    SE.view = CreateWindowExW(0, SE_VIEW_CLASS, NULL, WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL,
                              0, SE.header_h, cr.right, MAXI(1, (int)cr.bottom - SE.header_h),
                              SE.hwnd, NULL, inst, NULL);
    if (!SE.view) {
        SE.orig = NULL;
        DestroyWindow(SE.hwnd);
        return false;
    }
    SE.done = done;
    sync_scrollbars();
    ShowWindow(SE.hwnd, SW_SHOW);
    SetForegroundWindow(SE.hwnd);
    SetFocus(SE.view);
    LOGF("scroll", "edit open w=%d h=%d win=(%d,%d,%d,%d)", w, h, x, y, win_w, win_h);
    return true;
}
