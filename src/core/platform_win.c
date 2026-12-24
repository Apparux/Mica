/* Windows' answers to shared/platform.h. */
#include "shared/platform.h"

void *mem_raw(size_t n)
{
    return HeapAlloc(GetProcessHeap(), 0, n ? n : 1);
}

void *mem_reserve(size_t n)
{
    return VirtualAlloc(NULL, n, MEM_RESERVE, PAGE_READWRITE);
}

bool mem_commit(void *p, size_t n)
{
    return VirtualAlloc(p, n, MEM_COMMIT, PAGE_READWRITE) != NULL;
}

void mem_release(void *p, size_t n)
{
    (void)n;
    if (p)
        VirtualFree(p, 0, MEM_RELEASE);
}

/* ntdll's own compression (documented in the driver kit): nothing of it is carried in the program. */
#define XPRESS_HUFF 4
typedef LONG(NTAPI *PFN_WorkSize)(USHORT format, ULONG *pack, ULONG *fragment);
typedef LONG(NTAPI *PFN_Pack)(USHORT format, const void *from, ULONG n, void *to, ULONG cap, ULONG chunk, ULONG *used, void *work);
typedef LONG(NTAPI *PFN_Unpack)(USHORT format, void *to, ULONG n, const void *from, ULONG used, ULONG *got, void *work);

/* That function of ntdll, and the memory it works in. NULL when this Windows cannot do it. */
static void *pack_begin(const char *name, void **work)
{
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    PFN_WorkSize size = (PFN_WorkSize)(void *)GetProcAddress(nt, "RtlGetCompressionWorkSpaceSize");
    void *fn = (void *)GetProcAddress(nt, name);
    ULONG a = 0, b = 0;
    *work = fn && size && size(XPRESS_HUFF, &a, &b) >= 0 ? mem_raw(MAXI(a, b)) : NULL;
    return *work ? fn : NULL;
}

size_t mem_pack(const void *from, size_t n, void *to, size_t cap)
{
    void *work;
    PFN_Pack pack = (PFN_Pack)pack_begin("RtlCompressBuffer", &work);
    ULONG used = 0;
    if (!pack || n > MAXDWORD || pack(XPRESS_HUFF, from, (ULONG)n, to, (ULONG)MINI(cap, MAXDWORD), 4096, &used, work) < 0)
        used = 0;
    mem_free(work);
    return used;
}

bool mem_unpack(const void *from, size_t used, void *to, size_t n)
{
    void *work;
    PFN_Unpack unpack = (PFN_Unpack)pack_begin("RtlDecompressBufferEx", &work);
    ULONG got = 0;
    bool ok = unpack && used <= MAXDWORD && n <= MAXDWORD &&
              unpack(XPRESS_HUFF, to, (ULONG)n, from, (ULONG)used, &got, work) >= 0 && got == n;
    mem_free(work);
    return ok;
}

static WORD char_type(DWORD kind, WCHAR c)
{
    WORD type;
    return GetStringTypeW(kind, &c, 1, &type) ? type : 0;
}

bool ch_space(WCHAR c)
{
    return char_type(CT_CTYPE1, c) & C1_SPACE;
}

bool ch_alnum(WCHAR c)
{
    return IsCharAlphaNumericW(c);
}

bool ch_mark(WCHAR c)
{
    return char_type(CT_CTYPE3, c) & (C3_NONSPACING | C3_DIACRITIC);
}

int text_from_codepage(int codepage, const uint8_t *s, int n, WCHAR *out, int cap)
{
    int got = MultiByteToWideChar((UINT)codepage, MB_ERR_INVALID_CHARS, (const char *)s, n, out, cap);
    return got > 0 ? got : -1;
}

int text_han_script(const WCHAR *s, int n)
{
    static const DWORD to[2] = {LCMAP_SIMPLIFIED_CHINESE, LCMAP_TRADITIONAL_CHINESE};
    WCHAR other[256];
    int changed[2] = {0};
    n = MINI(n, COUNTOF(other));
    for (int k = 0; k < 2; k++)
        if (LCMapStringEx(L"zh-CN", to[k], s, n, other, n, NULL, NULL, 0) == n)
            for (int i = 0; i < n; i++)
                changed[k] += other[i] != s[i];
    return changed[0] - changed[1];
}
