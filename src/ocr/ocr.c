/* Text recognition with the PP-OCR models, run by ONNX Runtime. What is done around the
 * networks is in shared/ocr/pp_ocr.c.
 *
 * Nearly all the time is spent inside the networks, so every line is read by its own call,
 * several calls at once (measured: 1.6 times faster than batches). */
#include "ocr/ocr.h"
#include "ocr/ort.h"
#include "core/lang.h"
#include "shared/ocr/pp_ocr.h"
#include "shared/platform.h"

#define REC_WORKERS 8       /* at most this many threads read lines at once */

typedef struct {
    OrtSession *s;
    char *in, *out; /* names of its input and output */
} Net;

static struct {
    HMODULE dll;
    Ort o;
    OrtEnv *env;
    OrtMemoryInfo *mem;
    OrtAllocator *alloc;
    Net det, rec;
    char *chars;  /* the recognizer's characters, UTF-8, one per line */
    PpDict dict;
    int workers;  /* threads reading lines at once */
    WCHAR err[200];
} G;

const Ort *ocr_paragraph_runtime(OrtEnv **env, OrtMemoryInfo **memory)
{
    *env = G.env;
    *memory = G.mem;
    return G.env && G.mem ? &G.o : NULL;
}

const WCHAR *ocr_error(void) { return G.err; }

#ifdef OCR_PROFILE /* tests/ocr: where the detector's time goes */
double ocr_prof[6]; /* input, network, boxes */
#define PROF(i, t) (ocr_prof[i] += now_ms() - (t))
#else
#define PROF(i, t) ((void)(t))
#endif

static bool fail(const WCHAR *what)
{
    lstrcpynW(G.err, what, COUNTOF(G.err));
    return false;
}

static bool ok(OrtStatus *st)
{
    if (!st)
        return true;
    const char *m = G.o.GetErrorMessage(st);
    int i = 0;
    for (; m[i] && i < COUNTOF(G.err) - 1; i++)
        G.err[i] = (WCHAR)(unsigned char)m[i];
    G.err[i] = 0;
    G.o.ReleaseStatus(st);
    return false;
}

/* ---- the module's files ---- */

void ocr_dir(WCHAR *dir, int cap)
{
    int n = (int)GetModuleFileNameW(NULL, dir, (DWORD)cap - 8);
    while (n > 0 && dir[n - 1] != L'\\' && dir[n - 1] != L'/')
        n--;
    lstrcpyW(dir + n, L"ocr");
}

/* the first file in dir matching pattern, as a full path */
static bool find_file(const WCHAR *dir, const WCHAR *pattern, WCHAR *path, int cap)
{
    WIN32_FIND_DATAW fd;
    if (lstrlenW(dir) + lstrlenW(pattern) + 2 > cap)
        return false;
    lstrcpyW(path, dir);
    lstrcatW(path, L"\\");
    lstrcatW(path, pattern);
    HANDLE h = FindFirstFileW(path, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    FindClose(h);
    if (!wcschr(pattern, '*')) return true;
    if (lstrlenW(dir) + lstrlenW(fd.cFileName) + 2 > cap)
        return false;
    lstrcpyW(path, dir);
    lstrcatW(path, L"\\");
    lstrcatW(path, fd.cFileName);
    return true;
}

bool ocr_small_selected(void)
{
    WCHAR ini[MAX_PATH]; ini_path(ini, COUNTOF(ini));
    return GetPrivateProfileIntW(L"Mica", L"ocr_small", 0, ini) == 1;
}
bool ocr_small_installed(void)
{
    WCHAR dir[MAX_PATH * 2], path[MAX_PATH * 2];
    ocr_dir(dir, COUNTOF(dir));
    return find_file(dir, L"small\\PP-OCRv6_det_small.onnx", path, COUNTOF(path)) &&
           find_file(dir, L"small\\PP-OCRv6_rec_small.onnx", path, COUNTOF(path));
}

bool ocr_installed(void)
{
    WCHAR dir[MAX_PATH * 2], path[MAX_PATH * 2];
    ocr_dir(dir, COUNTOF(dir));
    return find_file(dir, L"onnxruntime.dll", path, COUNTOF(path)) && find_file(dir, L"*det*.onnx", path, COUNTOF(path)) &&
           find_file(dir, L"*rec*.onnx", path, COUNTOF(path));
}

static bool net_open(Net *n, const WCHAR *dir, const WCHAR *pattern, const OrtSessionOptions *opts)
{
    WCHAR path[MAX_PATH * 2];
    if (!find_file(dir, pattern, path, COUNTOF(path)))
        return fail(L"a model file is missing");
    return ok(G.o.CreateSession(G.env, path, opts, &n->s)) && ok(G.o.SessionGetInputName(n->s, 0, G.alloc, &n->in)) &&
           ok(G.o.SessionGetOutputName(n->s, 0, G.alloc, &n->out));
}

/* The two models are opened side by side: opening one takes tens of milliseconds,
 * most of what loading the module costs. */
typedef struct {
    Net *net;
    const WCHAR *dir, *pattern;
    const OrtSessionOptions *opts;
    bool good;
} Opening;

static DWORD WINAPI open_thread(void *arg)
{
    Opening *o = arg;
    o->good = net_open(o->net, o->dir, o->pattern, o->opts);
    return 0;
}

static bool nets_open(const WCHAR *dir, bool small, const OrtSessionOptions *det, const OrtSessionOptions *rec)
{
    const WCHAR *detect = L"PP-OCRv6_det_tiny.onnx", *read = L"PP-OCRv6_rec_tiny.onnx";
    WCHAR path[MAX_PATH * 2];
    if (small) {
        detect = L"small\\PP-OCRv6_det_small.onnx"; read = L"small\\PP-OCRv6_rec_small.onnx";
    } else if (!find_file(dir, detect, path, COUNTOF(path)) || !find_file(dir, read, path, COUNTOF(path))) {
        /* Earlier modules used other names and carried exactly one pair. */
        detect = L"*det*.onnx"; read = L"*rec*.onnx";
    }
    Opening r = {&G.rec, dir, read, rec, G.rec.s != NULL};
    HANDLE th = r.good ? NULL : CreateThread(NULL, 0, open_thread, &r, 0, NULL);
    bool d = G.det.s || net_open(&G.det, dir, detect, det);
    if (th) {
        WaitForSingleObject(th, INFINITE);
        CloseHandle(th);
    } else if (!r.good)
        open_thread(&r);
    return d && r.good;
}

/* the characters the recognizer knows are stored in the model itself */
static bool dict_read(void)
{
    OrtModelMetadata *meta = NULL;
    if (!ok(G.o.SessionGetModelMetadata(G.rec.s, &meta)))
        return false;
    bool got = G.chars || ok(G.o.ModelMetadataLookupCustomMetadataMap(meta, G.alloc, "character", &G.chars));
    G.o.ReleaseModelMetadata(meta);
    if (!got || !G.chars)
        return fail(L"the recognition model carries no character list");
    return pp_dict_open(&G.dict, G.chars) || fail(L"out of memory");
}

bool ocr_load(const WCHAR *dir, int threads)
{
    if (G.rec.s && G.dict.at)
        return true;
    WCHAR own[MAX_PATH * 2], path[MAX_PATH * 2];
    bool small = !dir && ocr_small_selected() && ocr_small_installed();
    if (small && !ocr_small_verified()) return fail(L"the Small OCR models failed verification");
    if (!dir) {
        if (!ocr_installed() && ocr_packed())
            ocr_unpack(); /* the first time: out of the program's own file, beside it */
        ocr_dir(own, COUNTOF(own));
        dir = own;
    }
    if (!G.dll) {
        if (!find_file(dir, L"onnxruntime.dll", path, COUNTOF(path)))
            return fail(L"the text recognition module is not installed");
        /* By full path: Windows keeps an older onnxruntime.dll of its own in System32. The Visual
         * C++ runtime it needs is looked for beside it, where the module has its own, then in
         * System32, and nowhere else. */
        G.dll = LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!G.dll) {
            wsprintfW(G.err, L"onnxruntime.dll could not be loaded (error %lu)", GetLastError());
            return false;
        }
        const OrtApiBase *(*base)(void) = (const OrtApiBase *(*)(void))(void *)GetProcAddress(G.dll, "OrtGetApiBase");
        const void *api = base ? base()->GetApi(ORT_API_WANTED) : NULL;
        if (api)
            ort_bind(&G.o, api);
    }
    if (!G.o.CreateEnv)
        return fail(L"onnxruntime.dll is too old");
    /* Measured on 14 cores, for one line, a table and a full window of text: the
     * detector is fastest with 6 threads of its own; the recognizer with 4 of its own
     * and 6 callers at once. More of either only get in each other's way. */
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    int cores = threads ? threads : (int)si.dwNumberOfProcessors;
    int det_threads = MINI(cores, 6), rec_threads = MINI(cores, 4);
    G.workers = MINI(MINI(cores, 6), REC_WORKERS);
#ifdef OCR_TUNE /* tests/ocr: OCR_TUNE=<detector threads>,<recognizer threads>,<readers> */
    {
        char v[64];
        int t[3] = {0, 0, 0}, k = 0;
        if (GetEnvironmentVariableA("OCR_TUNE", v, sizeof v)) {
            for (char *c = v; *c && k < 3; c++)
                if (*c == ',')
                    k++;
                else
                    t[k] = t[k] * 10 + (*c - '0');
            det_threads = t[0], rec_threads = t[1], G.workers = MINI(t[2], REC_WORKERS);
        }
    }
#endif
    OrtSessionOptions *det = NULL, *rec = NULL;
    if (!G.env && !ok(G.o.CreateEnv(ORT_LOG_WARNING + 1, "Mica", &G.env)))
        return false;
    if (!G.alloc && !ok(G.o.GetAllocatorWithDefaultOptions(&G.alloc)))
        return false;
    if (!G.mem && !ok(G.o.CreateCpuMemoryInfo(ORT_ARENA_ALLOCATOR, ORT_MEM_DEFAULT, &G.mem)))
        return false;
    bool good = ok(G.o.CreateSessionOptions(&det)) && ok(G.o.CreateSessionOptions(&rec)) &&
                ok(G.o.SetIntraOpNumThreads(det, det_threads)) && ok(G.o.SetSessionGraphOptimizationLevel(det, ORT_OPTIMIZE_ALL)) &&
                ok(G.o.SetIntraOpNumThreads(rec, rec_threads)) && ok(G.o.SetSessionGraphOptimizationLevel(rec, ORT_OPTIMIZE_ALL)) &&
                nets_open(dir, small, det, rec) && dict_read();
    if (det)
        G.o.ReleaseSessionOptions(det);
    if (rec)
        G.o.ReleaseSessionOptions(rec);
    return good;
}

static void net_close(Net *n)
{
    if (n->s)
        G.o.ReleaseSession(n->s);
    if (n->in)
        ok(G.o.AllocatorFree(G.alloc, n->in));
    if (n->out)
        ok(G.o.AllocatorFree(G.alloc, n->out));
    memset(n, 0, sizeof *n);
}

/* The runtime itself stays: paragraph grouping borrows its environment. The characters go
 * with the models, as the next ones may be of the other size. */
void ocr_unload(void)
{
    net_close(&G.det);
    net_close(&G.rec);
    if (G.chars)
        ok(G.o.AllocatorFree(G.alloc, G.chars));
    G.chars = NULL;
    pp_dict_free(&G.dict);
}

static bool run(const Net *net, float *data, const int64_t *shape, OrtValue **out, float **values, int64_t *dims, int ndims)
{
    size_t bytes = sizeof(float);
    for (int i = 0; i < 4; i++)
        bytes *= (size_t)shape[i];
    OrtValue *in = NULL;
    OrtShape *sh = NULL;
    *out = NULL;
    const char *in_names[1] = {net->in}, *out_names[1] = {net->out};
    bool good = ok(G.o.CreateTensorWithDataAsOrtValue(G.mem, data, bytes, shape, 4, ORT_FLOAT, &in)) &&
                ok(G.o.Run(net->s, NULL, in_names, (const OrtValue *const *)&in, 1, out_names, 1, out)) &&
                ok(G.o.GetTensorMutableData(*out, (void **)values)) && ok(G.o.GetTensorTypeAndShape(*out, &sh));
    size_t nd = 0;
    if (good)
        good = ok(G.o.GetDimensionsCount(sh, &nd)) && ((int)nd == ndims || fail(L"a model answered in an unexpected shape")) &&
               ok(G.o.GetDimensions(sh, dims, nd));
    if (sh)
        G.o.ReleaseShape(sh);
    if (in)
        G.o.ReleaseValue(in);
    if (!good && *out) {
        G.o.ReleaseValue(*out);
        *out = NULL;
    }
    return good;
}

/* The lines are read by several threads at once, each taking the next line off a
 * shared counter and running the recognizer for it itself. */
typedef struct {
    const uint32_t *px;
    int stride, nbox;
    const PpBox *box;
    OcrLine *slot; /* one per box; .row holds the reading thread until the texts are merged */
    PpScratch scratch[REC_WORKERS];
    bool locate_chars;
    volatile LONG next, worker;
    bool good;
} Reading;

static bool read_one(Reading *j, int at, int who)
{
    const PpBox *b = &j->box[at];
    PpScratch *sc = &j->scratch[who];
    int W;
    const float *t = pp_rec_input(sc, j->px, j->stride, b, &W);
    if (!t)
        return fail(L"out of memory");
    OrtValue *res = NULL;
    float *p = NULL;
    int64_t shape[4] = {1, 3, PP_REC_H, W}, dims[3];
    if (!run(&G.rec, (float *)t, shape, &res, &p, dims, 3))
        return false;
    bool good = pp_rec_text(sc, &G.dict, b, p, (int)dims[1], (int)dims[2], j->locate_chars, &j->slot[at]);
    j->slot[at].row = who;
    G.o.ReleaseValue(res);
    return good || fail(L"out of memory");
}

static DWORD WINAPI read_thread(void *arg)
{
    Reading *j = arg;
    int who = (int)InterlockedIncrement(&j->worker) - 1;
    for (;;) {
        int at = (int)InterlockedIncrement(&j->next) - 1;
        if (at >= j->nbox || !j->good)
            break;
        if (!read_one(j, at, who))
            j->good = false;
    }
    return 0;
}

static bool read_lines(const uint32_t *px, int stride, const PpBox *box, int nbox, bool locate_chars, OcrOut *out)
{
    Reading *j = mem_alloc(sizeof *j);
    out->line = mem_alloc((size_t)nbox * sizeof(OcrLine));
    if (j)
        j->slot = mem_alloc((size_t)nbox * sizeof(OcrLine));
    if (!j || !j->slot || !out->line) {
        if (j)
            mem_free(j->slot);
        mem_free(j);
        return fail(L"out of memory");
    }
    j->px = px, j->stride = stride, j->nbox = nbox, j->box = box, j->good = true;
    j->locate_chars = locate_chars;
    HANDLE th[REC_WORKERS];
    int nth = 0, want = MINI(G.workers, nbox) - 1;
    for (; nth < want; nth++)
        if (!(th[nth] = CreateThread(NULL, 0, read_thread, j, 0, NULL)))
            break;
    read_thread(j); /* this thread reads too */
    if (nth) {
        WaitForMultipleObjects((DWORD)nth, th, TRUE, INFINITE);
        for (int i = 0; i < nth; i++)
            CloseHandle(th[i]);
    }
    for (int i = 0; i < nbox && j->good; i++) /* the lines that are sure enough, into one text */
        j->good = pp_rec_keep(&j->scratch[j->slot[i].row], &j->slot[i], locate_chars, out) || fail(L"out of memory");
    bool good = j->good;
    for (int i = 0; i < REC_WORKERS; i++)
        pp_scratch_free(&j->scratch[i]);
    mem_free(j->slot);
    mem_free(j);
    return good;
}

/* The module, loaded. One whose DLL does not load for want of its runtime files (error 126:
 * the computer has none either, 1114: an old one) is completed and loaded again: once, and
 * here, not in ocr_load, which the helper also calls before there is anything to read. */
static bool ready(void)
{
    static bool mended;
    if (ocr_load(NULL, 0))
        return true;
    if (G.dll || mended)
        return false;
    mended = true;
    return ocr_mend() && ocr_load(NULL, 0);
}

/* one picture, looked at as a whole; its lines as they were found, not yet in reading order */
static bool run_band(const uint32_t *px, int stride, int w, int h, float screen, bool locate_chars, OcrOut *out)
{
    memset(out, 0, sizeof *out);
    if (!ready())
        return false;
    if (w < 4 || h < 4)
        return true;
    double t0 = now_ms(), t1 = t0;
    PpDetIn d;
    if (!pp_det_input(px, stride, w, h, pp_det_scale(w, h, screen), &d))
        return fail(L"out of memory");
    PROF(0, t1);
    t1 = now_ms();
    OrtValue *res = NULL;
    float *p = NULL;
    int64_t shape[4] = {1, 3, d.H, d.W}, dims[4];
    PpBox *box = mem_raw((size_t)PP_MAX_BOXES * sizeof(PpBox));
    bool good = box && run(&G.det, d.t, shape, &res, &p, dims, 4);
    if (good && (dims[2] != d.H || dims[3] != d.W))
        good = fail(L"the detection model answered in an unexpected size");
    PROF(1, t1);
    t1 = now_ms();
    int nbox = good ? pp_det_boxes(p, &d, w, h, box) : 0;
    PROF(2, t1);
    if (res)
        G.o.ReleaseValue(res);
    mem_free(d.t);
    out->ms_find = now_ms() - t0;
    if (good && nbox)
        good = read_lines(px, stride, box, nbox, locate_chars, out);
    mem_free(box);
    if (!good)
        ocr_free(out);
    out->ms_read = now_ms() - t0 - out->ms_find;
    return good;
}

bool ocr_run(const uint32_t *px, int stride, int w, int h, float screen, bool locate_chars, OcrOut *out)
{
    OcrBand b;
    int next = ocr_bands(w, h, 0, &b), cap = 0;
    if (next < 0)
        return run_band(px, stride, w, h, screen, locate_chars, out) && (ocr_arrange(out) || fail(L"out of memory"));
    memset(out, 0, sizeof *out);
    for (;;) {
        OcrOut part;
        if (!run_band(px + (size_t)b.y0 * stride, stride, w, b.y1 - b.y0, screen, locate_chars, &part)) {
            ocr_free(out);
            return false;
        }
        bool good = ocr_add_band(out, &cap, &b, &part, locate_chars);
        ocr_free(&part);
        if (!good) {
            ocr_free(out);
            return fail(L"out of memory");
        }
        if (next < 0)
            break;
        next = ocr_bands(w, h, next, &b);
    }
    return ocr_arrange(out) || fail(L"out of memory");
}
