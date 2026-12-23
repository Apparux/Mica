/* Geometry and colors of sequence numbers and their text boxes. See anno.h. */
#include "anno.h"
#include <math.h>

static int color_luma(uint32_t color)
{
    return (int)(((color >> 16) & 255u) * 3u + ((color >> 8) & 255u) * 6u + (color & 255u));
}

uint32_t ov_num_ink(uint32_t color)
{
    return color_luma(color) > 1600 ? 0x000000u : 0xFFFFFFu;
}

uint32_t ov_num_card_bg(uint32_t color)
{
    return color_luma(color) > 1600 ? 0x1E293Bu : 0xFFFFFFu;
}

int ov_num_font_px(int r)
{
    return MAXI(10, (int)lroundf((float)r * 1.45f));
}

void ov_num_box_pad(int r, int *out_px, int *out_py)
{
    *out_px = MAXI(6, (int)lroundf((float)r * 0.72f));
    *out_py = MAXI(4, (int)lroundf((float)r * 0.45f));
}

float ov_num_line_w(int r)
{
    float w = (float)r * 0.12f;
    return w < 1.5f ? 1.5f : w > 4.0f ? 4.0f : w;
}

float ov_num_corner_r(int r)
{
    float c = (float)r * 0.18f;
    return c < 2.0f ? 2.0f : c > 6.0f ? 6.0f : c;
}

/* Nearest point on the rounded border center-line of `box` from circle center `c`. */
bool ov_num_connector_endpoints(POINT c, int r, RECT box, float *sx, float *sy, float *qx, float *qy)
{
    float cx = (float)c.x + 0.5f, cy = (float)c.y + 0.5f;
    float hw = (float)(box.right - box.left) * 0.5f;
    float hh = (float)(box.bottom - box.top) * 0.5f;
    if (hw <= 0.f || hh <= 0.f)
        return false;
    float bcx = (float)box.left + hw, bcy = (float)box.top + hh;
    float cr = ov_num_corner_r(r);
    if (cr > hw) cr = hw;
    if (cr > hh) cr = hh;
    float lw = ov_num_line_w(r);
    float ix = hw - cr, iy = hh - cr;
    float relx = cx - bcx, rely = cy - bcy;
    float kx = relx < -ix ? -ix : relx > ix ? ix : relx;
    float ky = rely < -iy ? -iy : rely > iy ? iy : rely;
    float vx = relx - kx, vy = rely - ky;
    float vlen = __builtin_sqrtf(vx * vx + vy * vy);
    if (vlen <= cr)
        return false;

    float target_r = cr - lw * 0.5f;
    if (target_r < 0.f) target_r = 0.f;
    float px = bcx + kx + vx * (target_r / vlen);
    float py = bcy + ky + vy * (target_r / vlen);
    float dx = px - cx, dy = py - cy;
    float dist = __builtin_sqrtf(dx * dx + dy * dy);
    if (dist <= (float)r + 0.5f)
        return false;

    float start_r = (float)r > 0.5f ? (float)r - 0.5f : 0.f;
    *sx = cx + dx * (start_r / dist);
    *sy = cy + dy * (start_r / dist);
    *qx = px;
    *qy = py;
    return true;
}

float ov_num_line_distance(POINT p, float ax, float ay, float bx, float by)
{
    float px = (float)p.x + 0.5f, py = (float)p.y + 0.5f;
    float vx = bx - ax, vy = by - ay, l2 = vx * vx + vy * vy;
    float t = l2 > 0.f ? ((px - ax) * vx + (py - ay) * vy) / l2 : 0.f;
    if (t < 0.f) t = 0.f;
    else if (t > 1.f) t = 1.f;
    float dx = ax + t * vx - px, dy = ay + t * vy - py;
    return __builtin_sqrtf(dx * dx + dy * dy);
}
