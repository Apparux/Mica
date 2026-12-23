/* Cases of check_shared: recognized text, languages, JSON, characters. */
#include "shared_cases.h"
#include "shared/draw/draw.h"
#include "shared/ocr/pin_text.h"
#include "shared/ocr/pp_ocr.h"
#include "shared/ocr/privacy.h"
#include "shared/platform.h"
#include "shared/text/json.h"
#include "shared/text/lang_detect.h"
#include "shared/text/para.h"

static void hash_str(Hash *h, Str *s)
{
    if (s->p)
        hash_text(h, s->p, s->n);
    hash_int(h, s->n);
    str_free(s);
}

/* ---- a page of recognized lines: a heading, two columns, a price list ---- */

enum { PAGE_W = 640, PAGE_H = 480 };

static void add_line(OcrOut *o, const WCHAR *text, int x, int y, int height)
{
    OcrLine *l = &o->line[o->n++];
    int len = (int)u16_len(text), w = 0;
    for (int i = 0; i < len; i++)
        w += ocr_cjk_letter(text[i]) ? height : height / 2;
    *l = (OcrLine){.rc = {x, y, x + w, y + height}, .score = .9f, .text = o->chars.n, .len = len};
    ocr_horizontal_quad(l);
    str_add(&o->chars, text);
    for (int i = 0; i < len; i++) {
        WCHAR at = (WCHAR)((2 * i + 1) * 65535 / (2 * len));
        str_addn(&o->centers, &at, 1);
    }
}

static void make_page(OcrOut *o)
{
    static const WCHAR *const cells[][3] = {{u"苹果", u"12.50", u"3"}, {u"香蕉", u"8.00", u"12"}, {u"Total", u"133.50", u"15"}};
    *o = (OcrOut){.line = mem_alloc(32 * sizeof(OcrLine))};
    if (!o->line)
        return;
    for (int r = 2; r >= 0; r--)
        for (int c = 0; c < 3; c++)
            add_line(o, cells[r][c], 60 + c * 160, 320 + r * 34, 18);
    add_line(o, u"right column, first line", 340, 80, 16);
    add_line(o, u"and its second one", 340, 102, 16);
    add_line(o, u"A heading over both columns", 60, 24, 26);
    add_line(o, u"左边一栏的第一行文字", 60, 80, 16);
    add_line(o, u"第二行，还没有写完", 60, 102, 16);
    add_line(o, u"电话 13800138000，邮箱 someone@example.org", 60, 180, 16);
}

static void lines(Hash *h)
{
    OcrOut o;
    make_page(&o);
    if (o.line && ocr_arrange(&o)) {
        for (int i = 0; i < o.n; i++) {
            hash_rect(h, o.line[i].rc);
            hash_int(h, o.line[i].row);
        }
        Str s = {0};
        ocr_text(&o, u' ', &s);
        hash_str(h, &s);
        hash_int(h, ocr_table(&o, NULL, 0, PAGE_W, PAGE_H, &s));
        hash_str(h, &s);
    }
    ocr_free(&o);
    OcrBand b;
    for (int at = 0; (at = ocr_bands(1200, 30000, at, &b)) >= 0;)
        hash_int(h, (int64_t)b.y0 << 32 | b.y1 | (int64_t)b.from << 16 | b.to);
}

static void live_text(Hash *h)
{
    OcrOut o;
    size_t size = 0;
    make_page(&o);
    PinOcrWire *wire = o.line && ocr_arrange(&o) ? pin_text_pack(5, &o, &size) : NULL;
    PinText *t = wire ? pin_text_from_wire(wire, size) : NULL;
    Dice d = {606060};
    for (int i = 0; t && i < 200; i++) {
        float x = part(&d, 0, PAGE_W), y = part(&d, 0, PAGE_H);
        PinPos a = {0, 0}, b = {0, 0};
        hash_int(h, pin_text_hit(t, x, y));
        hash_int(h, pin_text_locate(t, x, y, true, &a));
        hash_int(h, pin_text_word_range(t, x, y, &a, &b));
        pin_text_select(t, a, i & 1 ? b : (PinPos){between(&d, 0, 5), 1});
        Str s = {0};
        pin_text_copy_sel(t, &s);
        hash_str(h, &s);
        hash_rect(h, pin_text_sel_bounds(t));
    }
    pin_text_free(t);
    mem_free(wire);
    ocr_free(&o);
}

/* The lines as gray bars with a little texture, enough to be told from the page. */
static bool paint_lines(Img *im, const OcrOut *o)
{
    if (!img_create(im, PAGE_W, PAGE_H))
        return false;
    Surf s = surf_img(im, 0, 0);
    Dice d = {202020};
    d_fill(&s, s.clip, 0xF4F4F4);
    d_fill(&s, (RECT){10, 78, 50, 118}, 0x4080C0); /* an avatar */
    for (int i = 0; i < o->n; i++) {
        RECT r = o->line[i].rc;
        for (int x = r.left; x < r.right; x += 6) {
            int cut = between(&d, 0, 5);
            d_fill(&s, (RECT){x, r.top + cut, x + 4, r.bottom - cut / 2}, i % 3 ? 0x222222 : 0x883322);
        }
    }
    return true;
}

static void privacy(Hash *h)
{
    OcrOut o;
    Img im = {0};
    PrivacyMasks *m = mem_alloc(sizeof *m);
    make_page(&o);
    if (m && o.line && ocr_arrange(&o) && paint_lines(&im, &o))
        for (int whole = 0; whole < 2; whole++) {
            int n = privacy_detect(&im, &o, whole, m);
            hash_int(h, n);
            for (int i = 0; i < n; i++)
                hash_rect(h, m->rect[i]);
        }
    img_destroy(&im);
    ocr_free(&o);
    mem_free(m);
}

static void paragraphs(Hash *h)
{
    OcrOut o;
    Img im = {0};
    ParaWork w = {0};
    make_page(&o);
    if (o.line && ocr_arrange(&o) && paint_lines(&im, &o) && para_open(&w, &o)) {
        hash_int(h, w.e);
        if (w.e && para_inputs(&w, &im, NULL, NULL)) {
            for (int i = 0; i < 3 * w.n; i++)
                hash_about(h, w.node[i]);
            for (int i = 0; i < w.e; i++) {
                hash_int(h, w.index[i] << 16 | w.index[w.e + i]);
                for (int k = 0; k < 24; k++)
                    hash_about(h, w.geometry[24 * i + k]);
                for (int k = 0; k < 6; k++)
                    hash_about(h, w.style[6 * i + k]);
                for (int k = 0; k < 7; k++)
                    hash_about(h, w.layout[7 * i + k]);
                w.logits[i] = (float)((i * 37) % 11) - 5.f; /* instead of the network */
            }
        }
        int ids[32];
        para_ids(&w, ids);
        for (int i = 0; i < w.n; i++)
            hash_int(h, ids[i]);
    }
    para_close(&w);
    img_destroy(&im);
    ocr_free(&o);
}

/* PP-OCR without its networks: a made-up detector map with the lines in it, made-up answers. */
static void pp_ocr(Hash *h)
{
    static const char dict_text[] = "a\nb\nc\n\xE6\x96\x87\n\xE5\xAD\x97\n1\n2\n";
    OcrOut o;
    Img im = {0};
    PpDetIn in = {0};
    PpDict dict = {0};
    PpScratch sc = {0};
    PpBox *box = mem_alloc(PP_MAX_BOXES * sizeof *box);
    make_page(&o);
    if (box && o.line && paint_lines(&im, &o) && pp_dict_open(&dict, dict_text) &&
        pp_det_input(im.px, im.w, im.w, im.h, pp_det_scale(im.w, im.h, 1.5f), &in)) {
        hash_int(h, (int64_t)in.W << 32 | in.H);
        for (int i = 0; i < 3 * in.W * in.H; i += 7)
            hash_about(h, in.t[i]);
        float *map = mem_alloc((size_t)in.W * in.H * sizeof *map);
        for (int i = 0; map && i < o.n; i++) {
            RECT r = o.line[i].rc;
            for (int y = (int)((float)r.top * in.scale) + 2; y < (int)((float)r.bottom * in.scale) - 2; y++)
                for (int x = (int)((float)r.left * in.scale); x < (int)((float)r.right * in.scale); x++)
                    map[(size_t)(y + PP_DET_PAD) * in.W + x + PP_DET_PAD] = .9f - (float)((x + y) % 4) * .05f;
        }
        int n = map ? pp_det_boxes(map, &in, im.w, im.h, box) : 0;
        hash_int(h, n);
        OcrOut read = {.line = mem_alloc((size_t)(n + 1) * sizeof(OcrLine))};
        for (int i = 0; read.line && i < n; i++) {
            enum { C = 9 };
            int width = 0;
            float answer[40 * C];
            OcrLine ln = {0};
            hash_rect(h, (RECT){box[i].l, box[i].t, box[i].r, box[i].b});
            hash_about(h, box[i].score);
            const float *t = pp_rec_input(&sc, im.px, im.w, &box[i], &width);
            for (int k = 0; t && k < 3 * PP_REC_H * width; k += 11)
                hash_about(h, t[k]);
            int steps = MINI(40, width / 8);
            for (int k = 0; k < steps * C; k++)
                answer[k] = k % C == (k / C * 5 + i) % C ? .92f : .01f;
            if (pp_rec_text(&sc, &dict, &box[i], answer, steps, C, true, &ln))
                pp_rec_keep(&sc, &ln, true, &read);
        }
        hash_int(h, read.n);
        hash_text(h, read.chars.p, read.chars.n);
        hash_text(h, read.centers.p, read.centers.n);
        ocr_free(&read);
        mem_free(map);
        mem_free(in.t);
    }
    pp_scratch_free(&sc);
    pp_dict_free(&dict);
    img_destroy(&im);
    ocr_free(&o);
    mem_free(box);
}

/* ---- texts ---- */

static void languages(Hash *h)
{
    static const WCHAR *const texts[] = {
        u"The quick brown fox jumps over the lazy dog", u"Der schnelle Fuchs und die Katze sind nicht hier",
        u"Le renard est dans le jardin avec les enfants", u"El perro no está en la casa de los niños",
        u"Привет, как дела сегодня?", u"こんにちは、元気ですか", u"안녕하세요 반갑습니다", u"这个软件的设置保存在这里",
        u"這個軟體的設定儲存在這裡", u"你好", u"12345 !!", u""};
    for (int i = 0; i < COUNTOF(texts); i++) {
        const WCHAR *found = lang_detect(texts[i], u"zh-CN"), *detected = NULL;
        WCHAR from[32], to[32];
        bool flipped = false;
        hash_text(h, found ? found : u"-", (int)u16_len(found ? found : u"-"));
        lang_resolve(texts[i], u"auto", i & 1 ? u"en" : u"zh-CN", true, u"zh-CN", from, to, &detected, &flipped);
        hash_text(h, from, (int)u16_len(from));
        hash_text(h, to, (int)u16_len(to));
        hash_int(h, flipped);
    }
}

static void json(Hash *h)
{
    static const WCHAR *const texts[] = {
        u"{\"a\":[1,2,{\"b\":\"x\\u4e2d\\n\"}],\"text\":\"${text}\",\"to\":\"${target}\"}", u"{\"a\":", u"[]", u"{\"a\":1,}",
        u"\"\\ud83d\\ude00\""};
    for (int i = 0; i < COUNTOF(texts); i++) {
        Json j = {0};
        bool ok = json_parse(&j, texts[i]);
        hash_int(h, ok);
        if (ok) {
            Str s = {0};
            int at = json_pointer(&j, u"/a/2/b");
            hash_int(h, at);
            if (at >= 0 && json_string(&j, at, &s))
                hash_str(h, &s);
            str_free(&s);
            hash_int(h, json_template(&j, u"say \"hi\"", u"en", u"fr", u"m", &s));
            hash_str(h, &s);
        }
        json_free(&j);
    }
    Str s = {0};
    str_add_json(&s, u"tab\t中\"\\");
    str_add_int(&s, -2147483647 - 1);
    hash_str(h, &s);
}

static void utf8(Hash *h)
{
    static const char *const texts[] = {"plain", "\xE4\xB8\xAD\xE6\x96\x87 \xF0\x9F\x98\x80", "\xC0\x80", "\xED\xA0\x80", "\xE4\xB8"};
    for (int i = 0; i < COUNTOF(texts); i++) {
        WCHAR out[32];
        int n = u16_from_utf8((const uint8_t *)texts[i], (int)strlen(texts[i]), out);
        hash_int(h, n);
        hash_text(h, out, MAXI(n, 0));
    }
}

static void codepages(Hash *h)
{
    static const struct {
        int page;
        const char *bytes;
    } texts[] = {{932, "\x93\xFA\x96\x7B\x8C\xEA \xB1"}, {936, "\xBD\xD8\xCD\xBC ok"}, {949, "\xC7\xD1\xB1\xB9"}, {936, "\xFF\xFF"}};
    for (int i = 0; i < COUNTOF(texts); i++) {
        WCHAR out[32];
        int n = text_from_codepage(texts[i].page, (const uint8_t *)texts[i].bytes, (int)strlen(texts[i].bytes), out, 32);
        hash_int(h, n);
        hash_text(h, out, MAXI(n, 0));
    }
}

static void memory(Hash *h)
{
    uint8_t *p = NULL;
    for (size_t n = 1; n < 100000; n = n * 3 + 1) {
        size_t was = n / 3;
        p = mem_grow(p, n);
        if (!p)
            return;
        bool zero = !((uintptr_t)p & 15);
        for (size_t i = was; i < n; i++)
            zero = zero && !p[i];
        memset(p, 0xA5, n);
        hash_int(h, zero);
    }
    mem_free(p);
    size_t room = (size_t)64 << 20;
    uint8_t *big = mem_reserve(room);
    hash_int(h, big && mem_commit(big, 100000) && !big[99999] && mem_commit(big, 5000000) && !big[4999999]);
    mem_release(big, room);
    Img im;
    hash_int(h, img_create(&im, 0, 5));
    hash_int(h, img_create(&im, 1 << 15, 1 << 14));
}

/* What a character is comes from the system on Windows and from char_tables.h elsewhere. */
static void spaces(Hash *h)
{
    for (unsigned c = 0; c < 0x10000; c++)
        if (ch_space((WCHAR)c))
            hash_int(h, c);
}
static void letters(Hash *h)
{
    for (unsigned c = 0; c < 0x10000; c++)
        if (ch_alnum((WCHAR)c))
            hash_int(h, c);
}
static void han(Hash *h)
{
    for (unsigned c = 0x4E00; c < 0xA000; c++) {
        WCHAR one = (WCHAR)c;
        int script = text_han_script(&one, 1);
        if (script)
            hash_int(h, (int64_t)script * 0x10000 + c);
    }
}

const SharedCase kTextCases[] = {
    {"ocr_lines", lines}, {"ocr_live_text", live_text}, {"ocr_privacy", privacy}, {"ocr_paragraphs", paragraphs},
    {"ocr_pp", pp_ocr}, {"text_languages", languages}, {"text_json", json}, {"text_utf8", utf8},
    {"text_codepages", codepages}, {"base_memory", memory}, {"system_spaces", spaces}, {"system_letters", letters},
    {"system_han", han}, {NULL, NULL},
};
