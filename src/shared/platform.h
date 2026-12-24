/* What the shared code asks of the system, besides the few functions of base.h.
 * Windows answers in core/platform_win.c, macOS in shared/platform_posix.c and, for the last
 * questions about characters, in shared/text/char_class.c. Everything else
 * (windows, capture, fonts, clipboard, network, models) belongs to the program and is handed
 * to the shared code as data. */
#pragma once
#include "base.h"

/* Memory with whatever was in it: for big buffers that are written in full anyway. mem_free it. */
void *mem_raw(size_t n);
/* Room that only takes memory once it is needed: reserve n bytes of addresses, then make the first
 * n of them usable, again and again with a larger n. Release with the n that was reserved. */
void *mem_reserve(size_t n);
bool mem_commit(void *p, size_t n);
void mem_release(void *p, size_t n);

/* Lossless compression the system brings along; each has a form of its own. Returns how many bytes it made, 0 when it
 * cannot be done or they are more than cap. */
size_t mem_pack(const void *from, size_t n, void *to, size_t cap);
/* False unless the used bytes at from become exactly n. */
bool mem_unpack(const void *from, size_t used, void *to, size_t n);

/* Character classes, for the whole of Unicode's first plane. */
bool ch_space(WCHAR c);
bool ch_alnum(WCHAR c);
bool ch_mark(WCHAR c); /* sits on the character before it: accents, vowel signs */

/* Bytes of an East Asian code page (932 Shift JIS, 936 GBK, 949 Korean) as UTF-16. Returns the
 * number of units, of which at most cap were written; -1 when the bytes are not valid text. */
int text_from_codepage(int codepage, const uint8_t *s, int n, WCHAR *out, int cap);

/* The script of n Han characters: < 0 simplified, > 0 traditional, 0 when they are the same in both. */
int text_han_script(const WCHAR *s, int n);
