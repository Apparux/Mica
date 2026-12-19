/* Silent background QR detection and dynamic context-menu actions for pinned images. */
#include "pin/pin.h"
#include "pin/pin_internal.h"
#include "core/lang.h"
#include "image/image.h"

#define PIN_QR_MIN_PX 24

typedef struct {
    volatile LONG refs;
    volatile LONG cancel;
    int pin_id;
    uint32_t gen;
    QrGraySnap snap;
    HWND daemon;
} PinQrJob;

typedef struct PinQrDone {
    int pin_id;
    uint32_t gen;
    QrResult res;
    struct PinQrDone *next;
} PinQrDone;

static SRWLOCK g_qr_lock;
static PinQrDone *g_qr_done;

static void job_release(PinQrJob *j)
{
    if (!j)
        return;
    if (InterlockedDecrement(&j->refs) == 0) {
        qr_gray_snap_free(&j->snap);
        mem_free(j);
    }
}

static void cancel_pin_job(Pin *p)
{
    if (!p || !p->qr_job)
        return;
    PinQrJob *j = (PinQrJob *)p->qr_job;
    p->qr_job = NULL;
    InterlockedExchange(&j->cancel, 1);
    job_release(j);
}

static void purge_done_queue(int pin_id)
{
    PinQrDone *drop = NULL;
    AcquireSRWLockExclusive(&g_qr_lock);
    PinQrDone **pp = &g_qr_done;
    while (*pp) {
        PinQrDone *cur = *pp;
        if (pin_id < 0 || cur->pin_id == pin_id) {
            *pp = cur->next;
            cur->next = drop;
            drop = cur;
        } else {
            pp = &cur->next;
        }
    }
    ReleaseSRWLockExclusive(&g_qr_lock);
    while (drop) {
        PinQrDone *next = drop->next;
        qr_result_free(&drop->res);
        mem_free(drop);
        drop = next;
    }
}

static void CALLBACK pin_qr_worker(PTP_CALLBACK_INSTANCE inst, void *ctx)
{
    (void)inst;
    PinQrJob *j = (PinQrJob *)ctx;
    QrResult res = {0};
    if (!InterlockedCompareExchange(&j->cancel, 0, 0))
        qr_scan_gray(&j->snap, &j->cancel, QR_MAX_ITEMS, &res);
    if (!InterlockedCompareExchange(&j->cancel, 0, 0)) {
        PinQrDone *node = mem_alloc(sizeof *node);
        if (node) {
            node->pin_id = j->pin_id;
            node->gen = j->gen;
            node->res = res;
            res = (QrResult){0};
            AcquireSRWLockExclusive(&g_qr_lock);
            node->next = g_qr_done;
            g_qr_done = node;
            ReleaseSRWLockExclusive(&g_qr_lock);
            if (j->daemon)
                PostMessageW(j->daemon, WM_APP_QR_READY, QR_DRAIN_PIN, 0);
        }
    }
    qr_result_free(&res);
    job_release(j);
}

static void submit_scan(Pin *p)
{
    if (!p)
        return;
    cancel_pin_job(p);
    if (!g_pin.qr_enabled || !p->img.px || p->img.w < PIN_QR_MIN_PX || p->img.h < PIN_QR_MIN_PX)
        return;
    PinQrJob *j = mem_alloc(sizeof *j);
    if (!j)
        return;
    if (!qr_gray_snap_bgra(p->img.px, p->img.w, p->img.w, p->img.h, &j->snap)) {
        mem_free(j);
        return;
    }
    j->refs = 2;
    j->pin_id = p->id;
    j->gen = p->qr_gen;
    j->daemon = g_pin.daemon;
    p->qr_job = j;
    if (!TrySubmitThreadpoolCallback(pin_qr_worker, j, NULL)) {
        p->qr_job = NULL;
        j->refs = 1;
        job_release(j);
    }
}

void pin_qr_seed_clear(void)
{
    qr_result_free(&g_pin.seed_qr);
    g_pin.seed_qr_valid = false;
    g_pin.seed_qr_w = g_pin.seed_qr_h = 0;
}

void pin_seed_next_qr(QrResult *res, bool scanned, int w, int h)
{
    pin_qr_seed_clear();
    if (!g_pin.qr_enabled || !scanned || w <= 0 || h <= 0) {
        if (res)
            qr_result_free(res);
        return;
    }
    if (res) {
        g_pin.seed_qr = *res;
        *res = (QrResult){0};
    }
    g_pin.seed_qr_valid = true;
    g_pin.seed_qr_w = w;
    g_pin.seed_qr_h = h;
}

void pin_qr_init(Pin *p, bool allow_seed)
{
    if (!p)
        return;
    p->qr_gen = 1;
    if (g_pin.seed_qr_valid) {
        QrResult seed = g_pin.seed_qr;
        int sw = g_pin.seed_qr_w, sh = g_pin.seed_qr_h;
        g_pin.seed_qr = (QrResult){0};
        g_pin.seed_qr_valid = false;
        g_pin.seed_qr_w = g_pin.seed_qr_h = 0;
        if (g_pin.qr_enabled && allow_seed && p->img.w == sw && p->img.h == sh) {
            p->qr = seed;
            p->qr_scanned = true;
            return;
        }
        qr_result_free(&seed);
    }
    submit_scan(p);
}

void pin_qr_free(Pin *p)
{
    if (!p)
        return;
    cancel_pin_job(p);
    qr_result_free(&p->qr);
    p->qr_scanned = false;
    purge_done_queue(p->id);
}

void pin_qr_on_transform(Pin *p, bool mirrored)
{
    if (!p || !mirrored)
        return;
    cancel_pin_job(p);
    p->qr_gen++;
    qr_result_free(&p->qr);
    p->qr_scanned = false;
    purge_done_queue(p->id);
    submit_scan(p);
}

void pin_qr_set_enabled(bool on)
{
    if (g_pin.qr_enabled == on)
        return;
    g_pin.qr_enabled = on;
    if (!on) {
        pin_qr_seed_clear();
        for (Pin *p = g_pin.list; p; p = p->next) {
            cancel_pin_job(p);
            p->qr_gen++;
            qr_result_free(&p->qr);
            p->qr_scanned = false;
        }
        purge_done_queue(-1);
        return;
    }
    for (Pin *p = g_pin.list; p; p = p->next) {
        if (p->hwnd && !p->qr_scanned && !p->qr_job) {
            p->qr_gen++;
            submit_scan(p);
        }
    }
}

void pin_qr_drain(void)
{
    AcquireSRWLockExclusive(&g_qr_lock);
    PinQrDone *head = g_qr_done;
    g_qr_done = NULL;
    ReleaseSRWLockExclusive(&g_qr_lock);
    while (head) {
        PinQrDone *node = head;
        head = node->next;
        if (g_pin.qr_enabled) {
            for (Pin *p = g_pin.list; p; p = p->next) {
                if (p->id != node->pin_id || !p->hwnd)
                    continue;
                if (p->qr_gen == node->gen) {
                    if (p->qr_job && ((PinQrJob *)p->qr_job)->gen == node->gen) {
                        job_release((PinQrJob *)p->qr_job);
                        p->qr_job = NULL;
                    }
                    qr_result_free(&p->qr);
                    p->qr = node->res;
                    node->res = (QrResult){0};
                    p->qr_scanned = true;
                }
                break;
            }
        }
        qr_result_free(&node->res);
        mem_free(node);
    }
}

void pin_qr_shutdown(void)
{
    pin_qr_seed_clear();
    purge_done_queue(-1);
}

static void format_menu_label(WCHAR *dst, int cap, const WCHAR *prefix, const WCHAR *preview)
{
    if (cap <= 0)
        return;
    int o = 0;
    for (int i = 0; prefix && prefix[i] && o + 1 < cap; i++) {
        if (prefix[i] == L'&' && o + 2 < cap)
            dst[o++] = L'&';
        dst[o++] = prefix[i];
    }
    if (preview && preview[0] && o + 3 < cap) {
        dst[o++] = L':';
        dst[o++] = L' ';
        int kept = 0;
        for (int i = 0; preview[i] && o + 1 < cap && kept < 36; i++) {
            if (preview[i] == L'&') {
                if (o + 2 >= cap)
                    break;
                dst[o++] = L'&';
            }
            dst[o++] = preview[i];
            kept++;
        }
        if (preview[kept] && o + 1 < cap)
            dst[o++] = 0x2026;
    }
    dst[o] = 0;
}

void pin_qr_menu_append(const Pin *p, HMENU m, int base_cmd)
{
    if (!p || !m || !g_pin.qr_enabled || p->qr.count <= 0 || !p->qr.items)
        return;
    if (p->qr.count == 1) {
        const QrItem *it = &p->qr.items[0];
        AppendMenuW(m, MF_STRING, (UINT_PTR)base_cmd, it->is_barcode ? T(PM_BAR_COPY) : T(PM_QR_COPY));
        if (it->kind == QR_KIND_URL && it->payload && qr_format_open_url(it->payload, NULL, 0))
            AppendMenuW(m, MF_STRING, (UINT_PTR)(base_cmd + 1), it->is_barcode ? T(PM_BAR_OPEN) : T(PM_QR_OPEN));
        return;
    }
    HMENU sub = CreatePopupMenu();
    if (!sub)
        return;
    bool has_bar = false;
    for (int i = 0; i < p->qr.count; i++) {
        const QrItem *it = &p->qr.items[i];
        if (it->is_barcode)
            has_bar = true;
        if (i > 0)
            AppendMenuW(sub, MF_SEPARATOR, 0, NULL);
        WCHAR line[160];
        format_menu_label(line, COUNTOF(line), it->is_barcode ? T(PM_BAR_COPY) : T(PM_QR_COPY), it->preview);
        AppendMenuW(sub, MF_STRING, (UINT_PTR)(base_cmd + i * 2), line);
        if (it->kind == QR_KIND_URL && it->payload && qr_format_open_url(it->payload, NULL, 0))
            AppendMenuW(sub, MF_STRING, (UINT_PTR)(base_cmd + i * 2 + 1),
                        it->is_barcode ? T(PM_BAR_OPEN) : T(PM_QR_OPEN));
    }
    WCHAR title[64];
    wsprintfW(title, has_bar ? T(PM_CODE_MENU) : T(PM_QR_MENU), p->qr.count);
    if (!AppendMenuW(m, MF_POPUP, (UINT_PTR)sub, title))
        DestroyMenu(sub);
}

bool pin_qr_menu_exec(Pin *p, int cmd, int base_cmd)
{
    if (!p || cmd < base_cmd || p->qr.count <= 0 || !p->qr.items)
        return false;
    int off = cmd - base_cmd;
    int idx = off / 2, act = off % 2;
    if (idx < 0 || idx >= p->qr.count)
        return false;
    const QrItem *it = &p->qr.items[idx];
    if (!it->payload)
        return true;
    if (act == 0) {
        bool ok = clip_put_text(g_pin.daemon, it->payload);
        if (p->hwnd)
            pin_flash_label(p, ok ? (it->is_barcode ? T(PIN_COPIED) : T(QR_COPIED)) : T(COPY_FAILED));
        return true;
    }
    if (act == 1 && it->kind == QR_KIND_URL) {
        WCHAR *url = mem_alloc(2056 * sizeof(WCHAR));
        if (url && qr_format_open_url(it->payload, url, 2056)) {
            shell_open(url, NULL);
            mem_free(url);
            return true;
        }
        mem_free(url);
    }
    return false;
}
