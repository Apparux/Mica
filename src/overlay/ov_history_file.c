/* Past captures as files: <pictures folder>\History\<16 hex digits>.micarec, named by the time. What is in them is
 * made and read in shared/history/history.c. Nothing outside that folder is written, and no file of another name is
 * ever deleted. */
#include "overlay/ov_history_internal.h"
#include "core/config.h"

#define REC_EXT L".micarec"
#define TMP_EXT L".micatmp" /* being written; left over when the program ended meanwhile */

typedef struct {
    WCHAR save_dir[MAX_PATH];
    Blob meta;
    HistoryPx px[SHOT_MAX_TILES];
    int n;
    uint64_t id;
    HANDLE prev; /* the thread writing the record before */
} Job;

static HANDLE g_last; /* the thread writing the newest record */

/* ---- the folder ---- */

/* False when the path would be too long. */
static bool own_path(WCHAR *path, const WCHAR *dir, uint64_t id, const WCHAR *ext)
{
    if (lstrlenW(dir) + 1 + 16 + lstrlenW(ext) >= MAX_PATH)
        return false;
    WCHAR name[HISTORY_NAME];
    history_name(id, name);
    wsprintfW(path, L"%s\\%s%s", dir, name, ext);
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
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && history_name_id(fd.cFileName, &v) &&
            !lstrcmpW(fd.cFileName + HISTORY_NAME - 1, ext))
            n = history_newest(id, n, cap, v);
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

static bool write_all(HANDLE f, const Blob *b)
{
    DWORD did;
    return f != INVALID_HANDLE_VALUE && b->n < 0x7FFFFFFF && WriteFile(f, b->p, (DWORD)b->n, &did, NULL) && did == b->n;
}

/* The record under its final name only when all of it is on the disk; then the oldest beyond HISTORY_KEEP go. */
static void write_record(Job *j)
{
    WCHAR dir[MAX_PATH], tmp[MAX_PATH], path[MAX_PATH];
    Blob file = {0};
    if (history_pack(&j->meta, j->px, j->n, &file) && config_keep_dir(j->save_dir, HISTORY_DIR, true, dir) &&
        own_path(tmp, dir, j->id, TMP_EXT) && own_path(path, dir, j->id, REC_EXT)) {
        drop_all(dir, TMP_EXT);
        HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        bool ok = write_all(f, &file);
        if (f != INVALID_HANDLE_VALUE)
            CloseHandle(f);
        if (!ok || !MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING))
            DeleteFileW(tmp);
        uint64_t id[64];
        for (int n = list_ext(dir, REC_EXT, id, COUNTOF(id)); n > HISTORY_KEEP; n--)
            if (own_path(path, dir, id[n - 1], REC_EXT))
                DeleteFileW(path);
    }
    blob_free(&file);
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
    uint8_t *p = GetFileSizeEx(f, &n) && n.QuadPart > 0 && n.QuadPart < 0x7FFFFFFF ? mem_alloc((size_t)n.QuadPart) : NULL;
    if (p && (!ReadFile(f, p, (DWORD)n.QuadPart, &got, NULL) || got != n.QuadPart)) {
        mem_free(p);
        p = NULL;
    }
    CloseHandle(f);
    *size = p ? (size_t)n.QuadPart : 0;
    return p;
}

bool history_read(const WCHAR *save_dir, uint64_t id, const Blob *layout, Blob *meta, Img *px, int n)
{
    WCHAR dir[MAX_PATH], path[MAX_PATH];
    size_t size;
    if (!config_keep_dir(save_dir, HISTORY_DIR, false, dir) || !own_path(path, dir, id, REC_EXT))
        return false;
    uint8_t *file = read_all(path, &size);
    bool ok = file && history_unpack(file, size, layout->p, layout->n, meta, px, n);
    mem_free(file);
    return ok;
}
