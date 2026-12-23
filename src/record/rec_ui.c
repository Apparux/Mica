/* Recording UI rendering & auxiliary windows:
 *   SDF/ULW layered helpers, hover tooltip, hollow capture border,
 *   3-2-1 countdown badge, and Ready/Live control bar layout & painting. */
#include "record/rec_internal.h"
#include "shared/draw/draw.h"
#include "ui/ui_chrome.h"
#include "core/lang.h"
#include <dwmapi.h>
#include <math.h>
#include <windowsx.h>

int rec_px(float v) { return (int)lroundf(v * g_rec.s); }

static void format_bytes_short(uint64_t b, WCHAR *out)
{
    if (b < 1024)
        wsprintfW(out, L"%u B", (unsigned)b);
    else if (b < 1024 * 1024)
        wsprintfW(out, L"%u KB", (unsigned)((b + 512) / 1024));
    else {
        unsigned mb10 = (unsigned)((b * 10 + 524288) / 1048576);
        wsprintfW(out, L"%u.%u MB", mb10 / 10, mb10 % 10);
    }
}

/* ---- hover tooltip -------------------------------------------------------------- */

LRESULT CALLBACK rec_tip_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        bool dark_tip = (ui_pal == kPalDark) || (g_rec.state != ST_READY);
        uint32_t bg = dark_tip ? 0x0F172Au : 0xFFFFFFu;
        uint32_t ed = dark_tip ? 0x334155u : 0xCBD5E1u;
        uint32_t fg = dark_tip ? 0xF8FAFCu : 0x0F172Au;
        HBRUSH br = CreateSolidBrush(RGB(bg >> 16, bg >> 8 & 255, bg & 255));
        FillRect(dc, &rc, br);
        DeleteObject(br);
        HBRUSH ebr = CreateSolidBrush(RGB(ed >> 16, ed >> 8 & 255, ed & 255));
        FrameRect(dc, &rc, ebr);
        DeleteObject(ebr);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(fg >> 16, fg >> 8 & 255, fg & 255));
        HGDIOBJ old = SelectObject(dc, g_rec.font_ui);
        DrawTextW(dc, g_rec.tip_text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void rec_tip_hide(void)
{
    if (g_rec.tip)
        ShowWindow(g_rec.tip, SW_HIDE);
}

void rec_tip_show(const WCHAR *text, RECT btn_client)
{
    if (!text || !text[0] || !g_rec.bar) {
        rec_tip_hide();
        return;
    }
    lstrcpynW(g_rec.tip_text, text, COUNTOF(g_rec.tip_text));
    if (!g_rec.tip) {
        g_rec.tip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                                    REC_TIP_CLASS, L"", WS_POPUP, 0, 0, 1, 1, NULL, NULL, GetModuleHandleW(NULL), NULL);
        if (!g_rec.tip)
            return;
        SetWindowDisplayAffinity(g_rec.tip, 0x11);
        int round = 3; /* DWMWCP_ROUNDSMALL */
        DwmSetWindowAttribute(g_rec.tip, 33, &round, sizeof round);
    }
    HDC dc = GetDC(g_rec.tip);
    HGDIOBJ old = SelectObject(dc, g_rec.font_ui);
    SIZE sz = {0, 0};
    GetTextExtentPoint32W(dc, g_rec.tip_text, lstrlenW(g_rec.tip_text), &sz);
    SelectObject(dc, old);
    ReleaseDC(g_rec.tip, dc);
    int tw = sz.cx + rec_px(14), th = rec_px(24);
    RECT br;
    GetWindowRect(g_rec.bar, &br);
    int cx = br.left + (btn_client.left + btn_client.right) / 2;
    int tx = CLAMPI(cx - tw / 2, g_rec.work_rc.left + rec_px(4),
                    MAXI(g_rec.work_rc.left + rec_px(4), g_rec.work_rc.right - tw - rec_px(4)));
    int ty = br.bottom + rec_px(4);
    if (ty + th > g_rec.work_rc.bottom - rec_px(4))
        ty = br.top - th - rec_px(4);
    SetWindowPos(g_rec.tip, HWND_TOPMOST, tx, ty, tw, th, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_rec.tip, NULL, FALSE);
}

/* ---- hollow region frame -------------------------------------------------------- */

static int frame_hit_edges(int cx, int cy, int fw, int fh)
{
    int corn = rec_px(18);
    int e = 0;
    if (cx < g_rec.frame_t + corn) e |= EDGE_L;
    else if (cx >= fw - g_rec.frame_t - corn) e |= EDGE_R;
    if (cy < g_rec.frame_t + corn) e |= EDGE_T;
    else if (cy >= fh - g_rec.frame_t - corn) e |= EDGE_B;
    /* Edge strips outside corners: resize on that edge; top-middle allows moving. */
    if ((e == EDGE_T) && cx >= fw / 3 && cx <= fw * 2 / 3)
        return EDGE_L | EDGE_T | EDGE_R | EDGE_B; /* move */
    return e ? e : (EDGE_L | EDGE_T | EDGE_R | EDGE_B);
}

static LPCWSTR edge_cursor_id(int e)
{
    if (e == (EDGE_L | EDGE_T | EDGE_R | EDGE_B)) return IDC_SIZEALL;
    if (e == (EDGE_L | EDGE_T) || e == (EDGE_R | EDGE_B)) return IDC_SIZENWSE;
    if (e == (EDGE_R | EDGE_T) || e == (EDGE_L | EDGE_B)) return IDC_SIZENESW;
    if (e & (EDGE_L | EDGE_R)) return IDC_SIZEWE;
    if (e & (EDGE_T | EDGE_B)) return IDC_SIZENS;
    return IDC_ARROW;
}

static void frame_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    int w = rc.right, hgt = rc.bottom;
    if (g_rec.frame_img.w != w || g_rec.frame_img.h != hgt) {
        img_destroy(&g_rec.frame_img);
        img_create(&g_rec.frame_img, w, hgt);
    }
    if (g_rec.frame_img.px) {
        bool dark = ui_pal == kPalDark;
        Surf s = surf_img(&g_rec.frame_img, 0, 0);
        if (g_rec.state == ST_READY) {
            uint32_t gap_col = dark ? 0x0F172Au : 0xFFFFFFu;
            d_fill(&s, rc, gap_col);
            for (int i = 0; i < g_rec.frame_t; i++)
                d_dash_frame(&s, rect_inflate(rc, -i), 0x2563EBu, gap_col, MAXI(6, rec_px(8)));
            /* Crisp corner L-brackets for clear resize affordance */
            int cl = rec_px(12), t = g_rec.frame_t;
            RECT corners[8] = {
                {0, 0, cl, t}, {0, 0, t, cl},
                {w - cl, 0, w, t}, {w - t, 0, w, cl},
                {0, hgt - t, cl, hgt}, {0, hgt - cl, t, hgt},
                {w - cl, hgt - t, w, hgt}, {w - t, hgt - cl, w, hgt},
            };
            for (int i = 0; i < 8; i++)
                d_fill(&s, corners[i], 0x2563EBu);
        } else if (g_rec.state == ST_COUNTDOWN) {
            uint32_t gap_col = dark ? 0x0F172Au : 0xFFFFFFu;
            d_fill(&s, rc, gap_col);
            for (int i = 0; i < g_rec.frame_t; i++)
                d_dash_frame(&s, rect_inflate(rc, -i), 0x2563EBu, gap_col, MAXI(6, rec_px(8)));
        } else if (g_rec.paused) {
            /* Amber dashed border while paused */
            d_fill(&s, rc, 0x1E293Bu);
            for (int i = 0; i < g_rec.frame_t; i++)
                d_dash_frame(&s, rect_inflate(rc, -i), 0xF59E0Bu, 0x1E293Bu, MAXI(6, rec_px(8)));
        } else {
            /* Solid red border while actively recording */
            d_fill(&s, rc, 0xEF4444u);
        }
        BitBlt(dc, 0, 0, w, hgt, g_rec.frame_img.dc, 0, 0, SRCCOPY);
    }
    EndPaint(h, &ps);
}

LRESULT CALLBACK rec_frame_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_PAINT:
        frame_paint(h);
        return 0;
    case WM_SETCURSOR:
        if (g_rec.state == ST_READY && LOWORD(lp) == HTCLIENT) {
            POINT pt;
            RECT cr;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            GetClientRect(h, &cr);
            int e = g_rec.drag_edges ? g_rec.drag_edges : frame_hit_edges(pt.x, pt.y, cr.right, cr.bottom);
            SetCursor(LoadCursorW(NULL, edge_cursor_id(e)));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN:
        if (g_rec.state == ST_READY) {
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            RECT cr;
            GetClientRect(h, &cr);
            g_rec.drag_edges = frame_hit_edges(pt.x, pt.y, cr.right, cr.bottom);
            GetCursorPos(&g_rec.drag_pt);
            g_rec.drag_rc0 = g_rec.rc;
            SetCapture(h);
            rec_tip_hide();
            return 0;
        }
        break;
    case WM_MOUSEMOVE:
        if (g_rec.state == ST_READY && g_rec.drag_edges) {
            POINT pt;
            GetCursorPos(&pt);
            int dx = pt.x - g_rec.drag_pt.x, dy = pt.y - g_rec.drag_pt.y;
            RECT nr = g_rec.drag_rc0;
            int min_sz = 32;
            if (g_rec.drag_edges == (EDGE_L | EDGE_T | EDGE_R | EDGE_B)) {
                int w = nr.right - nr.left, hgt = nr.bottom - nr.top;
                nr.left = CLAMPI(nr.left + dx, g_rec.mon_rc.left, g_rec.mon_rc.right - w);
                nr.top = CLAMPI(nr.top + dy, g_rec.mon_rc.top, g_rec.mon_rc.bottom - hgt);
                nr.right = nr.left + w;
                nr.bottom = nr.top + hgt;
            } else {
                if (g_rec.drag_edges & EDGE_L) nr.left = CLAMPI(nr.left + dx, g_rec.mon_rc.left, nr.right - min_sz);
                if (g_rec.drag_edges & EDGE_R) nr.right = CLAMPI(nr.right + dx, nr.left + min_sz, g_rec.mon_rc.right);
                if (g_rec.drag_edges & EDGE_T) nr.top = CLAMPI(nr.top + dy, g_rec.mon_rc.top, nr.bottom - min_sz);
                if (g_rec.drag_edges & EDGE_B) nr.bottom = CLAMPI(nr.bottom + dy, nr.top + min_sz, g_rec.mon_rc.bottom);
            }
            /* Keep even dimensions for H.264 compatibility */
            if (((nr.right - nr.left) & 1) && nr.right - nr.left > min_sz)
                nr.right--;
            if (((nr.bottom - nr.top) & 1) && nr.bottom - nr.top > min_sz)
                nr.bottom--;
            if (!rect_eq(&nr, &g_rec.rc)) {
                g_rec.rc = nr;
                win_move_frame(g_rec.frame, g_rec.rc, g_rec.frame_t);
                InvalidateRect(g_rec.frame, NULL, FALSE);
                rec_bar_place(g_rec.bar_img.w, g_rec.bar_img.h, true);
                rec_bar_update(NULL);
            }
            return 0;
        }
        break;
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
        if (g_rec.drag_edges) {
            g_rec.drag_edges = 0;
            if (GetCapture() == h)
                ReleaseCapture();
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void rec_frame_set_live_style(bool live)
{
    if (!g_rec.frame)
        return;
    LONG_PTR ex = GetWindowLongPtrW(g_rec.frame, GWL_EXSTYLE);
    if (live)
        ex |= WS_EX_TRANSPARENT;
    else
        ex &= ~WS_EX_TRANSPARENT;
    SetWindowLongPtrW(g_rec.frame, GWL_EXSTYLE, ex);
    g_rec.frame_t = live ? MAXI(2, rec_px(2)) : MAXI(2, rec_px(3));
    win_move_frame(g_rec.frame, g_rec.rc, g_rec.frame_t);
    InvalidateRect(g_rec.frame, NULL, FALSE);
}

/* ---- 3-2-1 countdown badge ------------------------------------------------------ */

void rec_cd_update(const POINT *pt_dst)
{
    if (!g_rec.cd || !IsWindow(g_rec.cd))
        return;
    RECT rc;
    GetClientRect(g_rec.cd, &rc);
    int sz = rc.right;
    if (sz <= 0 || rc.bottom <= 0)
        return;
    if (g_rec.cd_img.w != sz || g_rec.cd_img.h != rc.bottom) {
        img_destroy(&g_rec.cd_img);
        img_create(&g_rec.cd_img, sz, rc.bottom);
    }
    if (!g_rec.cd_img.px)
        return;
    memset(g_rec.cd_img.px, 0, (size_t)sz * (size_t)rc.bottom * 4);
    float pad = 2.f;
    float cx = (float)sz * 0.5f, cy = (float)rc.bottom * 0.5f;
    float rad = (float)sz * 0.5f - pad;
    float ring_w = (float)MAXI(2, rec_px(3));
    Surf s = surf_img(&g_rec.cd_img, 0, 0);
    d_fill(&s, rc, 0x0F172Au);
    ui_img_round_ring(&g_rec.cd_img, NULL, pad + ring_w, pad + ring_w, (float)sz - pad - ring_w,
                   (float)rc.bottom - pad - ring_w, rad - ring_w, (float)MAXI(1, rec_px(2)), 0x1E293Bu, 255);
    WCHAR t[4] = {(WCHAR)(L'0' + CLAMPI(g_rec.cd_val, 1, 9)), 0};
    HGDIOBJ old = SelectObject(g_rec.cd_img.dc, g_rec.font_cd);
    SetBkMode(g_rec.cd_img.dc, TRANSPARENT);
    SetTextColor(g_rec.cd_img.dc, RGB(248, 250, 252));
    RECT tr = {0, 0, sz, rc.bottom};
    DrawTextW(g_rec.cd_img.dc, t, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(g_rec.cd_img.dc, old);
    (void)cx; (void)cy;
    ui_img_panel_finish(&g_rec.cd_img, pad, pad, (float)sz - pad, (float)rc.bottom - pad, rad, ring_w, 0x2563EBu);
    ui_ulw_commit(g_rec.cd, &g_rec.cd_img, pt_dst, 244);
}

LRESULT CALLBACK rec_cd_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        rec_cd_update(NULL);
        EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_LBUTTONUP) {
        /* Clicking countdown skips straight to recording */
        PostMessageW(g_rec.bar, WM_TIMER, TMR_CD, 1);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* ---- bar layout & themed Surf/d_icon painting ----------------------------------- */

static const WCHAR *audio_label(int mode)
{
    switch (mode) {
    case REC_AUD_SYS:  return T(REC_AUD_SYS);
    case REC_AUD_MIC:  return T(REC_AUD_MIC);
    case REC_AUD_BOTH: return T(REC_AUD_BOTH);
    default:           return T(REC_AUD_OFF);
    }
}

const WCHAR *rec_bar_btn_tip(int id)
{
    switch (id) {
    case RB_FMT:       return L"MP4 / GIF";
    case RB_FPS:       return L"FPS";
    case RB_AUDIO:     return audio_label(g_rec.audio);
    case RB_CURSOR:
    case RB_L_CURSOR:  return T(REC_CURSOR);
    case RB_CLICKFX:   return T(REC_CLICK_FX);
    case RB_COUNTDOWN: return T(REC_COUNTDOWN);
    case RB_START:     return T(REC_START);
    case RB_CANCEL:    return T(REC_CANCEL);
    case RB_L_MUTE:    return g_rec.opt_mute ? T(REC_UNMUTE) : T(REC_MUTE);
    case RB_L_PAUSE:   return g_rec.paused ? T(REC_RESUME) : T(REC_PAUSE);
    case RB_L_DISCARD: return T(REC_DISCARD);
    case RB_L_STOP:    return T(REC_STOP);
    default:           return L"";
    }
}

static void add_btn(int id, int x, int y, int w, int h)
{
    if (g_rec.nbtn < COUNTOF(g_rec.btns)) {
        g_rec.btns[g_rec.nbtn].id = id;
        SetRect(&g_rec.btns[g_rec.nbtn].rc, x, y, x + w, y + h);
        g_rec.nbtn++;
    }
}

static void add_sep(int *x)
{
    int sep_w = rec_px(9);
    if (g_rec.nsep < COUNTOF(g_rec.seps))
        g_rec.seps[g_rec.nsep++] = *x + sep_w / 2;
    *x += sep_w;
}

int rec_bar_hit(POINT p)
{
    for (int i = 0; i < g_rec.nbtn; i++)
        if (PtInRect(&g_rec.btns[i].rc, p))
            return g_rec.btns[i].id;
    return RB_NONE;
}

RECT rec_bar_btn_rc(int id)
{
    for (int i = 0; i < g_rec.nbtn; i++)
        if (g_rec.btns[i].id == id)
            return g_rec.btns[i].rc;
    return (RECT){0, 0, 0, 0};
}

static int measure_text_w(HFONT font, const WCHAR *text)
{
    if (!text || !text[0])
        return 0;
    HDC dc = GetDC(NULL);
    if (!dc)
        return 0;
    HGDIOBJ old = SelectObject(dc, font ? font : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
    SIZE sz = {0, 0};
    GetTextExtentPoint32W(dc, text, lstrlenW(text), &sz);
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);
    return (int)sz.cx;
}

void rec_bar_place(int bw, int bh, bool move_win)
{
    int gap = g_rec.frame_t + rec_px(8);
    int wx = g_rec.rc.right - bw;
    int wy = g_rec.rc.bottom + gap;
    if (wy + bh > g_rec.work_rc.bottom)
        wy = g_rec.rc.top - gap - bh;
    if (wy < g_rec.work_rc.top) {
        wx = g_rec.work_rc.right - bw - rec_px(14);
        wy = g_rec.work_rc.bottom - bh - rec_px(14);
    }
    wx = CLAMPI(wx, g_rec.work_rc.left + rec_px(4),
                MAXI(g_rec.work_rc.left + rec_px(4), g_rec.work_rc.right - bw - rec_px(4)));
    wy = CLAMPI(wy, g_rec.work_rc.top + rec_px(4),
                MAXI(g_rec.work_rc.top + rec_px(4), g_rec.work_rc.bottom - bh - rec_px(4)));
    if (move_win && g_rec.bar)
        SetWindowPos(g_rec.bar, HWND_TOPMOST, wx, wy, bw, bh, SWP_NOACTIVATE | SWP_NOZORDER);
}

void rec_bar_layout(void)
{
    g_rec.nbtn = 0;
    g_rec.nsep = 0;
    if (g_rec.state == ST_READY) {
        int pad_x = rec_px(10), pad_y = rec_px(6), bs = rec_px(30), by = pad_y, bh = 2 * pad_y + bs, gap = rec_px(4);
        WCHAR sz_txt[32];
        wsprintfW(sz_txt, L"%d \x00D7 %d", g_rec.rc.right - g_rec.rc.left, g_rec.rc.bottom - g_rec.rc.top);
        int sw = MAXI(rec_px(76), measure_text_w(g_rec.font_mono, sz_txt) + rec_px(6));
        g_rec.ready_size_w = sw;
        int aw = MAXI(rec_px(64), measure_text_w(g_rec.font_ui, audio_label(g_rec.audio)) + rec_px(30));
        g_rec.ready_audio_w = aw;

        int x = pad_x;
        x += sw;
        add_sep(&x);
        add_btn(RB_FMT, x, by, rec_px(42), bs); x += rec_px(42) + gap;
        add_btn(RB_FPS, x, by, rec_px(54), bs); x += rec_px(54);
        if (g_rec.format == REC_FMT_MP4) {
            x += gap;
            add_btn(RB_AUDIO, x, by, aw, bs); x += aw;
        }
        add_sep(&x);
        add_btn(RB_CURSOR, x, by, bs, bs); x += bs + gap;
        add_btn(RB_CLICKFX, x, by, bs, bs); x += bs + gap;
        add_btn(RB_COUNTDOWN, x, by, rec_px(34), bs); x += rec_px(34);
        add_sep(&x);
        add_btn(RB_START, x, by, rec_px(38), bs); x += rec_px(38) + gap;
        add_btn(RB_CANCEL, x, by, bs, bs); x += bs;
        x += pad_x;

        int bw = x;
        if (g_rec.bar_img.w != bw || g_rec.bar_img.h != bh) {
            img_destroy(&g_rec.bar_img);
            img_create(&g_rec.bar_img, bw, bh);
        }
    } else {
        /* Dark capsule pill: [glow dot + REC 00:24] | [MP4 · 60fps · 1.2 MB] | [cur] [mute?] [pause] | [discard] [stop] */
        int pad_x = rec_px(12), bs = rec_px(26), bh = rec_px(40), by = (bh - bs) / 2, gap = rec_px(5);
        int dot_zone = rec_px(18);
        int t_w = MAXI(rec_px(74), measure_text_w(g_rec.font_mono, L"REC 0:00:00") + rec_px(4));
        int m_w = MAXI(rec_px(126), measure_text_w(g_rec.font_mono_sub, L"MP4 \x00B7 60fps \x00B7 999.9 MB") + rec_px(4));
        int pw = measure_text_w(g_rec.font_ui_sub, T(REC_PAUSED)) + rec_px(6);
        int svw = measure_text_w(g_rec.font_ui_sub, T(REC_SAVING)) + rec_px(6);
        m_w = MAXI(m_w, MAXI(pw, svw));
        g_rec.live_text_w = t_w;
        g_rec.live_meta_w = m_w;

        int x = pad_x + dot_zone + t_w;
        add_sep(&x);
        x += m_w;
        add_sep(&x);
        add_btn(RB_L_CURSOR, x, by, rec_px(28), bs); x += rec_px(28) + gap;
        if (g_rec.audio_active) {
            add_btn(RB_L_MUTE, x, by, rec_px(28), bs); x += rec_px(28) + gap;
        }
        add_btn(RB_L_PAUSE, x, by, rec_px(28), bs); x += rec_px(28);
        add_sep(&x);
        add_btn(RB_L_DISCARD, x, by, rec_px(28), bs); x += rec_px(28) + gap;
        add_btn(RB_L_STOP, x, by, rec_px(36), bs); x += rec_px(36);
        x += pad_x;

        int bw = x;
        if (g_rec.bar_img.w != bw || g_rec.bar_img.h != bh) {
            img_destroy(&g_rec.bar_img);
            img_create(&g_rec.bar_img, bw, bh);
        }
    }
}

static void draw_label_in(HDC dc, HFONT font, RECT rc, const WCHAR *text, uint32_t col, UINT align)
{
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(col >> 16, col >> 8 & 255, col & 255));
    DrawTextW(dc, text, -1, &rc, align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, old);
}

static void rec_time_str(WCHAR *out, int cap, bool with_prefix)
{
    if (g_rec.state == ST_SAVING) {
        lstrcpynW(out, T(REC_SAVING), cap);
        return;
    }
    double active_ms = 0.0;
    if (g_rec.started_set) {
        double ref = g_rec.paused ? g_rec.paused_at : now_ms();
        active_ms = ref - g_rec.started_at - g_rec.paused_total;
        if (active_ms < 0.0)
            active_ms = 0.0;
    }
    int sec = (int)(active_ms / 1000.0);
    WCHAR tm[24];
    if (sec >= 3600)
        wsprintfW(tm, L"%d:%02d:%02d", sec / 3600, sec / 60 % 60, sec % 60);
    else
        wsprintfW(tm, L"%02d:%02d", sec / 60, sec % 60);
    if (with_prefix)
        wsprintfW(out, L"REC %s", tm);
    else
        lstrcpynW(out, tm, cap);
}

static void rec_bar_paint_buf(void)
{
    if (!g_rec.bar_img.px)
        return;
    int bw = g_rec.bar_img.w, bh = g_rec.bar_img.h;
    RECT all = {0, 0, bw, bh};
    Surf s = surf_img(&g_rec.bar_img, 0, 0);
    bool dark = ui_pal == kPalDark;

    if (g_rec.state == ST_READY) {
        uint32_t bg = dark ? 0x1E293Bu : 0xFFFFFFu;
        uint32_t edge = dark ? 0x334155u : 0xD1D5DBu;
        uint32_t sep_c = dark ? 0x334155u : 0xE2E8F0u;
        uint32_t pill_bg = dark ? 0x334155u : 0xF1F5F9u;
        uint32_t pill_hov = dark ? 0x475569u : 0xE2E8F0u;
        uint32_t pill_dn = dark ? 0x1E293Bu : 0xCBD5E1u;
        uint32_t ink = dark ? 0xF8FAFCu : 0x0F172Au;
        uint32_t muted = dark ? 0x94A3B8u : 0x475569u;
        uint32_t dis_c = dark ? 0x475569u : 0x94A3B8u;

        d_fill(&s, all, bg);
        for (int i = 0; i < g_rec.nsep; i++) {
            RECT sep = {g_rec.seps[i], rec_px(10), g_rec.seps[i] + 1, bh - rec_px(10)};
            d_fill(&s, sep, sep_c);
        }

        WCHAR sz_txt[32];
        wsprintfW(sz_txt, L"%d \x00D7 %d", g_rec.rc.right - g_rec.rc.left, g_rec.rc.bottom - g_rec.rc.top);
        RECT sr = {rec_px(10), 0, rec_px(10) + g_rec.ready_size_w, bh};
        draw_label_in(g_rec.bar_img.dc, g_rec.font_mono, sr, sz_txt, ink, DT_CENTER);

        float isz = (float)rec_px(16);
        float btn_rad = (float)rec_px(7);
        for (int i = 0; i < g_rec.nbtn; i++) {
            int id = g_rec.btns[i].id;
            RECT b = g_rec.btns[i].rc;
            bool disabled = (id == RB_AUDIO && g_rec.format == REC_FMT_GIF) || (id == RB_CLICKFX && !g_rec.opt_cursor);
            bool active = (id == RB_CURSOR && g_rec.opt_cursor) ||
                          (id == RB_CLICKFX && g_rec.opt_cursor && g_rec.click_fx) ||
                          (id == RB_AUDIO && g_rec.format == REC_FMT_MP4 && g_rec.audio != REC_AUD_OFF) ||
                          (id == RB_COUNTDOWN && g_rec.countdown > 0);
            bool hov = !disabled && g_rec.hover == id;
            bool dn = hov && g_rec.down == id;

            uint32_t bfill = pill_bg;
            uint32_t fg = disabled ? dis_c : muted;
            if (id == RB_START) {
                bfill = dn ? 0xB91C1Cu : hov ? 0xDC2626u : 0xEF4444u;
                fg = 0xFFFFFFu;
            } else if (id == RB_CANCEL) {
                bfill = dn ? (dark ? 0x991B1Bu : 0xFECACAu)
                      : hov ? (dark ? 0x7F1D1Du : 0xFEE2E2u)
                            : pill_bg;
                fg = hov ? (dark ? 0xFCA5A5u : 0xEF4444u) : muted;
            } else if (active) {
                bfill = dn ? 0x1E40AFu : hov ? 0x1D4ED8u : 0x2563EBu;
                fg = 0xFFFFFFu;
            } else {
                bfill = dn ? pill_dn : hov ? pill_hov : pill_bg;
                if (!disabled)
                    fg = (id == RB_FMT || id == RB_FPS) ? ink : muted;
            }
            ui_img_round_fill(&g_rec.bar_img, NULL, (float)b.left, (float)b.top, (float)b.right, (float)b.bottom, btn_rad, bfill, 255);

            if (id == RB_START) {
                d_icon(&s, IC_PLAY, (float)(b.left + b.right) * 0.5f - isz * 0.5f,
                       (float)(b.top + b.bottom) * 0.5f - isz * 0.5f, isz, fg);
            } else if (id == RB_FMT) {
                draw_label_in(g_rec.bar_img.dc, g_rec.font_ui, b, g_rec.format == REC_FMT_GIF ? L"GIF" : L"MP4", fg, DT_CENTER);
            } else if (id == RB_FPS) {
                WCHAR t[16];
                wsprintfW(t, L"%d fps", rec_active_fps());
                draw_label_in(g_rec.bar_img.dc, g_rec.font_ui, b, t, fg, DT_CENTER);
            } else if (id == RB_AUDIO) {
                int ic = g_rec.audio == REC_AUD_OFF ? IC_VOLUME_OFF : g_rec.audio == REC_AUD_MIC ? IC_MIC : IC_VOLUME;
                float aisz = (float)rec_px(14);
                d_icon(&s, ic, (float)(b.left + rec_px(7)), (float)(b.top + b.bottom) * 0.5f - aisz * 0.5f, aisz, fg);
                RECT tr = {b.left + rec_px(24), b.top, b.right - rec_px(6), b.bottom};
                draw_label_in(g_rec.bar_img.dc, g_rec.font_ui, tr, audio_label(g_rec.audio), fg, DT_LEFT);
            } else if (id == RB_CURSOR) {
                d_icon(&s, IC_CURSOR, (float)(b.left + b.right) * 0.5f - isz * 0.5f,
                       (float)(b.top + b.bottom) * 0.5f - isz * 0.5f, isz, fg);
            } else if (id == RB_CLICKFX) {
                float cx = (float)(b.left + b.right) * 0.5f, cy = (float)(b.top + b.bottom) * 0.5f;
                d_ellipse(&s, cx, cy, (float)rec_px(6.5f), (float)rec_px(6.5f), 1.5f * g_rec.s, fg, 225);
                d_disc(&s, cx, cy, (float)rec_px(2.8f), fg, 255);
            } else if (id == RB_COUNTDOWN) {
                draw_label_in(g_rec.bar_img.dc, g_rec.font_ui, b, g_rec.countdown > 0 ? L"3s" : L"0s", fg, DT_CENTER);
            } else if (id == RB_CANCEL) {
                d_icon(&s, IC_CLOSE, (float)(b.left + b.right) * 0.5f - isz * 0.5f,
                       (float)(b.top + b.bottom) * 0.5f - isz * 0.5f, isz, fg);
            }
        }
        ui_img_panel_finish(&g_rec.bar_img, 0.f, 0.f, (float)bw, (float)bh, (float)rec_px(11), 1.f, edge);
    } else {
        /* Dark capsule pill (#1C1C1E surface, 1px #3F3F46 border, full-pill ends) */
        uint32_t bg = 0x1C1C1Eu;
        uint32_t edge = 0x3F3F46u;
        d_fill(&s, all, bg);

        for (int i = 0; i < g_rec.nsep; i++) {
            RECT sep = {g_rec.seps[i], rec_px(11), g_rec.seps[i] + 1, bh - rec_px(11)};
            d_fill(&s, sep, 0x3F3F46u);
        }

        float cy = (float)bh * 0.5f;
        float dot_x = (float)rec_px(19);
        bool lit = g_rec.state == ST_SAVING || !g_rec.started_set || ((GetTickCount64() / 500) & 1) == 0;
        if (g_rec.state == ST_SAVING) {
            d_disc(&s, dot_x, cy, (float)rec_px(4), 0x94A3B8u, 255);
        } else if (g_rec.paused) {
            d_disc(&s, dot_x, cy, (float)rec_px(7.5f), 0xF59E0Bu, 72);
            d_disc(&s, dot_x, cy, (float)rec_px(4), 0xF59E0Bu, 255);
        } else {
            d_disc(&s, dot_x, cy, (float)rec_px(7.5f), 0xEF4444u, lit ? 82 : 34);
            d_disc(&s, dot_x, cy, (float)rec_px(5.5f), 0xEF4444u, lit ? 110 : 54);
            d_disc(&s, dot_x, cy, (float)rec_px(4), lit ? 0xEF4444u : 0xDC2626u, 255);
        }

        int tx = rec_px(12) + rec_px(18);
        RECT tr = {tx, 0, tx + g_rec.live_text_w, bh};
        if (g_rec.state == ST_SAVING) {
            draw_label_in(g_rec.bar_img.dc, g_rec.font_mono, tr, L"REC", 0x94A3B8u, DT_LEFT);
        } else {
            WCHAR tm[32];
            rec_time_str(tm, COUNTOF(tm), true);
            draw_label_in(g_rec.bar_img.dc, g_rec.font_mono, tr, tm, g_rec.paused ? 0xF59E0Bu : 0xF8FAFCu, DT_LEFT);
        }

        if (g_rec.nsep >= 2) {
            RECT mr = {g_rec.seps[0] + rec_px(5), 0, g_rec.seps[1] - rec_px(4), bh};
            if (g_rec.state == ST_SAVING) {
                draw_label_in(g_rec.bar_img.dc, g_rec.font_ui_sub, mr, T(REC_SAVING), 0xCBD5E1u, DT_CENTER);
            } else if (g_rec.paused) {
                draw_label_in(g_rec.bar_img.dc, g_rec.font_ui_sub, mr, T(REC_PAUSED), 0xF59E0Bu, DT_CENTER);
            } else {
                WCHAR sz[24], meta[64];
                format_bytes_short(g_rec.file_bytes, sz);
                wsprintfW(meta, L"%s \x00B7 %dfps \x00B7 %s",
                          g_rec.format == REC_FMT_GIF ? L"GIF" : L"MP4", rec_active_fps(), sz);
                draw_label_in(g_rec.bar_img.dc, g_rec.font_mono_sub, mr, meta, 0xCBD5E1u, DT_CENTER);
            }
        }

        float isz = (float)rec_px(15);
        for (int i = 0; i < g_rec.nbtn; i++) {
            int id = g_rec.btns[i].id;
            RECT b = g_rec.btns[i].rc;
            float btn_rad = (float)(b.bottom - b.top) * 0.5f;
            bool disabled = (id == RB_L_STOP && g_rec.state == ST_SAVING);
            bool active = (id == RB_L_CURSOR && g_rec.opt_cursor) ||
                          (id == RB_L_MUTE && !g_rec.opt_mute) ||
                          (id == RB_L_PAUSE && g_rec.paused);
            bool hov = !disabled && g_rec.hover == id;
            bool dn = hov && g_rec.down == id;

            uint32_t bfill, fg;
            if (id == RB_L_STOP) {
                bfill = disabled ? 0x3F3F46u : dn ? 0xB91C1Cu : hov ? 0xDC2626u : 0xEF4444u;
                fg = disabled ? 0x71717Au : 0xFFFFFFu;
            } else if (id == RB_L_PAUSE && g_rec.paused) {
                bfill = dn ? 0xB45309u : hov ? 0xD97706u : 0xF59E0Bu;
                fg = 0x1C1C1Eu;
            } else if (id == RB_L_DISCARD) {
                bfill = dn ? 0x1E293Bu : hov ? 0x475569u : 0x334155u;
                fg = hov ? 0xFCA5A5u : 0xCBD5E1u;
            } else {
                bfill = dn ? 0x1E293Bu : hov ? 0x475569u : active ? 0x334155u : 0x27272Au;
                fg = disabled ? 0x71717Au
                   : (id == RB_L_MUTE && active) ? 0x86EFACu
                   : (id == RB_L_CURSOR && active) ? 0x60A5FAu
                   : active ? 0xF8FAFCu
                            : 0x94A3B8u;
            }
            ui_img_round_fill(&g_rec.bar_img, NULL, (float)b.left, (float)b.top, (float)b.right, (float)b.bottom, btn_rad, bfill, 255);

            int ic = IC_STOP;
            if (id == RB_L_CURSOR) ic = IC_CURSOR;
            else if (id == RB_L_MUTE)
                ic = (g_rec.audio == REC_AUD_SYS) ? (g_rec.opt_mute ? IC_VOLUME_OFF : IC_VOLUME)
                                                  : (g_rec.opt_mute ? IC_MIC_OFF : IC_MIC);
            else if (id == RB_L_PAUSE) ic = g_rec.paused ? IC_PLAY : IC_PAUSE;
            else if (id == RB_L_DISCARD) ic = IC_TRASH;

            d_icon(&s, ic, (float)(b.left + b.right) * 0.5f - isz * 0.5f,
                   (float)(b.top + b.bottom) * 0.5f - isz * 0.5f, isz, fg);
        }
        ui_img_panel_finish(&g_rec.bar_img, 0.f, 0.f, (float)bw, (float)bh, (float)bh * 0.5f, 1.f, edge);
    }
}

void rec_bar_update(const POINT *pt_dst)
{
    if (!g_rec.bar || !IsWindow(g_rec.bar))
        return;
    rec_bar_paint_buf();
    ui_ulw_commit(g_rec.bar, &g_rec.bar_img, pt_dst, 255);
}

void rec_bar_paint(HWND h)
{
    PAINTSTRUCT ps;
    BeginPaint(h, &ps);
    rec_bar_update(NULL);
    EndPaint(h, &ps);
}
