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
