/* Recognized lines put into reading order, joined and written out. */
#include "ocr_lines.h"
HOT_FILE

#define BAND_AREA 1500000
#define BAND_LAP 160

/* insertion sort of indices: stable, and the lists are short or nearly sorted */
static void sort_by(int *idx, int n, const float *key)
{
    for (int i = 1; i < n; i++) {
        int v = idx[i], j = i;
        for (; j > 0 && key[idx[j - 1]] > key[v]; j--)
            idx[j] = idx[j - 1];
        idx[j] = v;
    }
}

/* Reading order: top to bottom; lines that overlap by half their height are one row
 * and go left to right. Without the memory for it, false and the lines freed: their
 * rows would still be the reading threads'. */
bool ocr_arrange(OcrOut *o)
{
    int n = o->n;
    if (n < 2)
        return true;
    OcrLine *sorted = mem_alloc((size_t)n * (sizeof(OcrLine) + sizeof(int) + sizeof(float)));
    if (sorted) {
        int *idx = (int *)(sorted + n);
        float *key = (float *)(idx + n);
        for (int i = 0; i < n; i++) {
            idx[i] = i;
            key[i] = (float)(o->line[i].rc.top + o->line[i].rc.bottom);
        }
        sort_by(idx, n, key);
        int row = 0;
        for (int i = 0; i < n;) {
            const RECT *a = &o->line[idx[i]].rc;
            int top = a->top, bottom = a->bottom, j = i + 1;
            for (; j < n; j++) {
                const RECT *b = &o->line[idx[j]].rc;
                int over = MINI(bottom, b->bottom) - MAXI(top, b->top);
                if (over * 2 < MINI(bottom - top, b->bottom - b->top))
                    break;
            }
            bool columns = true;
            for (int k = i; k < j; k++) columns &= o->line[idx[k]].direction == OCR_VERTICAL;
            for (int k = i; k < j; k++)
                key[idx[k]] = columns ? -(float)o->line[idx[k]].rc.left : (float)o->line[idx[k]].rc.left;
            sort_by(idx + i, j - i, key);
            for (int k = i; k < j; k++) {
                sorted[k] = o->line[idx[k]];
                sorted[k].row = row;
                if (columns) row++;
            }
            row++;
            i = j;
        }
        memcpy(o->line, sorted, (size_t)n * sizeof(OcrLine));
        mem_free(sorted);
        return true;
    }
    ocr_free(o);
    return false;
}

int ocr_bands(int w, int h, int at, OcrBand *b)
{
    int band = CLAMPI(BAND_AREA / MAXI(w, 1), 512, 2400), y0 = at * (band - BAND_LAP);
    if (!at && h <= band + BAND_LAP) {
        *b = (OcrBand){0, h, 0, h};
        return -1;
    }
    int y1 = MINI(y0 + band, h);
    bool last = y1 == h;
    *b = (OcrBand){y0, y1, y0 ? y0 + BAND_LAP / 2 : 0, last ? h : y1 - BAND_LAP / 2};
    return last ? -1 : at + 1;
}

bool ocr_take_text(OcrOut *out, OcrLine *ln, const WCHAR *chars, const WCHAR *centers)
{
    ln->text = out->chars.n;
    str_addn(&out->chars, chars, ln->len);
    if (centers)
        str_addn(&out->centers, centers, ln->len);
    return out->chars.n == ln->text + ln->len && (!centers || out->centers.n == out->chars.n);
}

bool ocr_add_band(OcrOut *out, int *cap, const OcrBand *b, const OcrOut *part, bool locate_chars)
{
    for (int i = 0; i < part->n; i++) {
        OcrLine ln = part->line[i];
        int mid = b->y0 + (ln.rc.top + ln.rc.bottom) / 2;
        if (mid < b->from || mid >= b->to)
            continue;
        ln.rc.top += b->y0, ln.rc.bottom += b->y0;
        for (int k = 0; k < 4; k++)
            ln.quad[k].y += b->y0;
        if (!ocr_take_text(out, &ln, part->chars.p + part->line[i].text,
                           locate_chars ? part->centers.p + part->line[i].text : NULL))
            return false;
        if (out->n == *cap) {
            OcrLine *more = mem_grow(out->line, (size_t)(*cap = *cap ? *cap * 2 : 256) * sizeof(OcrLine));
            if (!more)
                return false;
            out->line = more;
        }
        out->line[out->n++] = ln;
    }
    out->ms_find += part->ms_find, out->ms_read += part->ms_read;
    return true;
}

void ocr_text(const OcrOut *o, WCHAR between, Str *s)
{
    for (int i = 0; i < o->n; i++) {
        const OcrLine *ln = &o->line[i];
        if (i)
            ln->row == o->line[i - 1].row ? str_addn(s, &between, 1) : str_addn(s, u"\r\n", 2);
        str_addn(s, o->chars.p + ln->text, ln->len);
    }
}

void ocr_free(OcrOut *o)
{
    mem_free(o->line);
    str_free(&o->chars);
    str_free(&o->centers);
    o->line = NULL;
    o->n = 0;
}
