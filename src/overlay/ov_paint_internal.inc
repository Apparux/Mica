/* Internal definitions shared ONLY by ov_paint.S, ov_paint_layout.S and
 * ov_paint_widgets.S. Not for C or other modules.
 *
 * Cross-TU custom-ABI helpers (defined in ov_paint_layout.S):
 *   ovp_scale_tab: fills ovp_st and updates ovp_scale_key for O.s.
 *                  Preserves EVERY register except rax and flags (via ST_ENSURE).
 *   ovp_cpu:       probes CPUID/XGETBV and stores draw_cpu (1=SSE2, 2=AVX2).
 *                  Preserves EVERY register except flags (via CPU_READY).
 *   ovp_isect:     [rcx] = rect_isect([rdx], [r8]).
 *                  Leaf; preserves rcx, r8; clobbers rax, rdx, r9-r11.
 *   ovp_union:     [rcx] = rect_union([rdx], [r8]).
 *                  Leaf; preserves rcx; clobbers rax, rdx, r8-r11, xmm0.
 *   ovp_inflate:   [rcx] = rect_inflate([rdx], r8d).
 *                  Leaf; preserves rcx, r8; clobbers rax, r9-r11.
 *   ovp_put_int:   writes signed decimal eax as UTF-16 at [r8], advances r8.
 *                  Leaf; takes eax, r8; returns r8; clobbers rax, rdx, r9, r10.
 *
 * Shared globals:
 *   ovp_scale_key  (.data, ov_paint_layout.S): O.s bit-pattern matching ovp_st.
 *   ovp_st         (.bss,  ov_paint_layout.S): scaled metrics table (ST_*).
 *   ovp_pass       (.bss,  ov_paint.S):        PASS_* of the band being painted. */
#pragma once

#define Ov(f) [rip + O + f]

/* what the property bar holds (VIS_PB_RUNS): runs of buttons */
#define PB_SIZES 1
#define PB_COLORS 2
#define PB_ORDER 4                      /* "to the front", "to the back", at the left: an annotation is picked */
#define PB_FILL 8                       /* shape styles for rectangles and ellipses */
#define PB_MOSAIC 16                    /* pixelate / Gaussian blur */
#define PB_SPOT 32                      /* spotlight and area highlighter modes */
#define PB_ARROW 64                     /* solid / dashed shaft */
#define PB_STROKE 128                   /* line / arrow gradient toggle */
/* Reserve room for both bars, including the property buttons of a picked shape. */
#define BAR_ITEMS_BYTES (((TB_ITEMS + 24) * ITEM_BYTES + 15) & -16)

/* composition mode: what a band paint is for (ovp_pass) */
#define PASS_UI 0                       /* the UI layer */
#define PASS_TOP 1                      /* the top layer: the picked annotation's handles */
#define PASS_LABEL 2                    /* the size label over what lies beneath it */
#define PASS_MAG 3                      /* the magnifier, likewise */
#define PASS_BAR 4                      /* the tool bar or the property bar */
#define PASS_TIP 5                      /* the tooltip */
#define PASS_HANDLE 6                   /* the selection handle, at 0, 0 */

/* Scale table layout (ovp_st in ov_paint_layout.S): S(v) for current O.s and derived metrics. */
#define ST_S1                        0
#define ST_S2                        4
#define ST_S3                        8
#define ST_S4                        12
#define ST_S5                        16
#define ST_S6                        20
#define ST_S7                        24
#define ST_S8                        28
#define ST_S9                        32
#define ST_S10                       36
#define ST_S11                       40
#define ST_S12                       44
#define ST_S14                       48
#define ST_S15                       52
#define ST_S16                       56
#define ST_S18                       60
#define ST_S20                       64
#define ST_S22                       68
#define ST_S24                       72
#define ST_S28                       76
#define ST_S30                       80
#define ST_S32                       84
#define ST_S40                       88
#define ST_S46                       92
#define ST_S56                       96
#define ST_BORDER                    100
#define ST_HS                        104
#define ST_RING                      108
#define ST_CELL                      112
#define ST_TW                        116
#define ST_TH                        120
#define ST_PH                        124
#define ST_MAG_W                     128
#define ST_MAG_H                     132
#define ST_PW                        136 /* 4 * PB_STROKE * 2 (1024 bytes) */
#define ST_BYTES                     1160

/* File-local helper that becomes exported only under -DOV_PAINT_TEST so ovp_locals
 * in ov_paint.S can reference every test-traced local helper across split TUs. */
#ifdef OV_PAINT_TEST
.macro TFUNC name
        FUNC \name
.endm
#else
.macro TFUNC name
        SFUNC \name
.endm
#endif

/* The scale table must be current (clobbers eax and flags only) */
.macro ST_ENSURE
        mov eax, dword ptr [rip + O + OV_S]
        cmp eax, dword ptr [rip + ovp_scale_key]
        je 97f
        call ovp_scale_tab
97:
.endm

/* draw_cpu must be probed (flags only) */
.macro CPU_READY
        cmp dword ptr [rip + draw_cpu], 0
        jne 96f
        call ovp_cpu
96:
.endm

/* v = CLAMPI(v, lo, hi): v < lo ? lo : v > hi ? hi : v (registers; t is clobbered) */
.macro CLAMP v, lo, hi, t
        mov \t, \v
        cmp \t, \hi
        cmovg \v, \hi
        cmp \t, \lo
        cmovl \v, \lo
.endm

/* jump to no unless the RECTs [r] and [q] overlap (clobbers eax, edx) */
.macro OVERLAP r, q, no
        mov eax, dword ptr [\r + RC_L]
        cmp eax, dword ptr [\q + RC_L]
        cmovl eax, dword ptr [\q + RC_L]
        mov edx, dword ptr [\r + RC_R]
        cmp edx, dword ptr [\q + RC_R]
        cmovg edx, dword ptr [\q + RC_R]
        cmp edx, eax
        jle \no
        mov eax, dword ptr [\r + RC_T]
        cmp eax, dword ptr [\q + RC_T]
        cmovl eax, dword ptr [\q + RC_T]
        mov edx, dword ptr [\r + RC_B]
        cmp edx, dword ptr [\q + RC_B]
        cmovg edx, dword ptr [\q + RC_B]
        cmp edx, eax
        jle \no
.endm

/* 16-byte copy through xmm0 (operands written without spaces) */
#define RCOPY(d, s) movdqu xmm0, xmmword ptr s; movdqu xmmword ptr d, xmm0
/* ZF = the two RECTs (16 bytes) are equal; clobbers eax, xmm0, xmm1 */
#define REQ(a, b) movdqu xmm0, xmmword ptr a; movdqu xmm1, xmmword ptr b; pcmpeqb xmm0, xmm1; pmovmskb eax, xmm0; cmp eax, 0xFFFF
/* jump to l if the RECT at base+off is empty (clobbers eax) */
#define JEMPTY(p, l) mov eax, dword ptr [p + RC_R]; cmp eax, dword ptr [p + RC_L]; jle l; mov eax, dword ptr [p + RC_B]; cmp eax, dword ptr [p + RC_T]; jle l
