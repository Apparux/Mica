/* Pin Shelf disk cache, LRU pruning, and thumbnail generation. */
#include "shelf/shelf_internal.h"
#include "image/image.h"
#include <math.h>

bool shelf_cache_dir(WCHAR *out, int cap)
{
    WCHAR base[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, COUNTOF(base));
    if (!n || n >= COUNTOF(base))
        n = GetTempPathW(COUNTOF(base), base);
    if (!n || n >= COUNTOF(base))
        return false;
    while (n > 0 && base[n - 1] == L'\\')
        base[--n] = 0;
    if ((int)n + 16 >= cap)
        return false;
    wsprintfW(out, L"%s\\Mica", base);
    CreateDirectoryW(out, NULL);
    lstrcatW(out, L"\\Shelf");
    CreateDirectoryW(out, NULL);
    return GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES;
}

bool shelf_make_png_path(WCHAR *out, int cap)
{
    if (!g_shelf.cache_dir[0] && !shelf_cache_dir(g_shelf.cache_dir, COUNTOF(g_shelf.cache_dir)))
        return false;
    if (lstrlenW(g_shelf.cache_dir) + 48 >= cap)
        return false;
    SYSTEMTIME st;
    GetLocalTime(&st);
    static LONG seq;
    LONG id = InterlockedIncrement(&seq);
    for (int tries = 0; tries < 64; tries++) {
        wsprintfW(out, L"%s\\shelf_%04u%02u%02u_%02u%02u%02u_%03u_%04X.png", g_shelf.cache_dir,
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                  (unsigned)((GetCurrentProcessId() ^ (DWORD)(id + tries)) & 0xFFFFu));
        if (GetFileAttributesW(out) == INVALID_FILE_ATTRIBUTES)
            return true;
    }
    return false;
}

#define DRAG_GRACE_MS 30000u

static bool g_kept;       /* shelf_safe_delete left a file */
static DWORD g_kept_tick; /* when it last did */

static void shelf_safe_delete(const ShelfItem *it)
{
    if (!it->path[0])
        return;
    /* Target apps often read CF_HDROP asynchronously after DoDragDrop returns. */
    if (it->drag_tick && GetTickCount() - it->drag_tick < DRAG_GRACE_MS) {
        g_kept = true;
        g_kept_tick = GetTickCount();
        return;
    }
    DeleteFileW(it->path);
}

void shelf_free_item(ShelfItem *it)
{
    img_destroy(&it->thumb);
    it->thumb_ready = false;
}

void shelf_remove_at(int idx, bool delete_file)
{
    if (idx < 0 || idx >= g_shelf.count)
        return;
    if (g_shelf.preview_idx == idx)
        shelf_preview_hide(&g_shelf);
    else if (g_shelf.preview_idx > idx)
        g_shelf.preview_idx--;
    if (delete_file)
        shelf_safe_delete(&g_shelf.items[idx]);
    shelf_free_item(&g_shelf.items[idx]);
    if (idx + 1 < g_shelf.count)
        memmove(&g_shelf.items[idx], &g_shelf.items[idx + 1],
                (size_t)(g_shelf.count - idx - 1) * sizeof(ShelfItem));
    g_shelf.count--;
    g_shelf.hover_del = false;
    if (g_shelf.hover_idx >= g_shelf.count) {
        g_shelf.hover_idx = -1;
        g_shelf.hover_clip = false;
    }
    shelf_layout(&g_shelf);
    shelf_sync_watch_timer();
    if (g_shelf.hwnd && IsWindowVisible(g_shelf.hwnd))
        shelf_position_window(true);
}

void shelf_prune_limit(void)
{
    while (g_shelf.count > g_shelf.max_items)
        shelf_remove_at(g_shelf.count - 1, true);
}

static bool shelf_build_thumb_from_pixels(ShelfItem *it, const uint32_t *px, int w, int h)
{
    if (!px || w <= 0 || h <= 0)
        return false;
    it->orig_w = w;
    it->orig_h = h;
    int max_dim = 220;
    float sc = fminf(1.f, fminf((float)max_dim / (float)w, (float)max_dim / (float)h));
    int tw = MAXI(1, (int)lroundf((float)w * sc));
    int th = MAXI(1, (int)lroundf((float)h * sc));
    Img src = {0};
    if (!img_create(&src, w, h))
        return false;
    memcpy(src.px, px, (size_t)w * (size_t)h * 4);
    Img dst = {0};
    bool ok = img_create(&dst, tw, th);
    if (ok) {
        SetStretchBltMode(dst.dc, HALFTONE);
        SetBrushOrgEx(dst.dc, 0, 0, NULL);
        ok = StretchBlt(dst.dc, 0, 0, tw, th, src.dc, 0, 0, w, h, SRCCOPY) != 0;
        GdiFlush();
        if (!ok)
            img_destroy(&dst);
    }
    img_destroy(&src);
    if (!ok)
        return false;
    img_destroy(&it->thumb);
    it->thumb = dst;
    it->thumb_w = tw;
    it->thumb_h = th;
    it->thumb_ready = true;
    return true;
}

static bool shelf_ensure_thumb(int idx)
{
    if (idx < 0 || idx >= g_shelf.count)
        return false;
    ShelfItem *it = &g_shelf.items[idx];
    if (it->thumb_ready && it->thumb.px)
        return true;
    Img im = {0};
    if (!image_load(it->path, &im))
        return false;
    bool ok = shelf_build_thumb_from_pixels(it, im.px, im.w, im.h);
    img_destroy(&im);
    return ok;
}

void shelf_ensure_all_thumbs(void)
{
    for (int i = g_shelf.count - 1; i >= 0; i--) {
        if (!shelf_ensure_thumb(i) && GetFileAttributesW(g_shelf.items[i].path) == INVALID_FILE_ATTRIBUTES)
            shelf_remove_at(i, false);
    }
}

bool shelf_insert_item(const WCHAR *path, const uint32_t *px, int w, int h)
{
    if (g_shelf.count == g_shelf.cap) {
        int ncap = g_shelf.cap ? g_shelf.cap * 2 : 32;
        ShelfItem *ni = mem_grow(g_shelf.items, (size_t)ncap * sizeof *ni);
        if (!ni)
            return false;
        g_shelf.items = ni;
        g_shelf.cap = ncap;
    }
    if (g_shelf.count > 0)
        memmove(&g_shelf.items[1], &g_shelf.items[0], (size_t)g_shelf.count * sizeof(ShelfItem));
    ShelfItem *it = &g_shelf.items[0];
    memset(it, 0, sizeof *it);
    lstrcpynW(it->path, path, COUNTOF(it->path));
    g_shelf.count++;
    if (px)
        shelf_build_thumb_from_pixels(it, px, w, h);
    shelf_prune_limit();
    shelf_sync_watch_timer();
    return true;
}

typedef struct {
    WCHAR path[MAX_PATH];
    uint64_t mtime;
} ScanEntry;

void shelf_scan_cache(void)
{
    if (!g_shelf.cache_dir[0] && !shelf_cache_dir(g_shelf.cache_dir, COUNTOF(g_shelf.cache_dir)))
        return;
    WCHAR pat[MAX_PATH];
    if (lstrlenW(g_shelf.cache_dir) + 16 >= COUNTOF(pat))
        return;
    wsprintfW(pat, L"%s\\shelf_*.png", g_shelf.cache_dir);

    WIN32_FIND_DATAW fd;
    HANDLE fh = FindFirstFileW(pat, &fd);
    if (fh == INVALID_HANDLE_VALUE)
        return;

    int n = 0, cap = 0;
    ScanEntry *list = NULL;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        if (lstrlenW(g_shelf.cache_dir) + 1 + lstrlenW(fd.cFileName) >= MAX_PATH)
            continue;
        if (n == cap) {
            int ncap = cap ? cap * 2 : 32;
            ScanEntry *nl = mem_grow(list, (size_t)ncap * sizeof *nl);
            if (!nl)
                break;
            list = nl;
            cap = ncap;
        }
        wsprintfW(list[n].path, L"%s\\%s", g_shelf.cache_dir, fd.cFileName);
        list[n].mtime = ((uint64_t)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
        n++;
    } while (FindNextFileW(fh, &fd));
    FindClose(fh);

    /* Insertion sort newest-first. */
    for (int i = 1; i < n; i++) {
        ScanEntry key = list[i];
        int j = i - 1;
        while (j >= 0 && list[j].mtime < key.mtime) {
            list[j + 1] = list[j];
            j--;
        }
        list[j + 1] = key;
    }

    int keep = MINI(n, g_shelf.max_items);
    if (keep > 0) {
        g_shelf.items = mem_alloc((size_t)MAXI(32, keep) * sizeof(ShelfItem));
        if (g_shelf.items) {
            g_shelf.cap = MAXI(32, keep);
            for (int i = 0; i < keep; i++) {
                lstrcpynW(g_shelf.items[g_shelf.count].path, list[i].path, COUNTOF(g_shelf.items[0].path));
                g_shelf.count++;
            }
        }
    }
    for (int i = keep; i < n; i++)
        DeleteFileW(list[i].path);
    mem_free(list);
}

static bool shelf_cache_pattern(WCHAR *pat, int cap)
{
    WCHAR dir[MAX_PATH];
    if (!shelf_cache_dir(dir, COUNTOF(dir)) || lstrlenW(dir) + 16 >= cap)
        return false;
    wsprintfW(pat, L"%s\\shelf_*.png", dir);
    return true;
}

bool shelf_cache_any(void)
{
    WCHAR pat[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE fh = shelf_cache_pattern(pat, COUNTOF(pat)) ? FindFirstFileW(pat, &fd) : INVALID_HANDLE_VALUE;
    if (fh == INVALID_HANDLE_VALUE)
        return false;
    FindClose(fh);
    return true;
}

/* For an empty shelf: whatever is left on disk is what shelf_safe_delete kept. It would be back on the shelf
 * at the next start. */
bool shelf_cache_sweep(void)
{
    if (!g_kept)
        return true;
    if (GetTickCount() - g_kept_tick < DRAG_GRACE_MS)
        return false;
    WCHAR path[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE fh = shelf_cache_pattern(path, COUNTOF(path)) ? FindFirstFileW(path, &fd) : INVALID_HANDLE_VALUE;
    if (fh != INVALID_HANDLE_VALUE) {
        int dir = (int)(wcsrchr(path, L'\\') + 1 - path);
        do
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && dir + lstrlenW(fd.cFileName) < MAX_PATH) {
                lstrcpyW(path + dir, fd.cFileName);
                DeleteFileW(path);
            }
        while (FindNextFileW(fh, &fd));
        FindClose(fh);
    }
    g_kept = false;
    return true;
}
