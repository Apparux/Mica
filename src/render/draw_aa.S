/* draw_aa.S: anti-aliased vector primitives of the software rasterizer (see draw.h).
 *
 * Shares CPU dispatch (draw_cpu / draw_cpu_probe) and the reusable coverage mask
 * (draw_mask_get) with draw.S via render/draw_internal.inc. Both SSE2 and AVX2
 * paths produce bit-identical pixels. */
#include "core/asm.inc"
#include "render/draw_internal.inc"

        .section .rdata,"dr"
        .balign 32
.Lv_half:       .rept 8
                .long 0x3F000000        /* 0.5f */
                .endr
.Lv_one:        .rept 8
                .long 0x3F800000        /* 1.0f */
                .endr
.Lv_255:        .rept 8
                .long 0x437F0000        /* 255.0f */
                .endr
.Lv_bytemask:   .rept 8
                .long 0xFF
                .endr
.Lv_eight:      .rept 8
                .long 8
                .endr
.Lv_iota:       .long 0, 1, 2, 3, 4, 5, 6, 7
.Lv_lanes:      .long 0, 0, 0, 0, 0, 0, 0, 0    /* row k: the first k lanes selected */
                .long -1, 0, 0, 0, 0, 0, 0, 0
                .long -1, -1, 0, 0, 0, 0, 0, 0
                .long -1, -1, -1, 0, 0, 0, 0, 0
                .long -1, -1, -1, -1, 0, 0, 0, 0
                .long -1, -1, -1, -1, -1, 0, 0, 0
                .long -1, -1, -1, -1, -1, -1, 0, 0
                .long -1, -1, -1, -1, -1, -1, -1, 0
.Lv_1em9:       .rept 8
                .long 0x3089705F        /* 1e-9f */
                .endr
.Lv_256d:       .rept 8
                .long 256
                .endr
.Lv_256w:       .rept 16
                .short 256
                .endr
.Lv_alpha:      .rept 8
                .long 0xFF000000
                .endr
/* vpshufb: a pixel's 16-bit weight (from its dword) into the four channel words
 * of pixels 0-1 (wlo) or 2-3 (whi) of each 128-bit lane */
.Lv_wlo:        .byte 0, 1, 0, 1, 0, 1, 0, 1, 4, 5, 4, 5, 4, 5, 4, 5
                .byte 0, 1, 0, 1, 0, 1, 0, 1, 4, 5, 4, 5, 4, 5, 4, 5
.Lv_whi:        .byte 8, 9, 8, 9, 8, 9, 8, 9, 12, 13, 12, 13, 12, 13, 12, 13
                .byte 8, 9, 8, 9, 8, 9, 8, 9, 12, 13, 12, 13, 12, 13, 12, 13
.Lk_abs:        .long 0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF
.Lk_sign:       .long 0x80000000, 0x80000000, 0x80000000, 0x80000000
.Lf_1em6:       .long 0x358637BD    /* 1e-6f */
.Lf_1em3:       .long 0x3A83126F    /* 1e-3f */
.Lf_1em4:       .long 0x38D1B717    /* 1e-4f */
.Lf_1em9:       .long 0x3089705F    /* 1e-9f */
.Lf_001:        .long 0x3C23D70A    /* 0.01f */
.Lf_075:        .long 0x3F400000    /* 0.75f */
.Lf_1e30:       .long 0x7149F2CA    /* 1e30f */
.Lf_m1e30:      .long 0xF149F2CA    /* -1e30f */
.Lf_16:         .long 0x41800000    /* 16.0f */
.Lf_3:          .long 0x40400000    /* 3.0f */
.Lf_8:          .long 0x41000000    /* 8.0f */
.Lf_0_7:        .long 0x3F333333    /* 0.7f */
.Lf_0_6:        .long 0x3F19999A    /* 0.6f */
.Lf_0_2:        .long 0x3E4CCCCD    /* 0.2f */
.Lw_127:        .short 127
.Lw_8081:       .short 0x8081       /* x / 255 = (x * this) >> 23 for x < 65536 */

/* ---- void d_polyline(const Surf *s, const float *xy, int n, float w, uint32_t c, int a, bool mult)
 * rcx = s, rdx = xy, r8d = n, xmm3 = w, then c, a, mult on the stack.
 *
 * Every segment is a capsule. Its coverage goes into a byte mask (the maximum
 * over all segments), and the mask is composited once at the end, so joints and
 * translucent strokes never blend twice. Per row only the pixels within reach
 * of the segment's line are visited. */

#define PL_BOX_L 0x20           /* bounding box of the stroke, clipped */
#define PL_BOX_T 0x24
#define PL_BOX_R 0x28
#define PL_BOX_B 0x2C
#define PL_BW 0x30
#define PL_BH 0x34
#define PL_MASK 0x38
#define PL_LIM 0x40             /* radius + 0.5: where coverage reaches 0 */
#define PL_LIM2 0x44
#define PL_IN2 0x48             /* (radius - 0.5) squared: full coverage inside */
#define PL_HALFW 0x4C           /* half width of a row's span */
#define PL_AX 0x50
#define PL_AY 0x54
#define PL_DX 0x58
#define PL_DY 0x5C
#define PL_INV 0x60             /* 1 / squared length */
#define PL_SLOPE 0x64
#define PL_SPAN 0x68            /* segment not horizontal: rows can be narrowed */
#define PL_SB_L 0x70            /* this segment's box */
#define PL_SB_T 0x74
#define PL_SB_R 0x78
#define PL_SB_B 0x7C
#define PL_XMM 0x80             /* xmm6-15 */
#define PL_BOXF_LT 0x120        /* AVX2: the stroke's box as floats, (left, top) four times */
#define PL_BOXF_RB 0x140        /* and (right, bottom) */
#define PL_FRAME 0x168
#define PL_C (PL_FRAME + 64 + 40)
#define PL_A (PL_FRAME + 64 + 48)
#define PL_MULT (PL_FRAME + 64 + 56)

.macro PL_CLIP_SEG skip         /* eax, ecx, edx, r8d = segment box; clip to the stroke box */
        cmp eax, dword ptr [rsp + PL_BOX_L]
        cmovl eax, dword ptr [rsp + PL_BOX_L]
        cmp ecx, dword ptr [rsp + PL_BOX_T]
        cmovl ecx, dword ptr [rsp + PL_BOX_T]
        cmp edx, dword ptr [rsp + PL_BOX_R]
        cmovg edx, dword ptr [rsp + PL_BOX_R]
        cmp r8d, dword ptr [rsp + PL_BOX_B]
        cmovg r8d, dword ptr [rsp + PL_BOX_B]
        cmp edx, eax
        jle \skip
        cmp r8d, ecx
        jle \skip
        mov dword ptr [rsp + PL_SB_L], eax
        mov dword ptr [rsp + PL_SB_T], ecx
        mov dword ptr [rsp + PL_SB_R], edx
        mov dword ptr [rsp + PL_SB_B], r8d
.endm

.macro PL_ROW_PTR               /* r14 = mask row of y = ebp */
        mov eax, ebp
        sub eax, dword ptr [rsp + PL_BOX_T]
        cdqe
        movsxd rcx, dword ptr [rsp + PL_BW]
        imul rax, rcx
        add rax, qword ptr [rsp + PL_MASK]
        mov r14, rax
.endm

/* Eight pixels x = ymm4 of one row into the mask bytes at rdi.
 * ymm5 = py, ymm6 = (py - ay) * dy, ymm7 = 1/len2, ymm8 = dy, ymm9 = dx, ymm10 = ay,
 * ymm11 = ax, ymm12 = in2, ymm13 = lim2, ymm14 = lim, ymm15 = 0.
 * masked: only the lanes selected by the vector at [rdx + rax] count. */
.macro PIX8 masked
        vcvtdq2ps ymm0, ymm4
        vaddps ymm0, ymm0, ymmword ptr [rip + .Lv_half]         /* px */
        vsubps ymm1, ymm0, ymm11
        vmulps ymm1, ymm1, ymm9
        vaddps ymm1, ymm1, ymm6
        vmulps ymm1, ymm1, ymm7
        vmaxps ymm1, ymm15, ymm1
        vminps ymm1, ymm1, ymmword ptr [rip + .Lv_one]          /* t: position along the segment */
        vmulps ymm2, ymm1, ymm9
        vaddps ymm2, ymm2, ymm11
        vsubps ymm2, ymm2, ymm0                                 /* to the nearest point, x */
        vmulps ymm3, ymm1, ymm8
        vaddps ymm3, ymm3, ymm10
        vsubps ymm3, ymm3, ymm5                                 /* and y */
        vmulps ymm2, ymm2, ymm2
        vmulps ymm3, ymm3, ymm3
        vaddps ymm2, ymm2, ymm3                                 /* squared distance */
        vcmpltps ymm0, ymm2, ymm13                              /* within reach */
    .if \masked
        vandps ymm0, ymm0, ymmword ptr [rdx + rax]
    .endif
        vmovmskps eax, ymm0
        test eax, eax
        jz 97f
        vcmpleps ymm1, ymm2, ymm12                              /* fully inside */
        vsqrtps ymm2, ymm2
        vsubps ymm2, ymm14, ymm2
        vmaxps ymm2, ymm15, ymm2
        vminps ymm2, ymm2, ymmword ptr [rip + .Lv_one]
        vmulps ymm2, ymm2, ymmword ptr [rip + .Lv_255]
        vaddps ymm2, ymm2, ymmword ptr [rip + .Lv_half]
        vcvttps2dq ymm2, ymm2
        vpor ymm2, ymm2, ymm1
        vpand ymm2, ymm2, ymm0
        vpand ymm2, ymm2, ymmword ptr [rip + .Lv_bytemask]
        vextracti128 xmm3, ymm2, 1
        vpackssdw xmm2, xmm2, xmm3
        vpackuswb xmm2, xmm2, xmm2
        vmovq xmm3, qword ptr [rdi]
        vpmaxub xmm2, xmm2, xmm3
        vmovq qword ptr [rdi], xmm2
97:
.endm

FUNC d_polyline
        test r8d, r8d
        jle .Lpl_ret0
        cmp dword ptr [rsp + 48], 0
        jle .Lpl_ret0
        PUSH_NV8
        ALLOC PL_FRAME
        SAVE_XMM6_15 PL_XMM
        ENDPROLOG
        mov rbx, rcx                    /* s */
        mov rsi, rdx                    /* xy */
        mov r15d, r8d                   /* n */
        movss xmm0, dword ptr [rip + .Lv_half]
        mulss xmm3, xmm0
        maxss xmm3, xmm0                /* radius, at least 0.5 */
        movaps xmm1, xmm3
        addss xmm1, xmm0
        movss dword ptr [rsp + PL_LIM], xmm1
        movaps xmm2, xmm1
        mulss xmm2, xmm1
        movss dword ptr [rsp + PL_LIM2], xmm2
        subss xmm3, xmm0                /* radius - 0.5 */
        xorps xmm4, xmm4
        movaps xmm5, xmm3
        mulss xmm5, xmm3
        ucomiss xmm3, xmm4
        ja 1f
        xorps xmm5, xmm5
1:
        movss dword ptr [rsp + PL_IN2], xmm5
        /* bounding box of all points: (x, y, x, y) minima and maxima, each kept twice
         * so that four points go in per step */
        movss xmm0, dword ptr [rsi]     /* x and y apart, as callers have just stored them */
        movss xmm6, dword ptr [rsi + 4]
        unpcklps xmm0, xmm6
        movlhps xmm0, xmm0              /* min */
        movaps xmm2, xmm0               /* max */
        movaps xmm4, xmm0
        movaps xmm5, xmm0
        mov eax, 1
.Lpl_bb4:
        lea ecx, [rax + 4]
        cmp ecx, r15d
        jg .Lpl_bb1
        movups xmm3, xmmword ptr [rsi + rax*8]
        minps xmm0, xmm3
        maxps xmm2, xmm3
        movups xmm3, xmmword ptr [rsi + rax*8 + 16]
        minps xmm4, xmm3
        maxps xmm5, xmm3
        mov eax, ecx
        jmp .Lpl_bb4
.Lpl_bb1:
        cmp eax, r15d
        jge .Lpl_bb_done
        movss xmm3, dword ptr [rsi + rax*8]
        movss xmm6, dword ptr [rsi + rax*8 + 4]
        unpcklps xmm3, xmm6
        movlhps xmm3, xmm3
        minps xmm0, xmm3
        maxps xmm2, xmm3
        inc eax
        jmp .Lpl_bb1
.Lpl_bb_done:
        minps xmm0, xmm4
        maxps xmm2, xmm5
        movhlps xmm4, xmm0
        minps xmm0, xmm4                /* min x, min y */
        movhlps xmm5, xmm2
        maxps xmm2, xmm5                /* max x, max y */
        pshufd xmm4, xmm0, 0x55         /* min y */
        pshufd xmm5, xmm2, 0x55         /* max y */
        subss xmm0, xmm1
        subss xmm4, xmm1
        addss xmm2, xmm1
        addss xmm5, xmm1
        FLOORI eax, xmm0, xmm3
        FLOORI ecx, xmm4, xmm3
        CEILI edx, xmm2, xmm3
        CEILI r8d, xmm5, xmm3
        cmp eax, dword ptr [rbx + SURF_CL]
        cmovl eax, dword ptr [rbx + SURF_CL]
        cmp ecx, dword ptr [rbx + SURF_CT]
        cmovl ecx, dword ptr [rbx + SURF_CT]
        cmp edx, dword ptr [rbx + SURF_CR]
        cmovg edx, dword ptr [rbx + SURF_CR]
        cmp r8d, dword ptr [rbx + SURF_CB]
        cmovg r8d, dword ptr [rbx + SURF_CB]
        cmp edx, eax
        jle .Lpl_done
        cmp r8d, ecx
        jle .Lpl_done
        mov dword ptr [rsp + PL_BOX_L], eax
        mov dword ptr [rsp + PL_BOX_T], ecx
        mov dword ptr [rsp + PL_BOX_R], edx
        mov dword ptr [rsp + PL_BOX_B], r8d
        sub edx, eax
        mov dword ptr [rsp + PL_BW], edx
        sub r8d, ecx
        mov dword ptr [rsp + PL_BH], r8d
        movsxd rcx, edx
        movsxd r8, r8d
        imul rcx, r8
        call draw_mask_get
        test rax, rax
        jz .Lpl_done
        mov qword ptr [rsp + PL_MASK], rax
        mov r13d, 1
        lea eax, [r15 - 1]
        cmp r15d, 1
        cmovg r13d, eax                 /* number of segments */
        xor r12d, r12d                  /* segment index */
        CPU_LEVEL
        cmp eax, 2
        je .Lpa_begin

        /* ---- SSE2: one pixel at a time ---- */
.Lps_seg:
        movss xmm0, dword ptr [rsi + r12*8]
        movss xmm1, dword ptr [rsi + r12*8 + 4]
        movaps xmm2, xmm0               /* a single point: b = a */
        movaps xmm3, xmm1
        cmp r15d, 1
        jle 1f
        movss xmm2, dword ptr [rsi + r12*8 + 8]
        movss xmm3, dword ptr [rsi + r12*8 + 12]
1:
        movss dword ptr [rsp + PL_AX], xmm0
        movss dword ptr [rsp + PL_AY], xmm1
        movss xmm5, dword ptr [rsp + PL_LIM]
        movaps xmm4, xmm2
        minss xmm4, dword ptr [rsp + PL_AX]
        subss xmm4, xmm5
        FLOORI eax, xmm4, xmm0
        movaps xmm4, xmm3
        minss xmm4, dword ptr [rsp + PL_AY]
        subss xmm4, xmm5
        FLOORI ecx, xmm4, xmm0
        movaps xmm4, xmm2
        maxss xmm4, dword ptr [rsp + PL_AX]
        addss xmm4, xmm5
        CEILI edx, xmm4, xmm0
        movaps xmm4, xmm3
        maxss xmm4, dword ptr [rsp + PL_AY]
        addss xmm4, xmm5
        CEILI r8d, xmm4, xmm0
        PL_CLIP_SEG .Lps_seg_next
        subss xmm2, dword ptr [rsp + PL_AX]     /* dx */
        subss xmm3, dword ptr [rsp + PL_AY]     /* dy */
        movss dword ptr [rsp + PL_DX], xmm2
        movss dword ptr [rsp + PL_DY], xmm3
        movaps xmm0, xmm2
        mulss xmm0, xmm2
        movaps xmm1, xmm3
        mulss xmm1, xmm3
        addss xmm0, xmm1                /* squared length */
        xorps xmm4, xmm4
        ucomiss xmm0, dword ptr [rip + .Lf_1em6]
        jbe 2f
        movss xmm4, dword ptr [rip + .Lv_one]
        divss xmm4, xmm0
2:
        movss dword ptr [rsp + PL_INV], xmm4
        movaps xmm1, xmm3
        andps xmm1, xmmword ptr [rip + .Lk_abs] /* |dy| */
        xor eax, eax
        xorps xmm4, xmm4                /* slope */
        xorps xmm5, xmm5                /* half width */
        ucomiss xmm1, dword ptr [rip + .Lf_1em3]
        jbe 3f
        mov eax, 1
        movaps xmm4, xmm2
        divss xmm4, xmm3
        sqrtss xmm5, xmm0
        mulss xmm5, dword ptr [rsp + PL_LIM]
        divss xmm5, xmm1
3:
        mov dword ptr [rsp + PL_SPAN], eax
        movss dword ptr [rsp + PL_SLOPE], xmm4
        movss dword ptr [rsp + PL_HALFW], xmm5
        mov ebp, dword ptr [rsp + PL_SB_T]      /* y */
        PL_ROW_PTR
.Lps_row:
        cvtsi2ss xmm0, ebp
        addss xmm0, dword ptr [rip + .Lv_half]  /* py */
        mov r8d, dword ptr [rsp + PL_SB_L]
        mov r9d, dword ptr [rsp + PL_SB_R]
        cmp dword ptr [rsp + PL_SPAN], 0
        je 4f
        movaps xmm1, xmm0
        subss xmm1, dword ptr [rsp + PL_AY]
        mulss xmm1, dword ptr [rsp + PL_SLOPE]
        addss xmm1, dword ptr [rsp + PL_AX]     /* where the line crosses this row */
        movaps xmm2, xmm1
        subss xmm2, dword ptr [rsp + PL_HALFW]
        subss xmm2, dword ptr [rip + .Lv_half]
        xorps xmm3, xmm3                /* FLOORI's tmp: no dependency on the last pixel */
        FLOORI eax, xmm2, xmm3
        addss xmm1, dword ptr [rsp + PL_HALFW]
        addss xmm1, dword ptr [rip + .Lv_half]
        CEILI ecx, xmm1, xmm3
        cmp eax, r8d
        cmovg r8d, eax
        cmp ecx, r9d
        cmovl r9d, ecx
4:
        cmp r8d, r9d
        jge .Lps_row_next
        movaps xmm1, xmm0
        subss xmm1, dword ptr [rsp + PL_AY]
        mulss xmm1, dword ptr [rsp + PL_DY]     /* (py - ay) * dy */
        mov eax, r8d
        sub eax, dword ptr [rsp + PL_BOX_L]
        cdqe
        lea rdi, [r14 + rax]
.Lps_px:
        cmp byte ptr [rdi], 255         /* full already */
        je .Lps_px_next
        xorps xmm2, xmm2
        cvtsi2ss xmm2, r8d
        addss xmm2, dword ptr [rip + .Lv_half]  /* px */
        movaps xmm3, xmm2
        subss xmm3, dword ptr [rsp + PL_AX]
        mulss xmm3, dword ptr [rsp + PL_DX]
        addss xmm3, xmm1
        mulss xmm3, dword ptr [rsp + PL_INV]
        xorps xmm4, xmm4
        maxss xmm4, xmm3
        movss xmm5, dword ptr [rip + .Lv_one]
        minss xmm5, xmm4                /* t */
        movaps xmm3, xmm5
        mulss xmm3, dword ptr [rsp + PL_DX]
        addss xmm3, dword ptr [rsp + PL_AX]
        subss xmm3, xmm2
        mulss xmm5, dword ptr [rsp + PL_DY]
        addss xmm5, dword ptr [rsp + PL_AY]
        subss xmm5, xmm0
        mulss xmm3, xmm3
        mulss xmm5, xmm5
        addss xmm3, xmm5                /* squared distance */
        ucomiss xmm3, dword ptr [rsp + PL_LIM2]
        jae .Lps_px_next
        mov eax, 255
        ucomiss xmm3, dword ptr [rsp + PL_IN2]
        jbe 5f
        sqrtss xmm3, xmm3
        movss xmm4, dword ptr [rsp + PL_LIM]
        subss xmm4, xmm3
        xorps xmm3, xmm3
        maxss xmm3, xmm4
        movss xmm4, dword ptr [rip + .Lv_one]
        minss xmm4, xmm3
        mulss xmm4, dword ptr [rip + .Lv_255]
        addss xmm4, dword ptr [rip + .Lv_half]
        cvttss2si eax, xmm4
5:
        cmp al, byte ptr [rdi]
        jbe .Lps_px_next
        mov byte ptr [rdi], al
.Lps_px_next:
        inc rdi
        inc r8d
        cmp r8d, r9d
        jl .Lps_px
.Lps_row_next:
        movsxd rax, dword ptr [rsp + PL_BW]
        add r14, rax
        inc ebp
        cmp ebp, dword ptr [rsp + PL_SB_B]
        jl .Lps_row
.Lps_seg_next:
        inc r12d
        cmp r12d, r13d
        jl .Lps_seg
        jmp .Lpl_comp

        /* ---- AVX2: eight pixels at a time ---- */
.Lpa_begin:
        vxorps xmm15, xmm15, xmm15
        vbroadcastss ymm14, dword ptr [rsp + PL_LIM]
        vbroadcastss ymm13, dword ptr [rsp + PL_LIM2]
        vbroadcastss ymm12, dword ptr [rsp + PL_IN2]
        vpbroadcastq ymm0, qword ptr [rsp + PL_BOX_L]
        vcvtdq2ps ymm0, ymm0
        vmovups ymmword ptr [rsp + PL_BOXF_LT], ymm0
        vpbroadcastq ymm0, qword ptr [rsp + PL_BOX_R]
        vcvtdq2ps ymm0, ymm0
        vmovups ymmword ptr [rsp + PL_BOXF_RB], ymm0
.Lpa_seg:
        /* every fourth segment: are the next four all out of reach, as the test below
         * would find for each of them? */
        test r12d, 3
        jnz .Lpa_one
        lea eax, [r12 + 4]
        cmp eax, r13d
        jg .Lpa_one
        vmovups ymm0, ymmword ptr [rsi + r12*8]         /* a of the four */
        vmovups ymm1, ymmword ptr [rsi + r12*8 + 8]     /* b */
        vminps ymm2, ymm1, ymm0
        vmaxps ymm0, ymm1, ymm0
        vsubps ymm2, ymm2, ymm14
        vaddps ymm0, ymm0, ymm14
        /* reaches past the box's left and top, and starts before its right and bottom */
        vcmpnleps ymm0, ymm0, ymmword ptr [rsp + PL_BOXF_LT]
        vcmpngeps ymm2, ymm2, ymmword ptr [rsp + PL_BOXF_RB]
        vandps ymm0, ymm0, ymm2
        vpermilps ymm1, ymm0, 0xB1
        vtestps ymm1, ymm0                              /* in x and in y, for one of the four? */
        jnz .Lpa_one
        add r12d, 3
        jmp .Lpa_seg_next
.Lpa_one:
        vmovss xmm0, dword ptr [rsi + r12*8]            /* ax */
        vmovss xmm1, dword ptr [rsi + r12*8 + 4]        /* ay */
        vmovaps xmm2, xmm0
        vmovaps xmm3, xmm1
        cmp r15d, 1
        jle 1f
        vmovss xmm2, dword ptr [rsi + r12*8 + 8]        /* bx */
        vmovss xmm3, dword ptr [rsi + r12*8 + 12]       /* by */
1:
        vminss xmm4, xmm2, xmm0
        vsubss xmm4, xmm4, xmm14
        vroundss xmm4, xmm4, xmm4, 9
        vcvttss2si eax, xmm4
        vminss xmm4, xmm3, xmm1
        vsubss xmm4, xmm4, xmm14
        vroundss xmm4, xmm4, xmm4, 9
        vcvttss2si ecx, xmm4
        vmaxss xmm4, xmm2, xmm0
        vaddss xmm4, xmm4, xmm14
        vroundss xmm4, xmm4, xmm4, 10
        vcvttss2si edx, xmm4
        vmaxss xmm4, xmm3, xmm1
        vaddss xmm4, xmm4, xmm14
        vroundss xmm4, xmm4, xmm4, 10
        vcvttss2si r8d, xmm4
        PL_CLIP_SEG .Lpa_seg_next
        vsubss xmm2, xmm2, xmm0                 /* dx */
        vsubss xmm3, xmm3, xmm1                 /* dy */
        vmulss xmm4, xmm2, xmm2
        vmulss xmm5, xmm3, xmm3
        vaddss xmm4, xmm4, xmm5                 /* squared length */
        vxorps xmm5, xmm5, xmm5
        vucomiss xmm4, dword ptr [rip + .Lf_1em6]
        jbe 2f
        vmovss xmm5, dword ptr [rip + .Lv_one]
        vdivss xmm5, xmm5, xmm4
2:
        vbroadcastss ymm11, xmm0
        vbroadcastss ymm10, xmm1
        vbroadcastss ymm9, xmm2
        vbroadcastss ymm8, xmm3
        vbroadcastss ymm7, xmm5
        vandps xmm0, xmm3, xmmword ptr [rip + .Lk_abs]  /* |dy| */
        xor eax, eax
        vxorps xmm1, xmm1, xmm1                 /* slope */
        vxorps xmm5, xmm5, xmm5                 /* half width */
        vucomiss xmm0, dword ptr [rip + .Lf_1em3]
        jbe 3f
        mov eax, 1
        vdivss xmm1, xmm2, xmm3
        vsqrtss xmm5, xmm4, xmm4
        vmulss xmm5, xmm5, xmm14
        vdivss xmm5, xmm5, xmm0
3:
        mov dword ptr [rsp + PL_SPAN], eax
        vmovss dword ptr [rsp + PL_SLOPE], xmm1
        vmovss dword ptr [rsp + PL_HALFW], xmm5
        mov ebp, dword ptr [rsp + PL_SB_T]      /* y */
        PL_ROW_PTR
.Lpa_row:
        vcvtsi2ss xmm0, xmm15, ebp
        vaddss xmm0, xmm0, dword ptr [rip + .Lv_half]   /* py */
        mov r8d, dword ptr [rsp + PL_SB_L]
        mov r9d, dword ptr [rsp + PL_SB_R]
        cmp dword ptr [rsp + PL_SPAN], 0
        je 4f
        vsubss xmm1, xmm0, xmm10
        vmulss xmm1, xmm1, dword ptr [rsp + PL_SLOPE]
        vaddss xmm1, xmm1, xmm11                /* where the line crosses this row */
        vsubss xmm2, xmm1, dword ptr [rsp + PL_HALFW]
        vsubss xmm2, xmm2, dword ptr [rip + .Lv_half]
        vroundss xmm2, xmm2, xmm2, 9
        vcvttss2si eax, xmm2
        vaddss xmm1, xmm1, dword ptr [rsp + PL_HALFW]
        vaddss xmm1, xmm1, dword ptr [rip + .Lv_half]
        vroundss xmm1, xmm1, xmm1, 10
        vcvttss2si ecx, xmm1
        cmp eax, r8d
        cmovg r8d, eax
        cmp ecx, r9d
        cmovl r9d, ecx
4:
        cmp r8d, r9d
        jge .Lpa_row_next
        mov ecx, r9d
        sub ecx, r8d                            /* pixels in this row */
        vbroadcastss ymm5, xmm0
        vsubss xmm1, xmm0, xmm10
        vmulss xmm1, xmm1, xmm8
        vbroadcastss ymm6, xmm1                 /* (py - ay) * dy */
        mov eax, r8d
        sub eax, dword ptr [rsp + PL_BOX_L]
        cdqe
        lea rdi, [r14 + rax]
.Lpa_x:
        vmovd xmm4, r8d
        vpbroadcastd ymm4, xmm4
        vpaddd ymm4, ymm4, ymmword ptr [rip + .Lv_iota]
.Lpa_vec:
        cmp ecx, 8
        jb .Lpa_tail
        cmp qword ptr [rdi], -1
        je .Lpa_full
        PIX8 0
        vpaddd ymm4, ymm4, ymmword ptr [rip + .Lv_eight]
        add rdi, 8
        sub ecx, 8
        jmp .Lpa_vec
        /* on to the first byte that is not full, 32 at a time */
.Lpa_full:
        vpcmpeqd ymm1, ymm1, ymm1
1:      vpcmpeqb ymm0, ymm1, ymmword ptr [rdi]
        vpmovmskb eax, ymm0                     /* a bit per full byte */
        inc eax
        jnz 2f
        add rdi, 32
        sub ecx, 32
        jg 1b
        jmp .Lpa_row_next
2:      bsf eax, eax
        add rdi, rax
        sub ecx, eax
        jle .Lpa_row_next
        mov r8d, r9d
        sub r8d, ecx
        jmp .Lpa_x
.Lpa_tail:
        test ecx, ecx
        jz .Lpa_row_next
        mov eax, ecx
        shl eax, 5
        mov rdx, qword ptr [rdi]
        not rdx
        neg ecx
        shl ecx, 3
        shl rdx, cl                             /* the bytes of the row, moved up */
        jz .Lpa_row_next                        /* all full already */
        lea rdx, [rip + .Lv_lanes]
        PIX8 1
.Lpa_row_next:
        movsxd rax, dword ptr [rsp + PL_BW]
        add r14, rax
        inc ebp
        cmp ebp, dword ptr [rsp + PL_SB_B]
        jl .Lpa_row
.Lpa_seg_next:
        inc r12d
        cmp r12d, r13d
        jl .Lpa_seg
        vzeroupper

        /* ---- composite the mask ---- */
.Lpl_comp:
        mov eax, dword ptr [rsp + PL_BOX_T]
        sub eax, dword ptr [rbx + SURF_OY]
        cdqe
        movsxd rdx, dword ptr [rbx + SURF_STRIDE]
        imul rax, rdx
        mov ecx, dword ptr [rsp + PL_BOX_L]
        sub ecx, dword ptr [rbx + SURF_OX]
        movsxd rcx, ecx
        add rax, rcx
        mov r14, qword ptr [rbx + SURF_PX]
        lea r14, [r14 + rax*4]                  /* pixel row */
        lea r15, [rdx*4]                        /* bytes per row */
        mov r13, qword ptr [rsp + PL_MASK]      /* mask row */
        movsxd rbp, dword ptr [rsp + PL_BW]
        mov esi, dword ptr [rsp + PL_C]
        mov edi, dword ptr [rsp + PL_A]
        movzx r11d, byte ptr [rsp + PL_MULT]
        mov r10d, 0x80808081                    /* x / 255 = (x * this) >> 39 */
        cmp dword ptr [rip + draw_cpu], 2
        jne .Lpl_crow
        cmp edi, 255                            /* v * a + 127 must fit a word */
        ja .Lpl_crow
        cmp ebp, 8                              /* a row must hold a vector */
        jb .Lpl_crow
        /* r8 = the eight mask bytes that are a plain store: all full for an opaque pen,
         * else 0, which no group has (each starts at a covered byte) */
        xor r8d, r8d
        cmp edi, 255
        jne .Lpa_comp
        test r11d, r11d
        jnz .Lpa_comp
        /* an opaque pen's narrower rows: their last vector would mostly reload pixels
         * just stored, which costs some CPUs more than it saves */
        cmp ebp, 12
        jb .Lpl_crow
        dec r8

        /* ---- AVX2: eight pixels per step ----
         * The arithmetic of the loop below on 16-bit channels. Both divisions by 255 are
         * ((x + 127) * 0x8081) >> 23: coverage times alpha, and the marker's product, where
         * it equals (x + 128 + ((x + 128) >> 8)) >> 8. The blend (c * w + d * (256 - w)) >> 8
         * gives c for w = 256 and leaves d for w = 0. */
.Lpa_comp:
        vpxor xmm15, xmm15, xmm15
        vmovd xmm14, edi
        vpbroadcastw ymm14, xmm14               /* a */
        vmovd xmm13, esi
        vpbroadcastd ymm13, xmm13
        vpor ymm12, ymm13, ymmword ptr [rip + .Lv_alpha]        /* the color, opaque */
        vpunpcklbw ymm13, ymm13, ymm15          /* its channels as words */
        vmovdqu ymm11, ymmword ptr [rip + .Lv_256w]
        vpbroadcastw ymm10, word ptr [rip + .Lw_127]
        vpbroadcastw ymm9, word ptr [rip + .Lw_8081]
.Lpa_crow:
        xor ecx, ecx
        /* to the next covered pixel: 64 bytes at a time, then the half and the byte it is in */
.Lpa_cskip:
        vmovdqu ymm0, ymmword ptr [r13 + rcx]
        vpor ymm0, ymm0, ymmword ptr [r13 + rcx + 32]
        vptest ymm0, ymm0
        jnz 1f
        add rcx, 64
.Lpa_cmore:
        cmp rcx, rbp
        jb .Lpa_cskip
        jmp .Lpa_crow_next
1:      vpcmpeqb ymm0, ymm15, ymmword ptr [r13 + rcx]
        vpmovmskb eax, ymm0                     /* a bit per empty byte */
        inc eax
        jnz 2f
        add rcx, 32
        jmp 1b
2:      bsf eax, eax
        add rcx, rax
.Lpa_cg:
        mov rdx, rbp
        sub rdx, rcx                            /* pixels left in the row */
        jle .Lpa_crow_next
        mov rax, qword ptr [r13 + rcx]
        cmp rdx, 8
        jae .Lpa_c8
        /* fewer than eight: the row's last eight pixels, their bytes moved up so that
         * the pixels done before get 0 and stay as they are */
        lea ecx, [rdx*8]
        neg ecx
        shl rax, cl
        lea rcx, [rbp - 8]
.Lpa_c8:
        mov qword ptr [r13 + rcx], 0            /* the mask is left zeroed */
        cmp rax, r8
        je .Lpa_cfull
        vmovq xmm0, rax
        vpmovzxbw xmm0, xmm0                    /* v */
        vpmullw xmm0, xmm0, xmm14
        vpaddw xmm0, xmm0, xmm10
        vpmulhuw xmm0, xmm0, xmm9
        vpsrlw xmm0, xmm0, 7                    /* coverage times alpha */
        vpsrlw xmm1, xmm0, 7
        vpaddw xmm0, xmm0, xmm1                 /* w, 0..256 */
        vpmovzxwd ymm0, xmm0
        vpcmpgtd ymm1, ymm0, ymm15
        vpslld ymm1, ymm1, 24                   /* alpha 255, except where w = 0 */
        vpshufb ymm2, ymm0, ymmword ptr [rip + .Lv_wlo]
        vpshufb ymm0, ymm0, ymmword ptr [rip + .Lv_whi]
        vmovdqu ymm3, ymmword ptr [r14 + rcx*4] /* destination */
        vpunpcklbw ymm4, ymm3, ymm15
        vpunpckhbw ymm5, ymm3, ymm15
        vmovdqa ymm6, ymm13                     /* color to lay down */
        vmovdqa ymm7, ymm13
        test r11d, r11d
        jz 3f
        vpmullw ymm6, ymm4, ymm13               /* marker: the destination times the color */
        vpmullw ymm7, ymm5, ymm13
        vpaddw ymm6, ymm6, ymm10
        vpaddw ymm7, ymm7, ymm10
        vpmulhuw ymm6, ymm6, ymm9
        vpmulhuw ymm7, ymm7, ymm9
        vpsrlw ymm6, ymm6, 7
        vpsrlw ymm7, ymm7, 7
3:      vpsubw ymm3, ymm11, ymm2                /* 256 - w */
        vpsubw ymm8, ymm11, ymm0
        vpmullw ymm4, ymm4, ymm3
        vpmullw ymm5, ymm5, ymm8
        vpmullw ymm6, ymm6, ymm2
        vpmullw ymm7, ymm7, ymm0
        vpaddw ymm4, ymm4, ymm6
        vpaddw ymm5, ymm5, ymm7
        vpsrlw ymm4, ymm4, 8
        vpsrlw ymm5, ymm5, 8
        vpackuswb ymm4, ymm4, ymm5
        vpor ymm4, ymm4, ymm1
        vmovdqu ymmword ptr [r14 + rcx*4], ymm4
.Lpa_cnext:
        add rcx, 8
        cmp byte ptr [r13 + rcx], 0
        jne .Lpa_cg
        jmp .Lpa_cmore
.Lpa_cfull:
        vmovdqu ymmword ptr [r14 + rcx*4], ymm12
        jmp .Lpa_cnext
.Lpa_crow_next:
        add r13, rbp
        add r14, r15
        dec dword ptr [rsp + PL_BH]
        jnz .Lpa_crow
        vzeroupper
        jmp .Lpl_done

.Lpl_crow:
        xor ecx, ecx
.Lpl_cx:
        lea rax, [rcx + 8]                      /* skip eight empty bytes at a time */
        cmp rax, rbp
        ja .Lpl_c1
        cmp qword ptr [r13 + rcx], 0
        jne .Lpl_c1
        mov rcx, rax
        jmp .Lpl_cx
.Lpl_c1:
        cmp rcx, rbp
        jae .Lpl_crow_next
        movzx eax, byte ptr [r13 + rcx]
        test eax, eax
        jz .Lpl_cnext
        imul eax, edi
        add eax, 127
        imul rax, r10
        shr rax, 39                             /* coverage times alpha */
        test eax, eax
        jz .Lpl_cnext
        mov r8d, dword ptr [r14 + rcx*4]        /* destination */
        mov r9d, esi                            /* color to lay down */
        test r11d, r11d
        jz 6f
        /* marker: multiply the destination by the color, per channel */
        movzx ebx, r8b
        movzx r12d, sil
        imul ebx, r12d
        add ebx, 128
        mov r12d, ebx
        shr r12d, 8
        add ebx, r12d
        shr ebx, 8
        mov r9d, ebx
        mov ebx, r8d
        shr ebx, 8
        movzx ebx, bl
        mov r12d, esi
        shr r12d, 8
        movzx r12d, r12b
        imul ebx, r12d
        add ebx, 128
        mov r12d, ebx
        shr r12d, 8
        add ebx, r12d
        shr ebx, 8
        shl ebx, 8
        or r9d, ebx
        mov ebx, r8d
        shr ebx, 16
        movzx ebx, bl
        mov r12d, esi
        shr r12d, 16
        movzx r12d, r12b
        imul ebx, r12d
        add ebx, 128
        mov r12d, ebx
        shr r12d, 8
        add ebx, r12d
        shr ebx, 8
        shl ebx, 16
        or r9d, ebx
6:
        cmp eax, 255
        jb 7f
        or r9d, 0xFF000000
        mov dword ptr [r14 + rcx*4], r9d
        jmp .Lpl_cnext
7:
        mov edx, eax
        shr edx, 7
        add eax, edx                            /* w, 0..256 */
        mov edx, 256
        sub edx, eax
        mov ebx, r9d
        and ebx, 0xFF00FF
        imul ebx, eax
        mov r12d, r8d
        and r12d, 0xFF00FF
        imul r12d, edx
        add ebx, r12d
        shr ebx, 8
        and ebx, 0xFF00FF
        and r9d, 0x00FF00
        imul r9d, eax
        and r8d, 0x00FF00
        imul r8d, edx
        add r9d, r8d
        shr r9d, 8
        and r9d, 0x00FF00
        or ebx, r9d
        or ebx, 0xFF000000
        mov dword ptr [r14 + rcx*4], ebx
.Lpl_cnext:
        inc rcx
        jmp .Lpl_cx
.Lpl_crow_next:
        add r13, rbp
        add r14, r15
        dec dword ptr [rsp + PL_BH]
        jnz .Lpl_crow
        mov rdi, qword ptr [rsp + PL_MASK]
        mov rcx, r13
        sub rcx, rdi
        xor eax, eax
        rep stosb                               /* the mask is left zeroed */
.Lpl_done:
        RESTORE_XMM6_15 PL_XMM
        add rsp, PL_FRAME
        POP_NV8
.Lpl_ret0:
        ret
ENDF

/* ---- void d_line(const Surf *s, float x0, float y0, float x1, float y1, float w, uint32_t c, int a)
 * rcx = s, xmm1 = x0, xmm2 = y0, xmm3 = x1, then y1, w, c, a on the stack. */

FUNC d_line
        ALLOC 0x58
        ENDPROLOG
        movss dword ptr [rsp + 0x40], xmm1
        movss dword ptr [rsp + 0x44], xmm2
        movss dword ptr [rsp + 0x48], xmm3
        movss xmm0, dword ptr [rsp + 0x58 + 40]
        movss dword ptr [rsp + 0x4C], xmm0
        movss xmm3, dword ptr [rsp + 0x58 + 48]         /* w */
        mov eax, dword ptr [rsp + 0x58 + 56]
        mov dword ptr [rsp + 0x20], eax                 /* c */
        mov eax, dword ptr [rsp + 0x58 + 64]
        mov dword ptr [rsp + 0x28], eax                 /* a */
        mov byte ptr [rsp + 0x30], 0                    /* not multiplying */
        lea rdx, [rsp + 0x40]
        mov r8d, 2
        call d_polyline
        add rsp, 0x58
        ret
ENDF

/* ---- void d_ellipse(const Surf *s, float cx, float cy, float rx, float ry, float w, uint32_t c, int a)
 * rcx = s, xmm1 = cx, xmm2 = cy, xmm3 = rx, then ry, w, c, a on the stack.
 *
 * Distance to the center-line ellipse uses the k0*(k0-1)/k1 approximation, which
 * is accurate near the curve. Each row only walks the ring, never the interior.
 * Flatter than 0.75 in either direction it is drawn as a line. */

#define EL_N 0x138
#define EL_ARG(o) (EL_N + 64 + (o))
#define EL_CY 0x20
#define EL_IRY2 0x24
#define EL_OX 0x28
#define EL_OY2 0x2C
#define EL_IX 0x30
#define EL_IY 0x34
#define EL_IY2 0x38
#define EL_INNER 0x3C
#define EL_BL 0x40
#define EL_BR 0x44
#define EL_BB 0x48
#define EL_NSP 0x4C
#define EL_SP 0x50              /* up to two spans, (start, end) floats */
#define EL_STR 0x60             /* bytes per row */
#define EL_LVL 0x68             /* draw_cpu */
#define EL_XMM 0x70
#define EL_CW 0x110             /* color words for PLOT8 */

FUNC d_ellipse
        movss xmm0, dword ptr [rsp + 40]        /* ry */
        movss xmm4, dword ptr [rip + .Lf_075]
        ucomiss xmm4, xmm3                      /* rx < 0.75 */
        ja 1f
        ucomiss xmm4, xmm0                      /* ry < 0.75 */
        jbe 2f
1:      /* d_line(s, cx - rx, cy - ry, cx + rx, cy + ry, w, c, a): w, c, a are already in place */
        movaps xmm4, xmm1
        addss xmm4, xmm3                        /* cx + rx */
        movaps xmm5, xmm2
        addss xmm5, xmm0                        /* cy + ry */
        movss dword ptr [rsp + 40], xmm5
        subss xmm1, xmm3
        subss xmm2, xmm0
        movaps xmm3, xmm4
        jmp d_line
2:      PUSH_NV8
        ALLOC EL_N
        SAVE_XMM6_15 EL_XMM
        ENDPROLOG
        mov rbx, rcx
        movss xmm6, xmm1                        /* cx */
        movss dword ptr [rsp + EL_CY], xmm2
        movss xmm12, dword ptr [rip + .Lv_half]
        movss xmm13, dword ptr [rip + .Lv_one]
        movss xmm4, dword ptr [rsp + EL_ARG(48)] /* w */
        mulss xmm4, xmm12                       /* hw = w * 0.5 */
        ucomiss xmm12, xmm4                     /* hw < 0.5: 0.5 */
        jbe 3f
        movaps xmm4, xmm12
3:
        movaps xmm10, xmm4
        addss xmm10, xmm12                      /* hw + 0.5 */
        movaps xmm5, xmm3
        addss xmm5, xmm4
        addss xmm5, xmm13                       /* ox = rx + hw + 1 */
        movss dword ptr [rsp + EL_OX], xmm5
        movaps xmm8, xmm0
        addss xmm8, xmm4
        addss xmm8, xmm13                       /* oy = ry + hw + 1 */
        movaps xmm9, xmm3
        subss xmm9, xmm4
        subss xmm9, xmm13                       /* ix = rx - hw - 1 */
        movss dword ptr [rsp + EL_IX], xmm9
        movaps xmm11, xmm0
        subss xmm11, xmm4
        subss xmm11, xmm13                      /* iy = ry - hw - 1 */
        movss dword ptr [rsp + EL_IY], xmm11
        /* inner ring exists: ix > 0 && iy > 0 */
        xor eax, eax
        xorps xmm14, xmm14
        ucomiss xmm9, xmm14
        jbe 4f
        ucomiss xmm11, xmm14
        jbe 4f
        mov eax, 1
4:      mov dword ptr [rsp + EL_INNER], eax
        movaps xmm14, xmm11
        mulss xmm14, xmm11
        movss dword ptr [rsp + EL_IY2], xmm14   /* iy * iy */
        movaps xmm14, xmm8
        mulss xmm14, xmm8
        movss dword ptr [rsp + EL_OY2], xmm14   /* oy * oy */
        movaps xmm7, xmm3
        mulss xmm7, xmm3
        movaps xmm14, xmm13
        divss xmm14, xmm7
        movaps xmm7, xmm14                      /* irx2 = 1 / (rx * rx) */
        movaps xmm14, xmm0
        mulss xmm14, xmm0
        movaps xmm15, xmm13
        divss xmm15, xmm14
        movss dword ptr [rsp + EL_IRY2], xmm15  /* iry2 */
        /* box: floor(cx - ox), floor(cy - oy), ceil(cx + ox), ceil(cy + oy), clipped */
        movaps xmm0, xmm6
        subss xmm0, xmm5
        FLOORI eax, xmm0, xmm1
        movss xmm0, dword ptr [rsp + EL_CY]
        subss xmm0, xmm8
        FLOORI ecx, xmm0, xmm1
        movaps xmm0, xmm6
        addss xmm0, xmm5
        CEILI edx, xmm0, xmm1
        movss xmm0, dword ptr [rsp + EL_CY]
        addss xmm0, xmm8
        CEILI r8d, xmm0, xmm1
        cmp eax, dword ptr [rbx + SURF_CL]
        cmovl eax, dword ptr [rbx + SURF_CL]
        cmp ecx, dword ptr [rbx + SURF_CT]
        cmovl ecx, dword ptr [rbx + SURF_CT]
        cmp edx, dword ptr [rbx + SURF_CR]
        cmovg edx, dword ptr [rbx + SURF_CR]
        cmp r8d, dword ptr [rbx + SURF_CB]
        cmovg r8d, dword ptr [rbx + SURF_CB]
        cmp edx, eax
        jle .Lel_done
        cmp r8d, ecx
        jle .Lel_done
        mov dword ptr [rsp + EL_BL], eax
        mov dword ptr [rsp + EL_BR], edx
        mov dword ptr [rsp + EL_BB], r8d
        mov r12d, ecx                           /* y */
        /* rsi = pixel (0, y) */
        movsxd rdx, dword ptr [rbx + SURF_STRIDE]
        mov eax, ecx
        sub eax, dword ptr [rbx + SURF_OY]
        cdqe
        imul rax, rdx
        movsxd rcx, dword ptr [rbx + SURF_OX]
        sub rax, rcx
        mov rsi, qword ptr [rbx + SURF_PX]
        lea rsi, [rsi + rax*4]
        shl rdx, 2
        mov qword ptr [rsp + EL_STR], rdx
        cvtsi2ss xmm11, dword ptr [rsp + EL_ARG(64)]    /* (float)a */
        mov r15d, dword ptr [rsp + EL_ARG(56)]          /* color */
        movss xmm14, dword ptr [rip + .Lf_1em9]
        movaps xmm15, xmmword ptr [rip + .Lk_abs]
        CPU_LEVEL
        mov dword ptr [rsp + EL_LVL], eax
        cmp eax, 2
        jne .Lel_row
        mov eax, r15d
        COLOR_WORDS EL_CW
.Lel_row:
        xorps xmm0, xmm0                        /* no dependency on the last pixel */
        cvtsi2ss xmm0, r12d
        addss xmm0, xmm12
        subss xmm0, dword ptr [rsp + EL_CY]     /* fy */
        movaps xmm1, xmm0
        mulss xmm1, xmm0                        /* fy * fy */
        movaps xmm2, xmm1
        divss xmm2, dword ptr [rsp + EL_OY2]
        movaps xmm3, xmm13
        subss xmm3, xmm2                        /* t = 1 - fy^2 / oy^2 */
        xorps xmm2, xmm2
        ucomiss xmm3, xmm2
        jbe .Lel_next
        sqrtss xmm3, xmm3
        mulss xmm3, dword ptr [rsp + EL_OX]     /* xo */
        movaps xmm8, xmm1
        mulss xmm8, dword ptr [rsp + EL_IRY2]   /* qy = fy * fy * iry2 */
        movaps xmm9, xmm8
        mulss xmm9, dword ptr [rsp + EL_IRY2]   /* qy * iry2 */
        cmp dword ptr [rsp + EL_INNER], 0
        je .Lel_one
        movaps xmm2, xmm0
        andps xmm2, xmm15                       /* |fy| */
        movss xmm4, dword ptr [rsp + EL_IY]
        ucomiss xmm4, xmm2                      /* |fy| < iy */
        jbe .Lel_one
        movaps xmm4, xmm1
        divss xmm4, dword ptr [rsp + EL_IY2]
        movaps xmm5, xmm13
        subss xmm5, xmm4
        sqrtss xmm5, xmm5
        mulss xmm5, dword ptr [rsp + EL_IX]     /* xi */
        xorps xmm4, xmm4
        ucomiss xmm5, xmm4
        jbe .Lel_one
        /* two spans: [cx - xo, cx - xi] and [cx + xi, cx + xo] */
        movaps xmm4, xmm6
        subss xmm4, xmm3
        movss dword ptr [rsp + EL_SP + 0], xmm4
        movaps xmm4, xmm6
        subss xmm4, xmm5
        movss dword ptr [rsp + EL_SP + 4], xmm4
        movaps xmm4, xmm6
        addss xmm4, xmm5
        movss dword ptr [rsp + EL_SP + 8], xmm4
        movaps xmm4, xmm6
        addss xmm4, xmm3
        movss dword ptr [rsp + EL_SP + 12], xmm4
        mov dword ptr [rsp + EL_NSP], 2
        jmp .Lel_spans
.Lel_one:
        movaps xmm4, xmm6
        subss xmm4, xmm3
        movss dword ptr [rsp + EL_SP + 0], xmm4
        movaps xmm4, xmm6
        addss xmm4, xmm3
        movss dword ptr [rsp + EL_SP + 4], xmm4
        mov dword ptr [rsp + EL_NSP], 1
.Lel_spans:
        lea rbp, [rsp + EL_SP]
.Lel_span:
        movss xmm4, dword ptr [rbp]
        subss xmm4, xmm12
        xorps xmm5, xmm5                        /* FLOORI's tmp: no dependency on the last pixel */
        FLOORI r13d, xmm4, xmm5
        cmp r13d, dword ptr [rsp + EL_BL]
        cmovl r13d, dword ptr [rsp + EL_BL]
        movss xmm4, dword ptr [rbp + 4]
        addss xmm4, xmm12
        CEILI r14d, xmm4, xmm5
        cmp r14d, dword ptr [rsp + EL_BR]
        cmovg r14d, dword ptr [rsp + EL_BR]
        cmp dword ptr [rsp + EL_LVL], 2
        jne .Lel_px
        /* AVX2: eight pixels per step, the same arithmetic per lane */
        mov ecx, r14d
        sub ecx, r13d
        jle .Lel_span_next
        vbroadcastss ymm6, xmm6                 /* cx */
        vbroadcastss ymm7, xmm7                 /* irx2 */
        vbroadcastss ymm8, xmm8                 /* qy */
        vbroadcastss ymm9, xmm9                 /* qy * iry2 */
        vbroadcastss ymm10, xmm10               /* hw + 0.5 */
        vbroadcastss ymm11, xmm11               /* (float)a */
        vbroadcastss ymm12, xmm12               /* 0.5 */
        vbroadcastss ymm13, xmm13               /* 1 */
        vmovd xmm0, r13d
        vpbroadcastd ymm14, xmm0
        vpaddd ymm14, ymm14, ymmword ptr [rip + .Lv_iota]       /* x of each lane */
        movsxd rdi, r13d
        lea rdi, [rsi + rdi*4]
.Lel_v8:
        vcvtdq2ps ymm0, ymm14
        vaddps ymm0, ymm0, ymm12
        vsubps ymm0, ymm0, ymm6                 /* px */
        vmulps ymm0, ymm0, ymm0
        vmulps ymm0, ymm0, ymm7                 /* qx */
        vaddps ymm1, ymm0, ymm8
        vsqrtps ymm1, ymm1                      /* k0 */
        vmulps ymm0, ymm0, ymm7
        vaddps ymm0, ymm0, ymm9
        vsqrtps ymm0, ymm0                      /* k1 */
        vcmpltps ymm2, ymm0, ymmword ptr [rip + .Lv_1em9]
        vpcmpeqd ymm3, ymm3, ymm3
        vpxor ymm2, ymm2, ymm3                  /* not k1 < 1e-9: not skipped */
        vsubps ymm3, ymm1, ymm13
        vmulps ymm3, ymm3, ymm1                 /* k0 * (k0 - 1) */
        vdivps ymm3, ymm3, ymm0                 /* d */
        vbroadcastss ymm0, dword ptr [rip + .Lk_abs]
        vandps ymm3, ymm3, ymm0
        vsubps ymm3, ymm10, ymm3                /* hw + 0.5 - |d| */
        vxorps ymm4, ymm4, ymm4
        vmaxps ymm3, ymm3, ymm4
        vminps ymm3, ymm3, ymm13                /* cov */
        cmp ecx, 8
        jae 1f
        lea rax, [rip + .Lv_lanes]
        mov edx, ecx
        shl edx, 5
        vpand ymm2, ymm2, ymmword ptr [rax + rdx]
1:      PLOT8 ymm3, ymm2, ymm11, ymm12, EL_CW
        add rdi, 32
        vpaddd ymm14, ymm14, ymmword ptr [rip + .Lv_eight]
        sub ecx, 8
        jg .Lel_v8
        vzeroupper
        jmp .Lel_span_next
.Lel_px:
        cmp r13d, r14d
        jge .Lel_span_next
        xorps xmm0, xmm0                        /* no dependency on the last pixel */
        cvtsi2ss xmm0, r13d
        addss xmm0, xmm12
        subss xmm0, xmm6                        /* px */
        mulss xmm0, xmm0
        mulss xmm0, xmm7                        /* qx = px * px * irx2 */
        movaps xmm1, xmm0
        addss xmm1, xmm8
        sqrtss xmm1, xmm1                       /* k0 */
        mulss xmm0, xmm7
        addss xmm0, xmm9
        sqrtss xmm0, xmm0                       /* k1 */
        ucomiss xmm0, xmm14
        jb .Lel_px_next
        movaps xmm2, xmm1
        subss xmm2, xmm13
        mulss xmm2, xmm1                        /* k0 * (k0 - 1) */
        divss xmm2, xmm0                        /* d */
        andps xmm2, xmm15
        movaps xmm3, xmm10
        subss xmm3, xmm2                        /* hw + 0.5 - |d| */
        xorps xmm4, xmm4
        maxss xmm3, xmm4
        minss xmm3, xmm13                       /* cov */
        ucomiss xmm3, xmm4
        jbe .Lel_px_next
        movsxd rdi, r13d                        /* x may be negative */
        lea rdi, [rsi + rdi*4]
        PLOT rdi, r15d, xmm3, xmm11, xmm12, eax, ecx, edx, r8d, r9d
.Lel_px_next:
        inc r13d
        jmp .Lel_px
.Lel_span_next:
        add rbp, 8
        dec dword ptr [rsp + EL_NSP]
        jnz .Lel_span
.Lel_next:
        add rsi, qword ptr [rsp + EL_STR]
        inc r12d
        cmp r12d, dword ptr [rsp + EL_BB]
        jl .Lel_row
.Lel_done:
        RESTORE_XMM6_15 EL_XMM
        add rsp, EL_N
        POP_NV8
        ret
ENDF

/* ---- void d_disc(const Surf *s, float cx, float cy, float r, uint32_t c, int a) -------------
 * rcx = s, xmm1 = cx, xmm2 = cy, xmm3 = r, then c, a on the stack. */

#define DI_N 0xF0
#define DI_ARG(o) (DI_N + 56 + (o))
#define DI_BL 0x20
#define DI_BB 0x24
#define DI_LVL 0x28
#define DI_STR 0x30
#define DI_XMM 0x40             /* xmm6-14 */
#define DI_CW 0xD0              /* color words for PLOT8 */

FUNC d_disc
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        ALLOC DI_N
        SAVEXMM xmm6, DI_XMM + 0x00
        SAVEXMM xmm7, DI_XMM + 0x10
        SAVEXMM xmm8, DI_XMM + 0x20
        SAVEXMM xmm9, DI_XMM + 0x30
        SAVEXMM xmm10, DI_XMM + 0x40
        SAVEXMM xmm11, DI_XMM + 0x50
        SAVEXMM xmm12, DI_XMM + 0x60
        SAVEXMM xmm13, DI_XMM + 0x70
        SAVEXMM xmm14, DI_XMM + 0x80
        ENDPROLOG
        mov rbx, rcx
        movaps xmm6, xmm1                       /* cx */
        movaps xmm7, xmm2                       /* cy */
        movss xmm11, dword ptr [rip + .Lv_half]
        movss xmm12, dword ptr [rip + .Lv_one]
        /* box: floor(cx - r - 1), floor(cy - r - 1), ceil(cx + r + 1), ceil(cy + r + 1) */
        movaps xmm0, xmm6
        subss xmm0, xmm3
        subss xmm0, xmm12
        FLOORI eax, xmm0, xmm4
        movaps xmm0, xmm7
        subss xmm0, xmm3
        subss xmm0, xmm12
        FLOORI ecx, xmm0, xmm4
        movaps xmm0, xmm6
        addss xmm0, xmm3
        addss xmm0, xmm12
        CEILI edx, xmm0, xmm4
        movaps xmm0, xmm7
        addss xmm0, xmm3
        addss xmm0, xmm12
        CEILI r8d, xmm0, xmm4
        cmp eax, dword ptr [rbx + SURF_CL]
        cmovl eax, dword ptr [rbx + SURF_CL]
        cmp ecx, dword ptr [rbx + SURF_CT]
        cmovl ecx, dword ptr [rbx + SURF_CT]
        cmp edx, dword ptr [rbx + SURF_CR]
        cmovg edx, dword ptr [rbx + SURF_CR]
        cmp r8d, dword ptr [rbx + SURF_CB]
        cmovg r8d, dword ptr [rbx + SURF_CB]
        cmp edx, eax
        jle .Ldi_done
        cmp r8d, ecx
        jle .Ldi_done
        mov dword ptr [rsp + DI_BL], eax
        mov r14d, edx                           /* box.right */
        mov dword ptr [rsp + DI_BB], r8d
        mov r12d, ecx                           /* y */
        movsxd rdx, dword ptr [rbx + SURF_STRIDE]
        mov eax, ecx
        sub eax, dword ptr [rbx + SURF_OY]
        cdqe
        imul rax, rdx
        movsxd rcx, dword ptr [rbx + SURF_OX]
        sub rax, rcx
        mov rsi, qword ptr [rbx + SURF_PX]
        lea rsi, [rsi + rax*4]                  /* pixel (0, y) */
        shl rdx, 2
        mov qword ptr [rsp + DI_STR], rdx
        /* in = r - 0.5; in2 = in > 0 ? in * in : 0; r + 0.5 */
        movaps xmm8, xmm3
        subss xmm8, xmm11
        xorps xmm0, xmm0
        ucomiss xmm8, xmm0
        jbe 1f
        mulss xmm8, xmm8
        jmp 2f
1:      xorps xmm8, xmm8
2:      movaps xmm9, xmm3
        addss xmm9, xmm11
        cvtsi2ss xmm10, dword ptr [rsp + DI_ARG(48)]    /* (float)a */
        mov r15d, dword ptr [rsp + DI_ARG(40)]          /* color */
        CPU_LEVEL
        mov dword ptr [rsp + DI_LVL], eax
        cmp eax, 2
        jne .Ldi_row
        mov eax, r15d
        COLOR_WORDS DI_CW
.Ldi_row:
        xorps xmm13, xmm13
        cvtsi2ss xmm13, r12d
        addss xmm13, xmm11
        subss xmm13, xmm7
        mulss xmm13, xmm13                      /* dy * dy */
        mov r13d, dword ptr [rsp + DI_BL]
        cmp dword ptr [rsp + DI_LVL], 2
        jne .Ldi_px
        /* AVX2: eight pixels per step */
        mov ecx, r14d
        sub ecx, r13d
        vbroadcastss ymm6, xmm6                 /* cx */
        vbroadcastss ymm8, xmm8                 /* in2 */
        vbroadcastss ymm9, xmm9                 /* r + 0.5 */
        vbroadcastss ymm10, xmm10               /* (float)a */
        vbroadcastss ymm11, xmm11               /* 0.5 */
        vbroadcastss ymm12, xmm12               /* 1 */
        vbroadcastss ymm13, xmm13               /* dy * dy */
        vmovd xmm0, r13d
        vpbroadcastd ymm14, xmm0
        vpaddd ymm14, ymm14, ymmword ptr [rip + .Lv_iota]
        movsxd rdi, r13d
        lea rdi, [rsi + rdi*4]
.Ldi_v8:
        vcvtdq2ps ymm0, ymm14
        vaddps ymm0, ymm0, ymm11
        vsubps ymm0, ymm0, ymm6
        vmulps ymm0, ymm0, ymm0
        vaddps ymm0, ymm0, ymm13                /* d2 */
        vcmpleps ymm1, ymm0, ymm8               /* inside: coverage 1 */
        vsqrtps ymm0, ymm0
        vsubps ymm3, ymm9, ymm0
        vxorps ymm4, ymm4, ymm4
        vmaxps ymm3, ymm3, ymm4
        vminps ymm3, ymm3, ymm12
        vblendvps ymm3, ymm3, ymm12, ymm1       /* cov */
        vpcmpeqd ymm2, ymm2, ymm2
        cmp ecx, 8
        jae 4f
        lea rax, [rip + .Lv_lanes]
        mov edx, ecx
        shl edx, 5
        vpand ymm2, ymm2, ymmword ptr [rax + rdx]
4:      PLOT8 ymm3, ymm2, ymm10, ymm11, DI_CW
        add rdi, 32
        vpaddd ymm14, ymm14, ymmword ptr [rip + .Lv_eight]
        sub ecx, 8
        jg .Ldi_v8
        vzeroupper
        jmp .Ldi_row_next
.Ldi_px:
        xorps xmm0, xmm0                        /* no dependency on the last pixel */
        cvtsi2ss xmm0, r13d
        addss xmm0, xmm11
        subss xmm0, xmm6
        mulss xmm0, xmm0
        addss xmm0, xmm13                       /* d2 */
        movaps xmm1, xmm12                      /* inside: coverage 1 */
        ucomiss xmm0, xmm8
        jbe 3f
        sqrtss xmm0, xmm0
        movaps xmm1, xmm9
        subss xmm1, xmm0
        xorps xmm0, xmm0
        maxss xmm1, xmm0
        minss xmm1, xmm12
3:      movsxd rdi, r13d                        /* x may be negative */
        lea rdi, [rsi + rdi*4]
        PLOT rdi, r15d, xmm1, xmm10, xmm11, eax, ecx, edx, r8d, r9d
        inc r13d
        cmp r13d, r14d
        jl .Ldi_px
.Ldi_row_next:
        add rsi, qword ptr [rsp + DI_STR]
        inc r12d
        cmp r12d, dword ptr [rsp + DI_BB]
        jl .Ldi_row
.Ldi_done:
        movaps xmm6, xmmword ptr [rsp + DI_XMM + 0x00]
        movaps xmm7, xmmword ptr [rsp + DI_XMM + 0x10]
        movaps xmm8, xmmword ptr [rsp + DI_XMM + 0x20]
        movaps xmm9, xmmword ptr [rsp + DI_XMM + 0x30]
        movaps xmm10, xmmword ptr [rsp + DI_XMM + 0x40]
        movaps xmm11, xmmword ptr [rsp + DI_XMM + 0x50]
        movaps xmm12, xmmword ptr [rsp + DI_XMM + 0x60]
        movaps xmm13, xmmword ptr [rsp + DI_XMM + 0x70]
        movaps xmm14, xmmword ptr [rsp + DI_XMM + 0x80]
        add rsp, DI_N
        pop r15
        pop r14
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* ---- convex polygons --------------------------------------------------------------------
 * An edge is {nx, ny, k} (12 bytes): unit outward normal and offset, so the signed
 * distance of a point is nx * x + ny * y - k; inside a convex polygon all are <= 0. */

/* eax = edges_of(rcx = xy, edx = n, r8 = edges): degenerate edges are skipped.
 * Uses the caller's home slots for the centroid. */
SFUNC edges_of
        ENDPROLOG
        xorps xmm0, xmm0                /* centroid */
        xorps xmm1, xmm1
        xor eax, eax
1:      cmp eax, edx
        jge 2f
        addss xmm0, dword ptr [rcx + rax*8]
        addss xmm1, dword ptr [rcx + rax*8 + 4]
        inc eax
        jmp 1b
2:      cvtsi2ss xmm2, edx
        divss xmm0, xmm2
        divss xmm1, xmm2
        movss dword ptr [rsp + 8], xmm0
        movss dword ptr [rsp + 12], xmm1
        xor r9d, r9d                    /* i */
        xor eax, eax                    /* m */
3:      cmp r9d, edx
        jge 9f
        lea r10d, [r9 + 1]
        cmp r10d, edx
        jl 4f
        xor r10d, r10d                  /* j = (i + 1) % n */
4:      movss xmm2, dword ptr [rcx + r9*8]      /* x0 */
        movss xmm3, dword ptr [rcx + r9*8 + 4]  /* y0 */
        movss xmm4, dword ptr [rcx + r10*8]
        subss xmm4, xmm2                        /* ex */
        movss xmm5, dword ptr [rcx + r10*8 + 4]
        subss xmm5, xmm3                        /* ey */
        movaps xmm0, xmm4
        mulss xmm0, xmm4
        movaps xmm1, xmm5
        mulss xmm1, xmm5
        addss xmm0, xmm1
        sqrtss xmm0, xmm0                       /* l */
        ucomiss xmm0, dword ptr [rip + .Lf_1em4]
        jb 8f
        movaps xmm1, xmm5
        divss xmm1, xmm0                        /* nx = ey / l */
        xorps xmm4, xmmword ptr [rip + .Lk_sign]
        divss xmm4, xmm0                        /* ny = -ex / l */
        mulss xmm2, xmm1
        mulss xmm3, xmm4
        addss xmm2, xmm3                        /* k = nx * x0 + ny * y0 */
        movss xmm0, dword ptr [rsp + 8]
        mulss xmm0, xmm1
        movss xmm3, dword ptr [rsp + 12]
        mulss xmm3, xmm4
        addss xmm0, xmm3
        subss xmm0, xmm2                        /* nx * cx + ny * cy - k */
        xorps xmm3, xmm3
        ucomiss xmm0, xmm3
        jbe 5f
        movaps xmm3, xmmword ptr [rip + .Lk_sign]       /* normal points inwards: flip */
        xorps xmm1, xmm3
        xorps xmm4, xmm3
        xorps xmm2, xmm3
5:      imul r11d, eax, 12
        movss dword ptr [r8 + r11], xmm1
        movss dword ptr [r8 + r11 + 4], xmm4
        movss dword ptr [r8 + r11 + 8], xmm2
        inc eax
8:      inc r9d
        jmp 3b
9:      ret
ENDF

/* A conservative span of one row: eax = first and edx = end (exclusive) column that
 * may lie within 0.5 of the polygon, given rcx = edges, edx = m, xmm1 = py,
 * r8d / r9d = the row's limits. Exact per-pixel tests follow, so the span only has
 * to be wide enough: every bound gets 2-3 pixels of slack, and near-horizontal
 * edges (|nx| < 0.01) do not narrow it at all. */
SFUNC conv_span
        ENDPROLOG
        mov r10d, edx
        mov eax, r8d                    /* lo */
        mov edx, r9d                    /* hi */
        cvtsi2ss xmm4, r8d
        subss xmm4, dword ptr [rip + .Lf_16]    /* float limits for the bounds */
        cvtsi2ss xmm5, r9d
        addss xmm5, dword ptr [rip + .Lf_16]
1:      test r10d, r10d
        jz 9f
        movss xmm0, dword ptr [rcx]             /* nx */
        movaps xmm2, xmm0
        andps xmm2, xmmword ptr [rip + .Lk_abs]
        ucomiss xmm2, dword ptr [rip + .Lf_001]
        jb 8f
        movss xmm2, dword ptr [rcx + 8]         /* k */
        addss xmm2, dword ptr [rip + .Lv_half]
        movss xmm3, dword ptr [rcx + 4]
        mulss xmm3, xmm1
        subss xmm2, xmm3                        /* 0.5 + k - ny * py */
        divss xmm2, xmm0                        /* the px where the distance is 0.5 */
        subss xmm2, dword ptr [rip + .Lv_half]  /* as a column */
        maxss xmm2, xmm4
        minss xmm2, xmm5
        FLOORI r11d, xmm2, xmm3
        xorps xmm3, xmm3
        ucomiss xmm0, xmm3
        jbe 2f
        add r11d, 3                             /* nx > 0: columns left of the bound */
        cmp r11d, edx
        cmovl edx, r11d
        jmp 8f
2:      sub r11d, 2                             /* nx < 0: columns right of it */
        cmp r11d, eax
        cmovg eax, r11d
8:      add rcx, 12
        dec r10d
        jmp 1b
9:      ret
ENDF

/* eax = poly_box(rcx = s, rdx = xy, r8d = n, r9 = RECT *out): the bounding box of the
 * points widened by 1, clipped; 0 if empty. */
SFUNC poly_box
        ENDPROLOG
        movss xmm0, dword ptr [rdx]
        movaps xmm2, xmm0
        movss xmm1, dword ptr [rdx + 4]
        movaps xmm3, xmm1
        mov eax, 1
1:      cmp eax, r8d
        jge 2f
        minss xmm0, dword ptr [rdx + rax*8]
        maxss xmm2, dword ptr [rdx + rax*8]
        minss xmm1, dword ptr [rdx + rax*8 + 4]
        maxss xmm3, dword ptr [rdx + rax*8 + 4]
        inc eax
        jmp 1b
2:      movss xmm4, dword ptr [rip + .Lv_one]
        subss xmm0, xmm4
        subss xmm1, xmm4
        addss xmm2, xmm4
        addss xmm3, xmm4
        FLOORI eax, xmm0, xmm5
        FLOORI r10d, xmm1, xmm5
        CEILI r11d, xmm2, xmm5
        CEILI edx, xmm3, xmm5
        cmp eax, dword ptr [rcx + SURF_CL]
        cmovl eax, dword ptr [rcx + SURF_CL]
        cmp r10d, dword ptr [rcx + SURF_CT]
        cmovl r10d, dword ptr [rcx + SURF_CT]
        cmp r11d, dword ptr [rcx + SURF_CR]
        cmovg r11d, dword ptr [rcx + SURF_CR]
        cmp edx, dword ptr [rcx + SURF_CB]
        cmovg edx, dword ptr [rcx + SURF_CB]
        mov dword ptr [r9 + RC_L], eax
        mov dword ptr [r9 + RC_T], r10d
        mov dword ptr [r9 + RC_R], r11d
        mov dword ptr [r9 + RC_B], edx
        cmp r11d, eax
        jle 3f
        cmp edx, r10d
        jle 3f
        mov eax, 1
        ret
3:      xor eax, eax
        ret
ENDF

/* out = max over the cnt edges of nx * px + ny * py - k (cnt must hold the edge
 * count, clobbered), rowc = the row's ny * py values. Starts from -1e30. */
.macro POLY_DIST edges, rowc, px, out, tmp, cnt, ptr, rc
        movss \out, dword ptr [rip + .Lf_m1e30]
        mov \ptr, \edges
        mov \rc, \rowc
77:     movss \tmp, dword ptr [\ptr]
        mulss \tmp, \px
        addss \tmp, dword ptr [\rc]
        subss \tmp, dword ptr [\ptr + 8]
        maxss \out, \tmp
        add \ptr, 12
        add \rc, 4
        dec \cnt
        jnz 77b
.endm

/* ---- void d_convex(const Surf *s, const float *xy, int n, uint32_t c, int a) ---------------
 * Filled convex polygon of 3 to 8 points, anti-aliased by the distance to its edges. */

#define CV_N 0xE8
#define CV_ARG(o) (CV_N + 64 + (o))
#define CV_E 0x20               /* edges[8] */
#define CV_ROWC 0x80            /* ny * py per edge */
#define CV_BOX 0xA0
#define CV_STR 0xB0
#define CV_M 0xB8
#define CV_XMM 0xC0

FUNC d_convex
        cmp r8d, 3
        jl .Lcv_ret0
        cmp r8d, 8
        jg .Lcv_ret0
        PUSH_NV8
        ALLOC CV_N
        SAVEXMM xmm6, CV_XMM + 0x00
        SAVEXMM xmm7, CV_XMM + 0x10
        ENDPROLOG
        mov rbx, rcx
        mov rsi, rdx
        mov r12d, r8d
        mov r15d, r9d                           /* color */
        mov rcx, rsi
        mov edx, r12d
        lea r8, [rsp + CV_E]
        call edges_of
        cmp eax, 3
        jl .Lcv_done
        mov dword ptr [rsp + CV_M], eax
        mov rcx, rbx
        mov rdx, rsi
        mov r8d, r12d
        lea r9, [rsp + CV_BOX]
        call poly_box
        test eax, eax
        jz .Lcv_done
        cvtsi2ss xmm6, dword ptr [rsp + CV_ARG(40)]     /* (float)a */
        movss xmm7, dword ptr [rip + .Lv_half]
        mov r12d, dword ptr [rsp + CV_BOX + RC_T]       /* y */
        movsxd rdx, dword ptr [rbx + SURF_STRIDE]
        mov eax, r12d
        sub eax, dword ptr [rbx + SURF_OY]
        cdqe
        imul rax, rdx
        movsxd rcx, dword ptr [rbx + SURF_OX]
        sub rax, rcx
        mov rsi, qword ptr [rbx + SURF_PX]
        lea rsi, [rsi + rax*4]                  /* pixel (0, y) */
        shl rdx, 2
        mov qword ptr [rsp + CV_STR], rdx
.Lcv_row:
        cvtsi2ss xmm1, r12d
        addss xmm1, xmm7                        /* py */
        /* ny * py of every edge */
        mov ecx, dword ptr [rsp + CV_M]
        lea rax, [rsp + CV_E]
        lea rdx, [rsp + CV_ROWC]
1:      movss xmm0, dword ptr [rax + 4]
        mulss xmm0, xmm1
        movss dword ptr [rdx], xmm0
        add rax, 12
        add rdx, 4
        dec ecx
        jnz 1b
        lea rcx, [rsp + CV_E]
        mov edx, dword ptr [rsp + CV_M]
        mov r8d, dword ptr [rsp + CV_BOX + RC_L]
        mov r9d, dword ptr [rsp + CV_BOX + RC_R]
        call conv_span
        mov r13d, eax                           /* x */
        mov r14d, edx                           /* end */
.Lcv_px:
        cmp r13d, r14d
        jge .Lcv_next
        xorps xmm1, xmm1
        cvtsi2ss xmm1, r13d
        addss xmm1, xmm7                        /* px */
        lea rcx, [rsp + CV_E]
        lea r8, [rsp + CV_ROWC]
        mov edx, dword ptr [rsp + CV_M]
        POLY_DIST rcx, r8, xmm1, xmm0, xmm2, edx, r9, r10
        movaps xmm2, xmm7
        subss xmm2, xmm0                        /* 0.5 - distance */
        xorps xmm3, xmm3
        maxss xmm2, xmm3
        minss xmm2, dword ptr [rip + .Lv_one]   /* cov */
        ucomiss xmm2, xmm3
        jbe 2f
        movsxd rdi, r13d                        /* x may be negative */
        lea rdi, [rsi + rdi*4]
        PLOT rdi, r15d, xmm2, xmm6, xmm7, eax, ecx, edx, r8d, r9d
2:      inc r13d
        jmp .Lcv_px
.Lcv_next:
        add rsi, qword ptr [rsp + CV_STR]
        inc r12d
        cmp r12d, dword ptr [rsp + CV_BOX + RC_B]
        jl .Lcv_row
.Lcv_done:
        movaps xmm6, xmmword ptr [rsp + CV_XMM + 0x00]
        movaps xmm7, xmmword ptr [rsp + CV_XMM + 0x10]
        add rsp, CV_N
        POP_NV8
.Lcv_ret0:
        ret
ENDF

/* ---- void d_arrow(const Surf *s, float x0, float y0, float x1, float y1, float w, uint32_t c)
 * rcx = s, xmm1 = x0, xmm2 = y0, xmm3 = x1, then y1, w, c on the stack.
 * Tapered arrow: a thin-tailed shaft trapezoid unioned with a triangular head. */

#define AR_N 0x198
#define AR_ARG(o) (AR_N + 64 + (o))
#define AR_ET 0x20              /* triangle edges[3] */
#define AR_MT 0x44
#define AR_ES 0x48              /* shaft edges[4] */
#define AR_MS 0x78
#define AR_ALL 0x80             /* triangle (6 floats) then shaft (8 floats) */
#define AR_RCT 0xB8             /* ny * py per triangle edge */
#define AR_RCS 0xC4             /* per shaft edge */
#define AR_BOX 0xD4
#define AR_STR 0xE8
#define AR_XMM 0xF0

FUNC d_arrow
        PUSH_NV8
        ALLOC AR_N
        SAVE_XMM6_15 AR_XMM
        ENDPROLOG
        mov rbx, rcx
        movss xmm0, dword ptr [rsp + AR_ARG(40)]        /* y1 */
        /* dx, dy, len */
        movaps xmm4, xmm3
        subss xmm4, xmm1                        /* dx = x1 - x0 */
        movaps xmm5, xmm0
        subss xmm5, xmm2                        /* dy = y1 - y0 */
        movaps xmm6, xmm4
        mulss xmm6, xmm4
        movaps xmm7, xmm5
        mulss xmm7, xmm5
        addss xmm6, xmm7
        sqrtss xmm6, xmm6                       /* len */
        ucomiss xmm6, dword ptr [rip + .Lv_one]
        jb .Lar_done
        divss xmm4, xmm6                        /* ux */
        divss xmm5, xmm6                        /* uy */
        /* head = min(3w + 8, len * 0.7); hw = head / 2 */
        movss xmm7, dword ptr [rsp + AR_ARG(48)]        /* w */
        mulss xmm7, dword ptr [rip + .Lf_3]
        addss xmm7, dword ptr [rip + .Lf_8]
        mulss xmm6, dword ptr [rip + .Lf_0_7]
        ucomiss xmm7, xmm6
        jbe 1f
        movaps xmm7, xmm6                       /* head */
1:      /* xmm1 x0, xmm2 y0, xmm3 x1, xmm0 y1, xmm4 ux, xmm5 uy, xmm7 head */
        movss dword ptr [rsp + AR_ALL + 0], xmm3        /* tip */
        movss dword ptr [rsp + AR_ALL + 4], xmm0
        movaps xmm8, xmm4
        mulss xmm8, xmm7
        movaps xmm9, xmm3
        subss xmm9, xmm8                        /* bx = x1 - ux * head */
        movaps xmm8, xmm5
        mulss xmm8, xmm7
        movaps xmm10, xmm0
        subss xmm10, xmm8                       /* by = y1 - uy * head */
        movaps xmm11, xmm7
        mulss xmm11, dword ptr [rip + .Lv_half] /* hw */
        /* nx = -uy, ny = ux */
        movaps xmm12, xmm5
        xorps xmm12, xmmword ptr [rip + .Lk_sign]       /* nx */
        movaps xmm8, xmm12
        mulss xmm8, xmm11                       /* nx * hw */
        movaps xmm13, xmm4
        mulss xmm13, xmm11                      /* ny * hw */
        movaps xmm14, xmm9
        addss xmm14, xmm8
        movss dword ptr [rsp + AR_ALL + 8], xmm14       /* bx + nx * hw */
        movaps xmm14, xmm10
        addss xmm14, xmm13
        movss dword ptr [rsp + AR_ALL + 12], xmm14      /* by + ny * hw */
        movaps xmm14, xmm9
        subss xmm14, xmm8
        movss dword ptr [rsp + AR_ALL + 16], xmm14      /* bx - nx * hw */
        movaps xmm14, xmm10
        subss xmm14, xmm13
        movss dword ptr [rsp + AR_ALL + 20], xmm14      /* by - ny * hw */
        /* t0 = max(0.6, w * 0.2), t1 = max(t0, w * 0.5) */
        movss xmm8, dword ptr [rsp + AR_ARG(48)]
        mulss xmm8, dword ptr [rip + .Lf_0_2]
        movss xmm13, dword ptr [rip + .Lf_0_6]
        maxss xmm13, xmm8                       /* t0 */
        movss xmm8, dword ptr [rsp + AR_ARG(48)]
        mulss xmm8, dword ptr [rip + .Lv_half]
        movaps xmm14, xmm13
        maxss xmm14, xmm8                       /* t1 */
        /* ex = x1 - ux * head * 0.6, ey likewise */
        movaps xmm8, xmm4
        mulss xmm8, xmm7
        mulss xmm8, dword ptr [rip + .Lf_0_6]
        movaps xmm9, xmm3
        subss xmm9, xmm8                        /* ex */
        movaps xmm8, xmm5
        mulss xmm8, xmm7
        mulss xmm8, dword ptr [rip + .Lf_0_6]
        movaps xmm10, xmm0
        subss xmm10, xmm8                       /* ey */
        /* shaft: x0 + nx t0, y0 + ny t0, ex + nx t1, ey + ny t1, ex - nx t1, ey - ny t1, x0 - nx t0, y0 - ny t0 */
        movaps xmm8, xmm12
        mulss xmm8, xmm13                       /* nx * t0 */
        movaps xmm11, xmm4
        mulss xmm11, xmm13                      /* ny * t0 */
        movaps xmm15, xmm1
        addss xmm15, xmm8
        movss dword ptr [rsp + AR_ALL + 24], xmm15
        movaps xmm15, xmm2
        addss xmm15, xmm11
        movss dword ptr [rsp + AR_ALL + 28], xmm15
        movaps xmm15, xmm1
        subss xmm15, xmm8
        movss dword ptr [rsp + AR_ALL + 48], xmm15
        movaps xmm15, xmm2
        subss xmm15, xmm11
        movss dword ptr [rsp + AR_ALL + 52], xmm15
        movaps xmm8, xmm12
        mulss xmm8, xmm14                       /* nx * t1 */
        movaps xmm11, xmm4
        mulss xmm11, xmm14                      /* ny * t1 */
        movaps xmm15, xmm9
        addss xmm15, xmm8
        movss dword ptr [rsp + AR_ALL + 32], xmm15
        movaps xmm15, xmm10
        addss xmm15, xmm11
        movss dword ptr [rsp + AR_ALL + 36], xmm15
        movaps xmm15, xmm9
        subss xmm15, xmm8
        movss dword ptr [rsp + AR_ALL + 40], xmm15
        movaps xmm15, xmm10
        subss xmm15, xmm11
        movss dword ptr [rsp + AR_ALL + 44], xmm15
        /* edges of both parts */
        lea rcx, [rsp + AR_ALL]
        mov edx, 3
        lea r8, [rsp + AR_ET]
        call edges_of
        mov dword ptr [rsp + AR_MT], eax
        lea rcx, [rsp + AR_ALL + 24]
        mov edx, 4
        lea r8, [rsp + AR_ES]
        call edges_of
        mov dword ptr [rsp + AR_MS], eax
        cmp dword ptr [rsp + AR_MT], 3
        jge 2f
        cmp eax, 3
        jl .Lar_done                            /* neither part has an area */
2:      mov rcx, rbx
        lea rdx, [rsp + AR_ALL]
        mov r8d, 7
        lea r9, [rsp + AR_BOX]
        call poly_box
        test eax, eax
        jz .Lar_done
        movss xmm6, dword ptr [rip + .Lv_255]   /* (float)255 */
        movss xmm7, dword ptr [rip + .Lv_half]
        mov r15d, dword ptr [rsp + AR_ARG(56)]  /* color */
        mov r12d, dword ptr [rsp + AR_BOX + RC_T]
        movsxd rdx, dword ptr [rbx + SURF_STRIDE]
        mov eax, r12d
        sub eax, dword ptr [rbx + SURF_OY]
        cdqe
        imul rax, rdx
        movsxd rcx, dword ptr [rbx + SURF_OX]
        sub rax, rcx
        mov rsi, qword ptr [rbx + SURF_PX]
        lea rsi, [rsi + rax*4]                  /* pixel (0, y) */
        shl rdx, 2
        mov qword ptr [rsp + AR_STR], rdx
.Lar_row:
        cvtsi2ss xmm1, r12d
        addss xmm1, xmm7                        /* py */
        movss dword ptr [rsp + AR_BOX + 16], xmm1       /* (spare slot after the box) */
        /* columns that may be covered: the union of both parts' spans */
        mov r13d, 0x7FFFFFFF                    /* lo */
        mov r14d, 0x80000000                    /* hi */
        cmp dword ptr [rsp + AR_MT], 3
        jl 3f
        mov ecx, dword ptr [rsp + AR_MT]
        lea rax, [rsp + AR_ET]
        lea rdx, [rsp + AR_RCT]
4:      movss xmm0, dword ptr [rax + 4]
        mulss xmm0, xmm1
        movss dword ptr [rdx], xmm0
        add rax, 12
        add rdx, 4
        dec ecx
        jnz 4b
        lea rcx, [rsp + AR_ET]
        mov edx, dword ptr [rsp + AR_MT]
        mov r8d, dword ptr [rsp + AR_BOX + RC_L]
        mov r9d, dword ptr [rsp + AR_BOX + RC_R]
        call conv_span
        cmp eax, edx
        jge 3f
        mov r13d, eax
        mov r14d, edx
3:      cmp dword ptr [rsp + AR_MS], 3
        jl 5f
        movss xmm1, dword ptr [rsp + AR_BOX + 16]
        mov ecx, dword ptr [rsp + AR_MS]
        lea rax, [rsp + AR_ES]
        lea rdx, [rsp + AR_RCS]
6:      movss xmm0, dword ptr [rax + 4]
        mulss xmm0, xmm1
        movss dword ptr [rdx], xmm0
        add rax, 12
        add rdx, 4
        dec ecx
        jnz 6b
        lea rcx, [rsp + AR_ES]
        mov edx, dword ptr [rsp + AR_MS]
        mov r8d, dword ptr [rsp + AR_BOX + RC_L]
        mov r9d, dword ptr [rsp + AR_BOX + RC_R]
        call conv_span
        cmp eax, edx
        jge 5f
        cmp eax, r13d
        cmovl r13d, eax
        cmp edx, r14d
        cmovg r14d, edx
5:
.Lar_px:
        cmp r13d, r14d
        jge .Lar_next
        xorps xmm1, xmm1
        cvtsi2ss xmm1, r13d
        addss xmm1, xmm7                        /* px */
        movss xmm3, dword ptr [rip + .Lf_1e30]  /* d */
        cmp dword ptr [rsp + AR_MT], 3
        jl 7f
        lea rcx, [rsp + AR_ET]
        lea r8, [rsp + AR_RCT]
        mov edx, dword ptr [rsp + AR_MT]
        POLY_DIST rcx, r8, xmm1, xmm3, xmm2, edx, r9, r10
7:      cmp dword ptr [rsp + AR_MS], 3
        jl 8f
        lea rcx, [rsp + AR_ES]
        lea r8, [rsp + AR_RCS]
        mov edx, dword ptr [rsp + AR_MS]
        POLY_DIST rcx, r8, xmm1, xmm0, xmm2, edx, r9, r10
        minss xmm3, xmm0
8:      movaps xmm2, xmm7
        subss xmm2, xmm3                        /* 0.5 - d */
        xorps xmm3, xmm3
        maxss xmm2, xmm3
        minss xmm2, dword ptr [rip + .Lv_one]
        ucomiss xmm2, xmm3
        jbe 9f
        movsxd rdi, r13d                        /* x may be negative */
        lea rdi, [rsi + rdi*4]
        PLOT rdi, r15d, xmm2, xmm6, xmm7, eax, ecx, edx, r8d, r9d
9:      inc r13d
        jmp .Lar_px
.Lar_next:
        add rsi, qword ptr [rsp + AR_STR]
        inc r12d
        cmp r12d, dword ptr [rsp + AR_BOX + RC_B]
        jl .Lar_row
.Lar_done:
        RESTORE_XMM6_15 AR_XMM
        add rsp, AR_N
        POP_NV8
        ret
ENDF
