/* Past captures as files: <pictures folder>\History\<16 hex digits>.micarec, named by the time. A record is the HeadFile,
 * then what ov_history.c wants to know of the capture, then for every monitor the size of its compressed pixels and
 * these. Nothing outside that folder is written, and no file of another name is ever deleted. */
#include "overlay/ov_history_internal.h"
#include "core/config.h"

#define REC_EXT L".micarec"
#define TMP_EXT L".micatmp" /* being written; left over when the program ended meanwhile */
#define REC_MAGIC 0x5248434Du
#define REC_VERSION 1u
#define META_MAX (64u << 20)

typedef struct {
    uint32_t magic, version, meta, npx;
    uint64_t sum; /* of all that follows */
} HeadFile;

typedef struct {
    WCHAR save_dir[MAX_PATH];
    Blob meta;
    HistoryPx px[SHOT_MAX_TILES];
    int n;
    uint64_t id;
    HANDLE prev; /* the thread writing the record before */
} Job;

static HANDLE g_last; /* the thread writing the newest record */

/* ntdll's own compression (documented in the driver kit): nothing of it is carried in the program. The plain LZ77
 * form is about three times as fast as a PNG of the same picture to pack, and twice to unpack. */
#define XPRESS 3
typedef LONG(NTAPI *PFN_WorkSize)(USHORT format, ULONG *pack, ULONG *fragment);
typedef LONG(NTAPI *PFN_Pack)(USHORT format, const void *from, ULONG n, void *to, ULONG cap, ULONG chunk, ULONG *used, void *work);
typedef LONG(NTAPI *PFN_Unpack)(USHORT format, void *to, ULONG n, const void *from, ULONG used, ULONG *got, void *work);

static struct {
    PFN_WorkSize size;
    PFN_Pack pack;
    PFN_Unpack unpack;
} N;

/* The memory both need, NULL when this Windows cannot do it. */
static void *pack_begin(void)
{
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    N.size = (PFN_WorkSize)(void *)GetProcAddress(nt, "RtlGetCompressionWorkSpaceSize");
    N.pack = (PFN_Pack)(void *)GetProcAddress(nt, "RtlCompressBuffer");
    N.unpack = (PFN_Unpack)(void *)GetProcAddress(nt, "RtlDecompressBufferEx");
    ULONG a = 0, b = 0;
    if (!N.size || !N.pack || !N.unpack || N.size(XPRESS, &a, &b) < 0)
        return NULL;
    return mem_alloc(MAXI(a, b));
}

/* Tells a damaged file from a whole one. */
static uint64_t sum_add(uint64_t h, const void *from, size_t n)
{
    const uint8_t *p = from;
    uint64_t w;
    for (; n >= 8; p += 8, n -= 8) {
        memcpy(&w, p, 8);
        h = (h ^ w) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
    }
    w = n;
    memcpy(&w, p, n);
    h = (h ^ w ^ (uint64_t)n << 56) * 0x9E3779B97F4A7C15ull;
    return h ^ h >> 29;
}

void blob_add(Blob *b, const void *from, size_t n)
{
    if (b->bad)
        return;
    if (b->n + n > b->cap) {
        size_t cap = MAXI(b->cap * 2, b->n + n + 256);
        uint8_t *p = mem_grow(b->p, cap);
        if (!p) {
            b->bad = true;
            return;
        }
        b->p = p;
        b->cap = cap;
    }
    memcpy(b->p + b->n, from, n);
    b->n += n;
}

void blob_free(Blob *b)
{
    mem_free(b->p);
    *b = (Blob){0};
}

/* ---- the folder ---- */

/* Is that the name of a file made here? id: the time in it. */
static bool own_name(const WCHAR *name, const WCHAR *ext, uint64_t *id)
{
    uint64_t v = 0;
    for (int i = 0; i < 16; i++) {
        WCHAR c = name[i];
        int d = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'A' && c <= L'F' ? c - L'A' + 10 : -1;
        if (d < 0)
            return false;
        v = v << 4 | (unsigned)d;
    }
    *id = v;
    return !lstrcmpW(name + 16, ext);
}

/* False when the path would be too long. */
static bool own_path(WCHAR *path, const WCHAR *dir, uint64_t id, const WCHAR *ext)
{
    if (lstrlenW(dir) + 1 + 16 + lstrlenW(ext) >= MAX_PATH)
        return false;
    wsprintfW(path, L"%s\\%08X%08X%s", dir, (unsigned)(id >> 32), (unsigned)id, ext);
    return true;
}

/* The files of that ending: the newest cap into id, their number returned. */
static int list_ext(const WCHAR *dir, const WCHAR *ext, uint64_t *id, int cap)
{
    WCHAR find[MAX_PATH];
    if (lstrlenW(dir) + lstrlenW(ext) + 3 > MAX_PATH)
        return 0;
    wsprintfW(find, L"%s\\*%s", dir, ext);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(find, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    int n = 0;
    do {
        uint64_t v;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !own_name(fd.cFileName, ext, &v))
            continue;
        int at = n < cap ? n++ : cap; /* kept in order; the oldest falls out at the end */
        for (; at > 0 && id[at - 1] < v; at--)
            if (at < cap)
                id[at] = id[at - 1];
        if (at < cap)
            id[at] = v;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

static void drop_all(const WCHAR *dir, const WCHAR *ext)
{
    uint64_t id[32];
    WCHAR path[MAX_PATH];
    for (int n, gone = 1; gone && (n = list_ext(dir, ext, id, COUNTOF(id))) > 0;) {
        gone = 0;
        for (int i = 0; i < n; i++)
            gone += own_path(path, dir, id[i], ext) && DeleteFileW(path);
    }
}

int history_list(const WCHAR *save_dir, uint64_t *id, int cap)
{
    WCHAR dir[MAX_PATH];
    return config_keep_dir(save_dir, HISTORY_DIR, false, dir) ? list_ext(dir, REC_EXT, id, cap) : 0;
}

int ov_history_count(const WCHAR *save_dir)
{
    uint64_t id[HISTORY_KEEP];
    return history_list(save_dir, id, COUNTOF(id));
}

void ov_history_clear(const WCHAR *save_dir)
{
    WCHAR dir[MAX_PATH];
    if (!config_keep_dir(save_dir, HISTORY_DIR, false, dir))
        return;
    drop_all(dir, REC_EXT);
    drop_all(dir, TMP_EXT);
    RemoveDirectoryW(dir); /* only succeeds when empty */
}

/* ---- writing ---- */

static bool put(HANDLE f, const void *p, size_t n, uint64_t *sum)
{
    DWORD did;
    *sum = sum_add(*sum, p, n);
    return WriteFile(f, p, (DWORD)n, &did, NULL) && did == n;
}

static bool write_file(HANDLE f, const Job *j, void *work)
{
    HeadFile head = {REC_MAGIC, REC_VERSION, (uint32_t)j->meta.n, (uint32_t)j->n, 0};
    uint64_t none = 0;
    bool ok = put(f, &head, sizeof head, &none) && put(f, j->meta.p, j->meta.n, &head.sum);
    for (int i = 0; ok && i < j->n; i++) {
        uint64_t raw = (uint64_t)j->px[i].w * (uint64_t)j->px[i].h * 4, cap = raw + raw / 8 + 4096;
        ULONG used = 0;
        uint8_t *to = cap < 0x7FFFFFFF ? mem_alloc((size_t)cap) : NULL;
        ok = to && N.pack(XPRESS, j->px[i].px, (ULONG)raw, to, (ULONG)cap, 4096, &used, work) >= 0 &&
             put(f, &used, sizeof used, &head.sum) && put(f, to, used, &head.sum);
        mem_free(to);
    }
    return ok && SetFilePointer(f, 0, NULL, FILE_BEGIN) == 0 && put(f, &head, sizeof head, &none);
}

/* The record under its final name only when all of it is on the disk; then the oldest beyond HISTORY_KEEP go. */
static void write_record(Job *j)
{
    WCHAR dir[MAX_PATH], tmp[MAX_PATH], path[MAX_PATH];
    void *work = pack_begin();
    if (work && config_keep_dir(j->save_dir, HISTORY_DIR, true, dir) && own_path(tmp, dir, j->id, TMP_EXT) &&
        own_path(path, dir, j->id, REC_EXT)) {
        drop_all(dir, TMP_EXT);
        HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        bool ok = f != INVALID_HANDLE_VALUE && write_file(f, j, work);
        if (f != INVALID_HANDLE_VALUE)
            CloseHandle(f);
        if (!ok || !MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING))
            DeleteFileW(tmp);
        uint64_t id[64];
        for (int n = list_ext(dir, REC_EXT, id, COUNTOF(id)); n > HISTORY_KEEP; n--)
            if (own_path(path, dir, id[n - 1], REC_EXT))
                DeleteFileW(path);
    }
    mem_free(work);
}

static void job_free(Job *j)
{
    blob_free(&j->meta);
    for (int i = 0; i < j->n; i++)
        mem_free(j->px[i].px);
    mem_free(j);
}

static DWORD WINAPI write_thread(void *arg)
{
    Job *j = arg;
    if (j->prev) {
        WaitForSingleObject(j->prev, INFINITE);
        CloseHandle(j->prev);
    }
    write_record(j);
    job_free(j);
    return 0;
}

void history_write(const WCHAR *save_dir, Blob *meta, HistoryPx *px, int n)
{
    static uint64_t last_id;
    Job *j = mem_alloc(sizeof *j);
    if (!j) {
        blob_free(meta);
        for (int i = 0; i < n; i++)
            mem_free(px[i].px);
        return;
    }
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    j->id = (uint64_t)now.dwHighDateTime << 32 | now.dwLowDateTime;
    if (j->id <= last_id)
        j->id = last_id + 1;
    last_id = j->id;
    lstrcpynW(j->save_dir, save_dir, MAX_PATH);
    j->meta = *meta;
    *meta = (Blob){0};
    memcpy(j->px, px, (size_t)n * sizeof *px);
    j->n = n;
    j->prev = g_last;
    HANDLE t = CreateThread(NULL, 0, write_thread, j, CREATE_SUSPENDED, NULL);
    if (!t) {
        job_free(j);
        return;
    }
    g_last = t;
    SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL); /* the capture is over: nobody waits for this */
    ResumeThread(t);
}

void ov_history_wait(DWORD ms)
{
    if (g_last && WaitForSingleObject(g_last, ms) == WAIT_OBJECT_0) {
        CloseHandle(g_last);
        g_last = NULL;
    }
}

/* ---- reading ---- */

static uint8_t *read_all(const WCHAR *path, size_t *size)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    LARGE_INTEGER n;
    DWORD got;
    uint8_t *p = GetFileSizeEx(f, &n) && n.QuadPart >= (LONGLONG)sizeof(HeadFile) && n.QuadPart < 0x7FFFFFFF
                     ? mem_alloc((size_t)n.QuadPart)
                     : NULL;
    if (p && (!ReadFile(f, p, (DWORD)n.QuadPart, &got, NULL) || got != n.QuadPart)) {
        mem_free(p);
        p = NULL;
    }
    CloseHandle(f);
    *size = p ? (size_t)n.QuadPart : 0;
    return p;
}

/* p: size bytes, the pictures of the record. */
static bool unpack_all(const uint8_t *p, size_t size, Img *px, int n)
{
    void *work = pack_begin();
    bool ok = work != NULL;
    for (int i = 0; ok && i < n; i++) {
        ULONG used, got = 0, raw = (ULONG)px[i].w * (ULONG)px[i].h * 4;
        ok = size >= sizeof used;
        if (!ok)
            break;
        memcpy(&used, p, sizeof used);
        p += sizeof used;
        size -= sizeof used;
        ok = used <= size && img_create(&px[i], px[i].w, px[i].h) &&
             N.unpack(XPRESS, px[i].px, raw, p, used, &got, work) >= 0 && got == raw;
        p += used;
        size -= used;
    }
    mem_free(work);
    return ok;
}

bool history_read(const WCHAR *save_dir, uint64_t id, const void *layout, size_t nlayout, Blob *meta, Img *px, int n)
{
    WCHAR dir[MAX_PATH], path[MAX_PATH];
    if (!config_keep_dir(save_dir, HISTORY_DIR, false, dir) || !own_path(path, dir, id, REC_EXT))
        return false;
    size_t size;
    uint8_t *all = read_all(path, &size);
    if (!all)
        return false;
    HeadFile head;
    memcpy(&head, all, sizeof head);
    const uint8_t *p = all + sizeof head;
    size -= sizeof head;
    bool ok = head.magic == REC_MAGIC && head.version == REC_VERSION && head.npx == (uint32_t)n && head.meta <= META_MAX &&
              head.meta <= size && head.meta >= nlayout && !memcmp(p, layout, nlayout);
    if (ok) { /* summed up the way it was written: piece by piece */
        const uint8_t *q = p + head.meta, *end = p + size;
        uint64_t sum = sum_add(0, p, head.meta);
        for (int i = 0; ok && i < n; i++) {
            uint32_t used;
            ok = (size_t)(end - q) >= sizeof used;
            if (!ok)
                break;
            memcpy(&used, q, sizeof used);
            sum = sum_add(sum, q, sizeof used);
            q += sizeof used;
            ok = used <= (size_t)(end - q);
            if (ok)
                sum = sum_add(sum, q, used);
            q += ok ? used : 0;
        }
        ok = ok && q == end && sum == head.sum;
    }
    if (ok && !unpack_all(p + head.meta, size - head.meta, px, n)) {
        for (int i = 0; i < n; i++)
            img_destroy(&px[i]);
        ok = false;
    }
    if (ok) {
        blob_add(meta, p, head.meta);
        if (meta->bad) {
            blob_free(meta);
            for (int i = 0; i < n; i++)
                img_destroy(&px[i]);
            ok = false;
        }
    }
    mem_free(all);
    return ok;
}
