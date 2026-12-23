/* Batch headless image annotation (`Mica.exe --annotate <in> <spec.json> <out> [--json]`). */
#include "overlay/annotate.h"
#include "core/config.h"
#include "shared/draw/draw.h"
#include "ui/font_list.h"
#include "image/image.h"
#include "shared/beautify/beautify.h"
#include "shared/text/json.h"
#include "core/lang.h"
#include "overlay/ov_layout.inc"
#include "overlay/ov_text.h"
#include "ui/ui_chrome.h"
#include <math.h>
#include <xmmintrin.h>

static void ann_write_utf8(const WCHAR *p, int len)
{
    if (!p || len <= 0)
        return;
    int n = WideCharToMultiByte(CP_UTF8, 0, p, len, NULL, 0, NULL, NULL);
    char *u = n > 0 ? mem_alloc((size_t)n + 1) : NULL;
    DWORD wr;
    if (u) {
        WideCharToMultiByte(CP_UTF8, 0, p, len, u, n, NULL, NULL);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), u, (DWORD)n, &wr, NULL);
        mem_free(u);
    }
}

static void ann_err(bool json, int code, const WCHAR *kind, const WCHAR *msg)
{
    if (!json) {
        if (msg && *msg)
            ann_write_utf8(msg, lstrlenW(msg));
        return;
    }
    Str clean = {0}, j = {0};
    int mlen = msg ? lstrlenW(msg) : 0;
    while (mlen > 0 && (msg[mlen - 1] == L'\n' || msg[mlen - 1] == L'\r'))
        mlen--;
    if (mlen > 0)
        str_addn(&clean, msg, mlen);
    str_addf(&j, L"{\"ok\":false,\"code\":%d,\"error\":", code);
    str_add_json(&j, kind);
    str_add(&j, L",\"message\":");
    str_add_json(&j, clean.p ? clean.p : L"");
    str_add(&j, L"}\n");
    ann_write_utf8(j.p, j.n);
    str_free(&clean);
    str_free(&j);
}

static bool read_utf8_file(const WCHAR *path, WCHAR **out)
{
    *out = NULL;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(f, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 16 * 1024 * 1024) {
        CloseHandle(f);
        return false;
    }
    DWORD len = (DWORD)sz.QuadPart;
    char *buf = mem_alloc((size_t)len + 1);
    DWORD rd = 0;
    bool ok = buf && ReadFile(f, buf, len, &rd, NULL) && rd == len;
    CloseHandle(f);
    if (!ok) {
        mem_free(buf);
        return false;
    }
    const char *p = buf;
    DWORD plen = rd;
    if (plen >= 3 && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) {
        p += 3;
        plen -= 3;
    }
    if (!plen) {
        mem_free(buf);
        return false;
    }
    int wlen = MultiByteToWideChar(CP_UTF8, 0, p, (int)plen, NULL, 0);
    WCHAR *w = wlen > 0 ? mem_alloc(((size_t)wlen + 1) * sizeof(WCHAR)) : NULL;
    if (!w || MultiByteToWideChar(CP_UTF8, 0, p, (int)plen, w, wlen) != wlen) {
        mem_free(w);
        mem_free(buf);
        return false;
    }
    w[wlen] = 0;
    mem_free(buf);
    *out = w;
    return true;
}

static int obj_find(const Json *j, int obj, const WCHAR *key)
{
    if (obj < 0 || obj >= j->n || j->v[obj].type != JSON_OBJECT)
        return -1;
    for (int k = obj + 1; k < j->v[obj].next;) {
        Str name = {0};
        bool match = json_string(j, k, &name) && !lstrcmpW(name.p ? name.p : L"", key);
        str_free(&name);
        int val = k + 1;
        if (match)
            return val;
        k = j->v[val].next;
    }
    return -1;
}

static bool tok_int(const Json *j, int tok, int *out)
{
    if (tok < 0 || tok >= j->n || j->v[tok].type != JSON_VALUE)
        return false;
    int s = j->v[tok].start, e = j->v[tok].end;
    if (s >= e)
        return false;
    int sign = 1;
    if (j->text[s] == L'-') {
        sign = -1;
        s++;
    }
    if (s >= e || j->text[s] < L'0' || j->text[s] > L'9')
        return false;
    long long v = 0;
    while (s < e && j->text[s] >= L'0' && j->text[s] <= L'9') {
        if (v > 100000000LL)
            return false;
        v = v * 10 + (j->text[s++] - L'0');
    }
    if (s < e && j->text[s] == L'.') {
        s++;
        if (s < e && j->text[s] >= L'5' && j->text[s] <= L'9')
            v++;
        while (s < e && j->text[s] >= L'0' && j->text[s] <= L'9')
            s++;
    }
    if (s != e)
        return false;
    *out = (int)(v * sign);
    return true;
}

static bool tok_bool(const Json *j, int tok, bool *out)
{
    if (tok < 0 || tok >= j->n || j->v[tok].type != JSON_VALUE)
        return false;
    int s = j->v[tok].start, e = j->v[tok].end;
    if (e - s == 4 && !wcsncmp(j->text + s, L"true", 4)) {
        *out = true;
        return true;
    }
    if (e - s == 5 && !wcsncmp(j->text + s, L"false", 5)) {
        *out = false;
        return true;
    }
    return false;
}

static bool obj_int(const Json *j, int obj, const WCHAR *k1, const WCHAR *k2, int *out)
{
    int tok = obj_find(j, obj, k1);
    if (tok < 0 && k2)
        tok = obj_find(j, obj, k2);
    return tok_int(j, tok, out);
}

static bool parse_hex_color(const WCHAR *s, uint32_t *out)
{
    static const struct { const WCHAR *name; uint32_t rgb; } named[] = {
        {L"red", 0xFF3B30}, {L"green", 0x34C759}, {L"blue", 0x007AFF},
        {L"yellow", 0xFFCC00}, {L"orange", 0xFF9500}, {L"purple", 0xAF52DE},
        {L"cyan", 0x32ADE6}, {L"pink", 0xFF2D55}, {L"white", 0xFFFFFF},
        {L"black", 0x111111}, {L"gray", 0x8E8E93}, {L"grey", 0x8E8E93},
    };
    if (!s || !*s)
        return false;
    for (int i = 0; i < COUNTOF(named); i++) {
        if (arg_eq(s, named[i].name)) {
            *out = named[i].rgb;
            return true;
        }
    }
    if (s[0] == L'#')
        s++;
    else if (s[0] == L'0' && (s[1] == L'x' || s[1] == L'X'))
        s += 2;
    if (lstrlenW(s) != 6)
        return false;
    uint32_t v = 0;
    for (int i = 0; i < 6; i++) {
        WCHAR c = s[i];
        uint32_t d;
        if (c >= L'0' && c <= L'9') d = (uint32_t)(c - L'0');
        else if (c >= L'a' && c <= L'f') d = (uint32_t)(10 + c - L'a');
        else if (c >= L'A' && c <= L'F') d = (uint32_t)(10 + c - L'A');
        else return false;
        v = (v << 4) | d;
    }
    *out = v;
    return true;
}

static bool obj_color(const Json *j, int obj, const WCHAR *key, uint32_t *out)
{
    int tok = obj_find(j, obj, key);
    if (tok < 0)
        return true;
    Str s = {0};
    bool ok = json_string(j, tok, &s) && s.p && parse_hex_color(s.p, out);
    str_free(&s);
    return ok;
}

static bool read_box(const Json *j, int obj, RECT *out)
{
    int x, y, w, h;
    if (obj_int(j, obj, L"x", NULL, &x) && obj_int(j, obj, L"y", NULL, &y) &&
        obj_int(j, obj, L"width", L"w", &w) && obj_int(j, obj, L"height", L"h", &h)) {
        if (w <= 0 || h <= 0)
            return false;
        SetRect(out, x, y, x + w, y + h);
        return true;
    }
    int x1, y1, x2, y2;
    if (obj_int(j, obj, L"x1", NULL, &x1) && obj_int(j, obj, L"y1", NULL, &y1) &&
        obj_int(j, obj, L"x2", NULL, &x2) && obj_int(j, obj, L"y2", NULL, &y2)) {
        out->left = MINI(x1, x2);
        out->top = MINI(y1, y2);
        out->right = MAXI(x1, x2);
        out->bottom = MAXI(y1, y2);
        return out->right > out->left && out->bottom > out->top;
    }
    return false;
}

static uint32_t contrast_ink(uint32_t c)
{
    int luma = ((c >> 16 & 255) * 299 + (c >> 8 & 255) * 587 + (c & 255) * 114) / 1000;
    return luma > 150 ? 0x111111u : 0xFFFFFFu;
}

static bool read_op_font(const Json *j, int op, uint16_t default_fid, uint16_t *out_fid)
{
    *out_fid = default_fid;
    int tok = obj_find(j, op, L"font");
    if (tok < 0)
        return true;
    Str s = {0};
    bool ok = json_string(j, tok, &s);
    if (ok && s.p && s.n > 0) {
        WCHAR clean[LF_FACESIZE];
        if (font_face_sanitize(s.p, clean) && font_list_installed(clean))
            *out_fid = annot_font_intern(clean);
    }
    str_free(&s);
    return ok;
}

/* Word-wrap text into explicit '\n' lines using the same 2x font metrics as
 * ov_text_box / ov_text_draw so box measurement and rendering stay pixel-locked. */
static bool wrap_text_2x(HDC mdc, const WCHAR *src, int len, int fsz, int tstyle, uint16_t fid,
                         int max_w, Str *out)
{
    if (!mdc || !src || len <= 0 || max_w <= 0)
        return false;
    HFONT f2 = ov_text_get_font_2x(fsz, ov_text_pack_sf(tstyle, fid));
    if (!f2)
        return false;
    HGDIOBJ old = SelectObject(mdc, f2);
    int max_w2 = max_w * 2;
    int i = 0;
    bool first_out = true;
    while (i <= len) {
        int e = i;
        while (e < len && src[e] != L'\n')
            e++;
        int seg = e - i;
        if (seg > 0 && src[e - 1] == L'\r')
            seg--;
        if (seg == 0) {
            if (!first_out)
                str_addn(out, L"\n", 1);
            first_out = false;
        } else {
            int p = 0;
            while (p < seg) {
                if (!first_out)
                    str_addn(out, L"\n", 1);
                first_out = false;
                int rem = seg - p;
                int fit = 0;
                SIZE sz2 = {0};
                if (!GetTextExtentExPointW(mdc, src + i + p, rem, max_w2, &fit, NULL, &sz2))
                    fit = rem;
                if (fit <= 0) {
                    fit = 1;
                    if (p + 1 < seg && src[i + p] >= 0xD800 && src[i + p] <= 0xDBFF &&
                        src[i + p + 1] >= 0xDC00 && src[i + p + 1] <= 0xDFFF)
                        fit = 2;
                } else if (fit < rem) {
                    if (src[i + p + fit - 1] >= 0xD800 && src[i + p + fit - 1] <= 0xDBFF &&
                        src[i + p + fit] >= 0xDC00 && src[i + p + fit] <= 0xDFFF) {
                        if (fit > 1)
                            fit--;
                        else
                            fit++;
                    }
                    if (fit < rem && (src[i + p + fit] == L' ' || src[i + p + fit] == L'\t')) {
                        str_addn(out, src + i + p, fit);
                        p += fit;
                        while (p < seg && (src[i + p] == L' ' || src[i + p] == L'\t'))
                            p++;
                        continue;
                    }
                    int brk = fit;
                    while (brk > 0 && src[i + p + brk - 1] != L' ' && src[i + p + brk - 1] != L'\t')
                        brk--;
                    if (brk > 0) {
                        int trim = brk;
                        while (trim > 0 && (src[i + p + trim - 1] == L' ' || src[i + p + trim - 1] == L'\t'))
                            trim--;
                        if (trim > 0) {
                            str_addn(out, src + i + p, trim);
                            p += brk;
                            while (p < seg && (src[i + p] == L' ' || src[i + p] == L'\t'))
                                p++;
                            continue;
                        }
                    }
                }
                str_addn(out, src + i + p, fit);
                p += fit;
            }
        }
        if (e >= len)
            break;
        i = e + 1;
    }
    SelectObject(mdc, old);
    return out->p != NULL && out->n > 0;
}

static int read_text_style(const Json *j, int op, bool *ok)
{
    int st = 0;
    static const struct { const WCHAR *key; int bit; } keys[] = {
        {L"bold", TEXT_BOLD},
        {L"italic", TEXT_ITALIC},
        {L"underline", TEXT_UNDERLINE},
    };
    for (int i = 0; i < COUNTOF(keys); i++) {
        int tok = obj_find(j, op, keys[i].key);
        if (tok >= 0) {
            bool on = false;
            if (!tok_bool(j, tok, &on))
                *ok = false;
            else if (on)
                st |= keys[i].bit;
        }
    }
    return st;
}

static bool draw_number_connector(const Surf *dst, int cx_i, int cy_i, int rad, RECT box, float corner_r,
                                  float line_w, uint32_t color)
{
    float cx = (float)cx_i + 0.5f, cy = (float)cy_i + 0.5f;
    float hw = (float)(box.right - box.left) * 0.5f;
    float hh = (float)(box.bottom - box.top) * 0.5f;
    if (hw <= 0.f || hh <= 0.f)
        return false;
    float bcx = (float)box.left + hw, bcy = (float)box.top + hh;
    float cr = MINI(corner_r, MINI(hw, hh));
    float ix = hw - cr, iy = hh - cr;
    float relx = cx - bcx, rely = cy - bcy;
    float kx = relx < -ix ? -ix : relx > ix ? ix : relx;
    float ky = rely < -iy ? -iy : rely > iy ? iy : rely;
    float vx = relx - kx, vy = rely - ky;
    float vlen = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(vx * vx + vy * vy)));
    if (vlen <= cr)
        return false;

    float target_r = MAXI(0.f, cr - line_w * 0.5f);
    float qx = bcx + kx + vx * (target_r / vlen);
    float py = bcy + ky + vy * (target_r / vlen);
    float dx = qx - cx, dy = py - cy;
    float dist = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(dx * dx + dy * dy)));
    if (dist <= (float)rad + 0.5f)
        return false;

    float start_r = (float)rad > 0.5f ? (float)rad - 0.5f : 0.f;
    d_line(dst, cx + dx * (start_r / dist), cy + dy * (start_r / dist), qx, py, line_w, color, 255);
    return true;
}

static bool apply_op(const Json *j, int op, Img *img, const Surf *dst, const Surf *orig_s, int *next_num,
                     uint16_t default_fid)
{
    if (op < 0 || op >= j->n || j->v[op].type != JSON_OBJECT)
        return false;
    int ttok = obj_find(j, op, L"type");
    Str type = {0};
    if (!json_string(j, ttok, &type) || !type.p) {
        str_free(&type);
        return false;
    }

    uint32_t color = 0xFF3B30u;
    if (!obj_color(j, op, L"color", &color)) {
        str_free(&type);
        return false;
    }
    int stroke = 3;
    bool has_stroke = obj_int(j, op, L"stroke", L"thickness", &stroke) || obj_int(j, op, L"size", NULL, &stroke);
    stroke = CLAMPI(stroke, 1, 128);
    int alpha = 255;
    bool has_alpha = obj_int(j, op, L"alpha", NULL, &alpha);
    alpha = CLAMPI(alpha, 0, 255);

    bool ok = true;
    if (arg_eq(type.p, L"rect")) {
        RECT r;
        bool fill = false;
        tok_bool(j, obj_find(j, op, L"fill"), &fill);
        if (!read_box(j, op, &r))
            ok = false;
        else {
            if (fill)
                d_fill_alpha(dst, r, color, has_alpha ? alpha : 96);
            if (!fill || has_stroke)
                d_frame(dst, r, stroke, color);
        }
    } else if (arg_eq(type.p, L"ellipse")) {
        RECT r;
        if (!read_box(j, op, &r))
            ok = false;
        else {
            float w = (float)stroke, hw = w * 0.5f;
            float rx = (float)(r.right - r.left) * 0.5f - hw;
            float ry = (float)(r.bottom - r.top) * 0.5f - hw;
            if (rx > 0.f && ry > 0.f)
                d_ellipse(dst, (float)(r.left + r.right) * 0.5f, (float)(r.top + r.bottom) * 0.5f,
                          rx, ry, w, color, alpha);
            else
                d_frame(dst, r, stroke, color);
        }
    } else if (arg_eq(type.p, L"line") || arg_eq(type.p, L"arrow")) {
        int x1, y1, x2, y2;
        if (!obj_int(j, op, L"x1", NULL, &x1) || !obj_int(j, op, L"y1", NULL, &y1) ||
            !obj_int(j, op, L"x2", NULL, &x2) || !obj_int(j, op, L"y2", NULL, &y2))
            ok = false;
        else if (arg_eq(type.p, L"line"))
            d_line(dst, (float)x1 + 0.5f, (float)y1 + 0.5f, (float)x2 + 0.5f, (float)y2 + 0.5f,
                   (float)stroke, color, alpha);
        else
            d_arrow(dst, (float)x1 + 0.5f, (float)y1 + 0.5f, (float)x2 + 0.5f, (float)y2 + 0.5f,
                    (float)stroke, color);
    } else if (arg_eq(type.p, L"highlight") || arg_eq(type.p, L"marker") || arg_eq(type.p, L"pen")) {
        bool marker = !arg_eq(type.p, L"pen");
        int w_val = has_stroke ? stroke : (marker ? 18 : 3);
        int a_val = has_alpha ? alpha : (marker ? 110 : 255);
        int ptok = obj_find(j, op, L"points");
        if (ptok >= 0 && j->v[ptok].type == JSON_ARRAY && j->v[ptok].count > 0) {
            int npts = j->v[ptok].count;
            float *xy = mem_alloc((size_t)npts * 2 * sizeof(float));
            if (!xy) {
                ok = false;
            } else {
                int idx = 0, el = ptok + 1;
                for (int k = 0; k < npts && ok; k++) {
                    if (el >= j->n || j->v[el].type != JSON_ARRAY || j->v[el].count < 2) {
                        ok = false;
                        break;
                    }
                    int px_tok = el + 1, py_tok = j->v[px_tok].next;
                    int pxv, pyv;
                    if (!tok_int(j, px_tok, &pxv) || !tok_int(j, py_tok, &pyv)) {
                        ok = false;
                        break;
                    }
                    xy[idx++] = (float)pxv + 0.5f;
                    xy[idx++] = (float)pyv + 0.5f;
                    el = j->v[el].next;
                }
                if (ok) {
                    if (npts == 1)
                        d_disc(dst, xy[0], xy[1], (float)w_val * 0.5f, color, a_val);
                    else
                        d_polyline(dst, xy, npts, (float)w_val, color, a_val, marker);
                }
                mem_free(xy);
            }
        } else {
            RECT r;
            if (!read_box(j, op, &r))
                ok = false;
            else
                d_fill_alpha(dst, r, color, has_alpha ? alpha : 96);
        }
    } else if (arg_eq(type.p, L"mosaic")) {
        RECT r;
        int blk = has_stroke ? stroke : 12;
        obj_int(j, op, L"block", L"strength", &blk);
        blk = CLAMPI(blk, 2, 64);
        if (!read_box(j, op, &r))
            ok = false;
        else
            d_mosaic(dst, orig_s, r, blk);
    } else if (arg_eq(type.p, L"blur")) {
        RECT r;
        int bsz = has_stroke ? stroke : 14;
        obj_int(j, op, L"radius", L"strength", &bsz);
        bsz = CLAMPI(bsz, 2, 64);
        if (!read_box(j, op, &r))
            ok = false;
        else
            d_gaussian_blur(dst, orig_s, r, bsz);
    } else if (arg_eq(type.p, L"spot")) {
        int htok = obj_find(j, op, L"holes");
        if (htok >= 0 && j->v[htok].type == JSON_ARRAY && j->v[htok].count > 0) {
            int nh = j->v[htok].count;
            RECT *hs = mem_alloc((size_t)nh * sizeof(RECT));
            if (!hs) {
                ok = false;
            } else {
                int el = htok + 1;
                for (int k = 0; k < nh && ok; k++) {
                    if (!read_box(j, el, &hs[k]))
                        ok = false;
                    el = j->v[el].next;
                }
                if (ok)
                    d_spot(dst, hs, nh);
                mem_free(hs);
            }
        } else {
            RECT r;
            if (!read_box(j, op, &r))
                ok = false;
            else
                d_spot(dst, &r, 1);
        }
    } else if (arg_eq(type.p, L"number")) {
        int x, y;
        if (!obj_int(j, op, L"x", NULL, &x) || !obj_int(j, op, L"y", NULL, &y)) {
            ok = false;
        } else {
            int num = (*next_num)++;
            obj_int(j, op, L"value", L"num", &num);
            int rad = has_stroke ? stroke : 14;
            obj_int(j, op, L"radius", NULL, &rad);
            rad = CLAMPI(rad, 6, 64);
            uint32_t fg = contrast_ink(color);
            if (!obj_color(j, op, L"text_color", &fg))
                ok = false;

            Str txt = {0};
            int txt_tok = obj_find(j, op, L"text");
            if (ok && txt_tok >= 0 && !json_string(j, txt_tok, &txt))
                ok = false;

            uint16_t op_fid = default_fid;
            if (ok && !read_op_font(j, op, default_fid, &op_fid))
                ok = false;

            if (ok && txt.n > 0 && txt.p) {
                int fsz = MAXI(10, (int)lroundf((float)rad * 1.45f));
                int fsz_tok = obj_find(j, op, L"font_size");
                if (fsz_tok >= 0 && !tok_int(j, fsz_tok, &fsz))
                    ok = false;
                fsz = CLAMPI(fsz, 8, 200);

                int max_w = 0;
                int mw_tok = obj_find(j, op, L"max_width");
                if (mw_tok >= 0 && !tok_int(j, mw_tok, &max_w))
                    ok = false;

                bool card = false;
                int card_tok = obj_find(j, op, L"card");
                if (card_tok >= 0 && !tok_bool(j, card_tok, &card))
                    ok = false;

                int bg_tok = obj_find(j, op, L"bg");
                if (bg_tok < 0)
                    bg_tok = obj_find(j, op, L"background");
                uint32_t bg_col = 0;
                bool has_bg = false;
                if (bg_tok >= 0) {
                    Str bgs = {0};
                    has_bg = json_string(j, bg_tok, &bgs) && bgs.p && parse_hex_color(bgs.p, &bg_col);
                    str_free(&bgs);
                    if (!has_bg)
                        ok = false;
                }
                int bga = 255;
                int bga_tok = obj_find(j, op, L"bg_alpha");
                if (bga_tok >= 0 && !tok_int(j, bga_tok, &bga))
                    ok = false;
                bga = CLAMPI(bga, 0, 255);

                int tx_tok = obj_find(j, op, L"tx");
                if (tx_tok < 0)
                    tx_tok = obj_find(j, op, L"text_x");
                int ty_tok = obj_find(j, op, L"ty");
                if (ty_tok < 0)
                    ty_tok = obj_find(j, op, L"text_y");
                bool has_tx = false;
                int tx = 0, ty = 0;
                if (tx_tok >= 0 || ty_tok >= 0) {
                    if (!tok_int(j, tx_tok, &tx) || !tok_int(j, ty_tok, &ty))
                        ok = false;
                    else
                        has_tx = true;
                }

                uint32_t callout_col = color;
                if (obj_find(j, op, L"callout_color") >= 0) {
                    if (!obj_color(j, op, L"callout_color", &callout_col))
                        ok = false;
                } else if (!obj_color(j, op, L"label_color", &callout_col)) {
                    ok = false;
                }
                int tstyle = read_text_style(j, op, &ok);

                if (ok) {
                    if (card && !has_bg) {
                        int luma = (int)(((callout_col >> 16) & 255u) * 3u +
                                         ((callout_col >> 8) & 255u) * 6u + (callout_col & 255u));
                        bg_col = luma > 1600 ? 0x1E293Bu : 0xFFFFFFu;
                        has_bg = true;
                    }
                    Str wrapped = {0};
                    const WCHAR *draw_txt = txt.p;
                    int draw_len = txt.n;
                    if (max_w > 0 && wrap_text_2x(img->dc, txt.p, txt.n, fsz, tstyle, op_fid, max_w, &wrapped)) {
                        draw_txt = wrapped.p;
                        draw_len = wrapped.n;
                    }
                    int packed = ov_text_pack(fsz, tstyle, op_fid);
                    RECT calc = ov_text_box(img->dc, draw_txt, draw_len, (POINT){0, 0}, packed, NULL, NULL);

                    int ital_r = (tstyle & TEXT_ITALIC) ? MAXI(2, fsz / 7) : 0;
                    int tw = MAXI(1, (int)(calc.right - calc.left) + ital_r);
                    int th = MAXI(fsz, (int)(calc.bottom - calc.top));
                    int pad_x = MAXI(6, (int)lroundf((float)rad * 0.72f));
                    int pad_y = MAXI(4, (int)lroundf((float)rad * 0.45f));
                    if (!has_tx) {
                        int bw = tw + pad_x * 2, bh = th + pad_y * 2;
                        int gap = MAXI(24, (int)lroundf((float)rad * 2.0f));
                        int bl = x + rad + gap;
                        if (bl + bw > img->w - 4 && x - rad - gap - bw >= 4)
                            bl = x - rad - gap - bw;
                        int bt = y - bh / 2;
                        bl = CLAMPI(bl, 4, MAXI(4, img->w - 4 - bw));
                        bt = CLAMPI(bt, 4, MAXI(4, img->h - 4 - bh));
                        tx = bl + pad_x;
                        ty = bt + pad_y;
                    }
                    RECT box = {tx - pad_x, ty - pad_y, tx + tw + pad_x, ty + th + pad_y};
                    float corner_r = CLAMPI((float)rad * 0.18f, 2.0f, 6.0f);
                    float line_w = CLAMPI((float)rad * 0.12f, 1.5f, 4.0f);

                    draw_number_connector(dst, x, y, rad, box, corner_r, line_w, color);
                    d_disc(dst, (float)x + 0.5f, (float)y + 0.5f, (float)rad, color, 255);
                    WCHAR nbuf[16];
                    wsprintfW(nbuf, L"%d", num);
                    RECT ntr = {x - rad, y - rad, x + rad + 1, y + rad + 1};
                    ov_text_draw_centered(img->dc, nbuf, -1, ntr, MAXI(8, rad * 13 / 10), TEXT_BOLD,
                                          ui_font_face(), fg);

                    if (has_bg && bga > 0)
                        ui_round_fill(dst, box, corner_r, bg_col, bga);
                    ui_round_border(dst, box, corner_r, line_w, color, 255);
                    ov_text_draw(img->dc, draw_txt, draw_len, (POINT){tx, ty}, packed, callout_col);
                    str_free(&wrapped);
                }
            } else if (ok) {
                d_disc(dst, (float)x + 0.5f, (float)y + 0.5f, (float)rad, color, 255);
                WCHAR nbuf[16];
                wsprintfW(nbuf, L"%d", num);
                RECT tr = {x - rad, y - rad, x + rad + 1, y + rad + 1};
                ov_text_draw_centered(img->dc, nbuf, -1, tr, MAXI(8, rad * 13 / 10), TEXT_BOLD,
                                      ui_font_face(), fg);
            }
            str_free(&txt);
        }
    } else if (arg_eq(type.p, L"text")) {
        int x, y;
        Str txt = {0};
        if (!obj_int(j, op, L"x", NULL, &x) || !obj_int(j, op, L"y", NULL, &y) ||
            !json_string(j, obj_find(j, op, L"text"), &txt) || !txt.n) {
            ok = false;
        } else {
            int fsz = has_stroke ? stroke : 20;
            obj_int(j, op, L"font_size", NULL, &fsz);
            fsz = CLAMPI(fsz, 8, 200);
            int tstyle = read_text_style(j, op, &ok);
            uint16_t op_fid = default_fid;
            if (!read_op_font(j, op, default_fid, &op_fid))
                ok = false;
            int max_w = 0;
            obj_int(j, op, L"max_width", NULL, &max_w);
            int bg_tok = obj_find(j, op, L"bg");
            if (bg_tok < 0)
                bg_tok = obj_find(j, op, L"background");
            uint32_t bg_col = 0;
            bool has_bg = false;
            if (bg_tok >= 0) {
                Str bgs = {0};
                has_bg = json_string(j, bg_tok, &bgs) && bgs.p && parse_hex_color(bgs.p, &bg_col);
                str_free(&bgs);
                if (!has_bg)
                    ok = false;
            }
            if (ok) {
                Str wrapped = {0};
                const WCHAR *draw_txt = txt.p;
                int draw_len = txt.n;
                if (max_w > 0 && wrap_text_2x(img->dc, txt.p, txt.n, fsz, tstyle, op_fid, max_w, &wrapped)) {
                    draw_txt = wrapped.p;
                    draw_len = wrapped.n;
                }
                int packed = ov_text_pack(fsz, tstyle, op_fid);
                RECT calc = ov_text_box(img->dc, draw_txt, draw_len, (POINT){x, y}, packed, NULL, NULL);

                int ital_r = (tstyle & TEXT_ITALIC) ? MAXI(2, fsz / 7) : 0;
                if (has_bg) {
                    int bga = 200;
                    obj_int(j, op, L"bg_alpha", NULL, &bga);
                    bga = CLAMPI(bga, 0, 255);
                    RECT bgr = {calc.left - 6, calc.top - 4, calc.right + ital_r + 6, calc.bottom + 4};
                    d_fill_alpha(dst, bgr, bg_col, bga);
                }
                ov_text_draw(img->dc, draw_txt, draw_len, (POINT){x, y}, packed, color);
                str_free(&wrapped);
            }
        }
        str_free(&txt);
    } else {
        ok = false;
    }

    str_free(&type);
    return ok;
}

static bool parse_beautify_json(const Json *j, int obj, BeautifyPrefs *bp)
{
    int bt = obj_find(j, obj, L"beautify");
    if (bt < 0)
        return true;
    if (j->v[bt].type == JSON_VALUE)
        return tok_bool(j, bt, &bp->enabled);
    if (j->v[bt].type == JSON_STRING) {
        Str ps = {0};
        bool ok = json_string(j, bt, &ps) && ps.p && beautify_parse_preset(ps.p, &bp->preset);
        str_free(&ps);
        if (ok)
            bp->enabled = true;
        return ok;
    }
    if (j->v[bt].type != JSON_OBJECT)
        return false;
    bp->enabled = true;
    int pt = obj_find(j, bt, L"preset");
    if (pt >= 0) {
        Str ps = {0};
        bool ok = json_string(j, pt, &ps) && ps.p && beautify_parse_preset(ps.p, &bp->preset);
        str_free(&ps);
        if (!ok)
            return false;
    }
    int pd = obj_find(j, bt, L"padding");
    if (pd >= 0) {
        Str pds = {0};
        bool ok = json_string(j, pd, &pds) && pds.p && beautify_parse_padding(pds.p, &bp->padding);
        str_free(&pds);
        if (!ok)
            return false;
    }
    int ft = obj_find(j, bt, L"frame");
    if (ft >= 0) {
        Str fs = {0};
        bool ok = json_string(j, ft, &fs) && fs.p && beautify_parse_frame(fs.p, &bp->frame);
        str_free(&fs);
        if (!ok)
            return false;
    }
    int st = obj_find(j, bt, L"shadow");
    if (st >= 0 && !tok_bool(j, st, &bp->shadow))
        return false;
    int rt = obj_find(j, bt, L"round");
    if (rt >= 0 && !tok_bool(j, rt, &bp->round))
        return false;
    return true;
}

int annotate_cli_main(int argc, WCHAR **argv)
{
    bool json = false, bad = argc < 5;
    bool cli_has_beautify = false, cli_has_pad = false, cli_has_frame = false, bad_beautify = false;
    int cli_preset = BEAUTIFY_BG_OCEAN, cli_pad = BEAUTIFY_PAD_COMPACT, cli_frame = BEAUTIFY_FRAME_NONE;
    for (int i = 5; i < argc; i++) {
        if (arg_eq(argv[i], L"--json") && !json) {
            json = true;
        } else if (arg_eq(argv[i], L"--beautify") && !cli_has_beautify && i + 1 < argc) {
            cli_has_beautify = true;
            if (!beautify_parse_preset(argv[++i], &cli_preset))
                bad_beautify = true;
        } else if (arg_eq(argv[i], L"--beautify-pad") && !cli_has_pad && i + 1 < argc) {
            cli_has_pad = true;
            if (!beautify_parse_padding(argv[++i], &cli_pad))
                bad_beautify = true;
        } else if (arg_eq(argv[i], L"--beautify-frame") && !cli_has_frame && i + 1 < argc) {
            cli_has_frame = true;
            if (!beautify_parse_frame(argv[++i], &cli_frame))
                bad_beautify = true;
        } else {
            bad = true;
        }
    }
    if (bad_beautify) {
        ann_err(json, EXIT_USAGE, L"usage", T(ERR_BEAUTIFY));
        return EXIT_USAGE;
    }
    if (bad) {
        ann_err(json, EXIT_USAGE, L"usage", L"Invalid --annotate arguments\n");
        return EXIT_USAGE;
    }

    Config cfg;
    config_load(&cfg);
    BeautifyPrefs bp = cfg.beautify;
    bp.enabled = false;

    WCHAR *spec_text = NULL;
    Json j = {0};
    int ops = -1, count = 0;
    if (arg_eq(argv[3], L"-")) {
        if (!cli_has_beautify) {
            ann_err(json, EXIT_USAGE, L"usage", T(ERR_OPT_CONFLICT));
            return EXIT_USAGE;
        }
    } else {
        if (!read_utf8_file(argv[3], &spec_text)) {
            ann_err(json, EXIT_USAGE, L"bad_spec", T(ERR_BAD_SPEC));
            return EXIT_USAGE;
        }
        if (!json_parse(&j, spec_text) || j.n <= 0) {
            mem_free(spec_text);
            ann_err(json, EXIT_USAGE, L"bad_spec", T(ERR_BAD_SPEC));
            return EXIT_USAGE;
        }
        if (j.v[0].type == JSON_ARRAY) {
            ops = 0;
        } else if (j.v[0].type == JSON_OBJECT) {
            if (!parse_beautify_json(&j, 0, &bp)) {
                json_free(&j);
                mem_free(spec_text);
                ann_err(json, EXIT_USAGE, L"usage", T(ERR_BEAUTIFY));
                return EXIT_USAGE;
            }
            ops = obj_find(&j, 0, L"ops");
        }
        bool has_ops = ops >= 0;
        if ((has_ops && j.v[ops].type != JSON_ARRAY) || (!has_ops && !(bp.enabled || cli_has_beautify))) {
            json_free(&j);
            mem_free(spec_text);
            ann_err(json, EXIT_USAGE, L"bad_spec", T(ERR_BAD_SPEC));
            return EXIT_USAGE;
        }
        if (has_ops)
            count = j.v[ops].count;
    }

    if ((cli_has_pad || cli_has_frame) && !cli_has_beautify && !bp.enabled) {
        json_free(&j);
        mem_free(spec_text);
        ann_err(json, EXIT_USAGE, L"usage", T(ERR_OPT_CONFLICT));
        return EXIT_USAGE;
    }
    if (cli_has_beautify) {
        bp.enabled = true;
        bp.preset = cli_preset;
    }
    if (cli_has_pad)
        bp.padding = cli_pad;
    if (cli_has_frame)
        bp.frame = cli_frame;

    Img img;
    if (!image_load(argv[2], &img)) {
        json_free(&j);
        mem_free(spec_text);
        Str msg = {0};
        str_addf(&msg, T(ERR_READ_IMAGE), argv[2]);
        ann_err(json, EXIT_FAIL, L"read_image", msg.p ? msg.p : L"");
        str_free(&msg);
        return EXIT_FAIL;
    }
    int iw = img.w, ih = img.h;
    size_t npx = (size_t)iw * (size_t)ih;
    uint32_t *orig_px = count > 0 ? mem_alloc(npx * 4) : NULL;
    if (orig_px)
        memcpy(orig_px, img.px, npx * 4);

    Surf dst = surf_img(&img, 0, 0);
    Surf orig_s = orig_px ? (Surf){orig_px, iw, 0, 0, {0, 0, iw, ih}} : dst;

    uint16_t default_fid = count > 0 ? annot_font_intern(cfg.anno.text_font) : 0;

    int el = count > 0 ? ops + 1 : 0;
    int next_num = 1;
    for (int i = 0; i < count; i++) {
        if (!apply_op(&j, el, &img, &dst, &orig_s, &next_num, default_fid)) {
            ov_text_free();
            mem_free(orig_px);
            img_destroy(&img);
            json_free(&j);
            mem_free(spec_text);
            ann_err(json, EXIT_USAGE, L"bad_spec", T(ERR_BAD_SPEC));
            return EXIT_USAGE;
        }
        el = j.v[el].next;
    }
    if (count > 0)
        ov_text_free();
    mem_free(orig_px);
    json_free(&j);
    mem_free(spec_text);

    GdiFlush();
    for (size_t i = 0; i < npx; i++)
        img.px[i] |= 0xFF000000u;

    bool has_alpha = false;
    if (bp.enabled) {
        Img bout = {0};
        if (!beautify_apply(img.px, iw, iw, ih, &bp, &bout, &has_alpha)) {
            img_destroy(&img);
            ann_err(json, EXIT_FAIL, L"beautify_failed", T(NO_MEMORY));
            return EXIT_FAIL;
        }
        img_destroy(&img);
        img = bout;
        iw = img.w;
        ih = img.h;
    }

    bool saved = has_alpha ? image_save_rgba(argv[4], img.px, iw, iw, ih)
                           : image_save(argv[4], img.px, iw, iw, ih);
    img_destroy(&img);
    if (!saved) {
        Str msg = {0};
        str_addf(&msg, T(SAVE_FAILED), argv[4]);
        ann_err(json, EXIT_FAIL, L"save_failed", msg.p ? msg.p : L"");
        str_free(&msg);
        return EXIT_FAIL;
    }
    if (json) {
        Str out = {0};
        str_add(&out, L"{\"ok\":true,\"path\":");
        str_add_json(&out, argv[4]);
        str_addf(&out, L",\"applied\":%d,\"width\":%d,\"height\":%d}\n", count, iw, ih);
        ann_write_utf8(out.p, out.n);
        str_free(&out);
    } else {
        Str m = {0};
        str_addf(&m, T(ANNOTATE_DONE), count, argv[4]);
        ann_write_utf8(m.p, m.n);
        str_free(&m);
    }
    return EXIT_OK;
}
