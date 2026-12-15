/* draw_internal.inc: shared macros and cross-TU ABI contracts for draw.S and draw_aa.S.
 *
 * Include after #include "core/asm.inc".
 *
 * Cross-TU symbols defined in src/render/draw.S:
 *
 *   draw_cpu (global int32_t in .bss, also read by overlay/ov_paint.S):
 *     0 = not probed yet, 1 = SSE2, 2 = AVX2 usable.
 *
 *   draw_cpu_probe (FUNC, invoked by CPU_LEVEL):
 *     Custom leaf ABI: requires no shadow space and no 16-byte stack alignment.
 *     Returns eax = 1 (SSE2) or 2 (AVX2) and stores it into draw_cpu.
 *     Preserves every other GPR and all XMM/YMM registers (clobbers only eax and flags).
 *
 *   draw_mask_get (FUNC, invoked by d_lens and d_polyline):
 *     Standard Windows x64 ABI (rcx = byte count; caller provides 32-byte shadow space
 *     and 16-byte aligned rsp). Returns rax = zeroed scratch buffer of at least
 *     rcx + 64 bytes, or NULL. Reused between calls; callers must leave it zeroed. */

/* ---- CPU level ------------------------------------------------------------------ */

.macro CPU_LEVEL                        /* eax = draw_cpu, probing on first use */
        mov eax, dword ptr [rip + draw_cpu]
        test eax, eax
        jnz 98f
        call draw_cpu_probe
98:
.endm

/* ---- shared prologue / epilogue helpers ----------------------------------------- */

/* Save/restore the eight callee-saved GPRs in draw's standard order (64 bytes). */
.macro PUSH_NV8
        PUSHREG rbx
        PUSHREG rbp
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
.endm

.macro POP_NV8
        pop r15
        pop r14
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbp
        pop rbx
.endm

/* Save/restore xmm6-xmm15 at [rsp + base + 0x00..0x90] (base must be 16-byte aligned). */
.macro SAVE_XMM6_15 base
        SAVEXMM xmm6, \base + 0x00
        SAVEXMM xmm7, \base + 0x10
        SAVEXMM xmm8, \base + 0x20
        SAVEXMM xmm9, \base + 0x30
        SAVEXMM xmm10, \base + 0x40
        SAVEXMM xmm11, \base + 0x50
        SAVEXMM xmm12, \base + 0x60
        SAVEXMM xmm13, \base + 0x70
        SAVEXMM xmm14, \base + 0x80
        SAVEXMM xmm15, \base + 0x90
.endm

.macro RESTORE_XMM6_15 base
        movaps xmm6, xmmword ptr [rsp + \base + 0x00]
        movaps xmm7, xmmword ptr [rsp + \base + 0x10]
        movaps xmm8, xmmword ptr [rsp + \base + 0x20]
        movaps xmm9, xmmword ptr [rsp + \base + 0x30]
        movaps xmm10, xmmword ptr [rsp + \base + 0x40]
        movaps xmm11, xmmword ptr [rsp + \base + 0x50]
        movaps xmm12, xmmword ptr [rsp + \base + 0x60]
        movaps xmm13, xmmword ptr [rsp + \base + 0x70]
        movaps xmm14, xmmword ptr [rsp + \base + 0x80]
        movaps xmm15, xmmword ptr [rsp + \base + 0x90]
.endm

/* ---- pixel helpers -------------------------------------------------------------- */

/* [ptr] = d*(256-w)/256 + col*w/256 per channel, alpha 255; w in 1..255 (a 32-bit reg). */
.macro BLEND ptr, col, w, t1, t2, t3
        mov \t1, 256
        sub \t1, \w                     /* 256 - w */
        mov \t2, dword ptr [\ptr]
        mov \t3, \t2
        and \t2, 0xFF00FF
        imul \t2, \t1
        and \t3, 0x00FF00
        imul \t3, \t1
        mov \t1, \col
        and \t1, 0xFF00FF
        imul \t1, \w
        add \t2, \t1
        shr \t2, 8
        and \t2, 0xFF00FF
        mov \t1, \col
        and \t1, 0x00FF00
        imul \t1, \w
        add \t3, \t1
        shr \t3, 8
        and \t3, 0x00FF00
        or \t2, \t3
        or \t2, 0xFF000000
        mov dword ptr [\ptr], \t2
.endm

/* plot(): v = (int)(cov * a + 0.5); nothing if v <= 0, opaque if v >= 255, else blend
 * with weight v + (v >> 7). cov (xmm, clobbered), af = (float)a, half = 0.5f. */
.macro PLOT ptr, col, cov, af, half, t0, t1, t2, t3, t4
        mulss \cov, \af
        addss \cov, \half
        cvttss2si \t0, \cov
        test \t0, \t0
        jle 96f
        cmp \t0, 255
        jl 95f
        mov \t1, \col
        or \t1, 0xFF000000
        mov dword ptr [\ptr], \t1
        jmp 96f
95:     mov \t1, \t0
        shr \t1, 7
        add \t0, \t1
        BLEND \ptr, \col, \t0, \t1, \t2, \t3
96:
.endm

/* plot() for eight pixels at rdi (AVX2), exactly as the scalar PLOT per lane: lanes
 * of `mask` (dwords) with v = (int)(cov * a + 0.5) > 0 are blended with weight
 * w = v + (v >> 7), capped at 256 (which yields the opaque color like v >= 255 does).
 * The blend runs on 16-bit channels: (c * w + d * (256 - w)) >> 8, which is what the
 * scalar 32-bit formula computes per channel. Masked loads and stores never touch
 * other lanes, so a vector may run past the end of a row. cw = frame offset of the
 * color as 16 words (B, G, R, A, twice per lane). Uses ymm0, ymm1, ymm4, ymm5, eax;
 * cov and mask are clobbered. Requires TU-local .Lv_256d/.Lv_wlo/.Lv_whi/.Lv_256w/.Lv_alpha. */
.macro PLOT8 cov, mask, af, half, cw
        vmulps ymm0, \cov, \af
        vaddps ymm0, ymm0, \half
        vcvttps2dq ymm0, ymm0                   /* v */
        vpxor ymm1, ymm1, ymm1
        vpcmpgtd ymm1, ymm0, ymm1               /* v > 0 */
        vpand \mask, \mask, ymm1
        vmovmskps eax, \mask
        test eax, eax
        jz 94f
        vpsrld ymm1, ymm0, 7
        vpaddd ymm0, ymm0, ymm1
        vpminsd ymm0, ymm0, ymmword ptr [rip + .Lv_256d]        /* w */
        vpmaskmovd \cov, \mask, ymmword ptr [rdi]               /* destination */
        vpshufb ymm1, ymm0, ymmword ptr [rip + .Lv_wlo]
        vpshufb ymm0, ymm0, ymmword ptr [rip + .Lv_whi]
        vpxor ymm5, ymm5, ymm5
        vpunpcklbw ymm4, \cov, ymm5
        vpunpckhbw \cov, \cov, ymm5
        vmovdqu ymm5, ymmword ptr [rip + .Lv_256w]
        vpsubw ymm5, ymm5, ymm1                 /* 256 - w */
        vpmullw ymm4, ymm4, ymm5
        vpmullw ymm1, ymm1, ymmword ptr [rsp + \cw]
        vpaddw ymm4, ymm4, ymm1
        vpsrlw ymm4, ymm4, 8
        vmovdqu ymm5, ymmword ptr [rip + .Lv_256w]
        vpsubw ymm5, ymm5, ymm0
        vpmullw \cov, \cov, ymm5
        vpmullw ymm0, ymm0, ymmword ptr [rsp + \cw]
        vpaddw \cov, \cov, ymm0
        vpsrlw \cov, \cov, 8
        vpackuswb ymm4, ymm4, \cov
        vpor ymm4, ymm4, ymmword ptr [rip + .Lv_alpha]
        vpmaskmovd ymmword ptr [rdi], \mask, ymm4
94:
.endm

/* [rsp + cw] = the color in eax as 16 words for PLOT8 (AVX2) */
.macro COLOR_WORDS cw
        vmovd xmm0, eax
        vpbroadcastd ymm0, xmm0
        vpxor ymm1, ymm1, ymm1
        vpunpcklbw ymm0, ymm0, ymm1
        vmovdqu ymmword ptr [rsp + \cw], ymm0
        vzeroupper
.endm
