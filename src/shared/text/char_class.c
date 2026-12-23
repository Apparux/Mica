/* The character questions of platform.h, answered from tables: for every system but Windows, which
 * asks itself. The tables hold Windows' answers, so a text is read the same everywhere. */
#include "../platform.h"
#include "char_tables.h"

static bool in_ranges(const uint16_t (*r)[2], int n, WCHAR c)
{
    int lo = 0, hi = n;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (c > r[mid][1])
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < n && c >= r[lo][0];
}

bool ch_space(WCHAR c)
{
    return in_ranges(kSpace, COUNTOF(kSpace), c);
}

bool ch_alnum(WCHAR c)
{
    return in_ranges(kAlnum, COUNTOF(kAlnum), c);
}

bool ch_mark(WCHAR c)
{
    return in_ranges(kMark, COUNTOF(kMark), c);
}

int text_han_script(const WCHAR *s, int n)
{
    int script = 0;
    for (int i = 0; i < n; i++) {
        unsigned at = (unsigned)s[i] - 0x4E00u;
        if (at >= 32u * COUNTOF(kTraditional))
            continue;
        script += (int)(kTraditional[at / 32] >> at % 32 & 1) - (int)(kSimplified[at / 32] >> at % 32 & 1);
    }
    return script;
}
