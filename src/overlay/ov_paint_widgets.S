/* ov_paint_widgets.S: SSE2/AVX2 pixel row kernels, band composition helpers
 * (bright_rect, compose_dc, alpha_fix, compose_gdi, compose_base), and overlay
 * HUD/widget painters (draw_frame, draw_pick, draw_text_*, draw_label,
 * draw_magnifier, draw_toolbar). Zero HFUNC hot paths; zero DComp sync state. */
#include "core/asm.inc"
#include "overlay/ov_layout.inc"
#include "core/lang.inc"
#include "overlay/ov_paint_internal.inc"

/* Windows and icon values used here */
#define W_TRANSPARENT 1
#define W_DT_LABEL 0x825                /* DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX */
#define DIC_RECT 0
#define DIC_UNDO 11
#define DIC_CHECK 66

/* ---- constant data ------------------------------------------------------------------ */

        .section .rdata$ov_paint_widgets,"dr"
        .balign 4
.Lf_half:       .long 0x3F000000                /* 0.5f */
.Lf_1_5:        .long 0x3FC00000                /* 1.5f */
.Lf_1_75:       .long 0x3FE00000                /* 1.75f */
.Lf_3:          .long 0x40400000                /* 3.0f */
.Lf_4:          .long 0x40800000                /* 4.0f */
.Lf_6:          .long 0x40C00000                /* 6.0f */
.Lf_7:          .long 0x40E00000                /* 7.0f */
.Lf_10:         .long 0x41200000                /* 10.0f */
.Lf_11:         .long 0x41300000                /* 11.0f */
.Lf_12:         .long 0x41400000                /* 12.0f */
        .balign 16
.Ldim_tint_x:   .long 0xFF05080F, 0xFF05080F, 0xFF05080F, 0xFF05080F
        .balign 32
.Ldim_tint_y:   .long 0xFF05080F, 0xFF05080F, 0xFF05080F, 0xFF05080F
                .long 0xFF05080F, 0xFF05080F, 0xFF05080F, 0xFF05080F

/* ---- pixel rows (leaf: r8 = destination, r9 = source, ecx = pixels, n <= 0 does
 * nothing; source and destination never overlap; clobber rax, rcx, rdx, xmm0-xmm5) */

TFUNC px_copy
        ENDPROLOG
        test ecx, ecx
        jle 9f
        cmp ecx, 4
        jb 5f
        cmp ecx, 8
        jb 3f
        cmp dword ptr [rip + draw_cpu], 2
        jne 3f
        mov eax, ecx
        shr eax, 5                      /* 32 pixels per round */
        jz 2f
1:      vmovdqu ymm0, ymmword ptr [r9]
        vmovdqu ymm1, ymmword ptr [r9 + 32]
        vmovdqu ymm2, ymmword ptr [r9 + 64]
        vmovdqu ymm3, ymmword ptr [r9 + 96]
        vmovdqu ymmword ptr [r8], ymm0
        vmovdqu ymmword ptr [r8 + 32], ymm1
        vmovdqu ymmword ptr [r8 + 64], ymm2
        vmovdqu ymmword ptr [r8 + 96], ymm3
        sub r9, -128
        sub r8, -128
        dec eax
        jnz 1b
2:      mov eax, ecx
        and eax, 31
        shr eax, 3
        jz 7f
6:      vmovdqu ymm0, ymmword ptr [r9]
        vmovdqu ymmword ptr [r8], ymm0
        add r9, 32
        add r8, 32
        dec eax
        jnz 6b
7:      and ecx, 7                      /* the last 1..7: redo the final 8 */
        jz 8f
        vmovdqu ymm0, ymmword ptr [r9 + rcx*4 - 32]
        vmovdqu ymmword ptr [r8 + rcx*4 - 32], ymm0
8:      vzeroupper
        ret
3:      mov eax, ecx                    /* SSE2, n >= 4 */
        shr eax, 2
4:      movdqu xmm0, xmmword ptr [r9]
        movdqu xmmword ptr [r8], xmm0
        add r9, 16
        add r8, 16
        dec eax
        jnz 4b
        and ecx, 3
        jz 9f
        movdqu xmm0, xmmword ptr [r9 + rcx*4 - 16]
        movdqu xmmword ptr [r8 + rcx*4 - 16], xmm0
        ret
5:      mov eax, dword ptr [r9]
        mov dword ptr [r8], eax
        add r9, 4
        add r8, 4
        dec ecx
        jnz 5b
9:      ret
ENDF

/* d[i] = cool slate veil matching K_DIM_PIXEL (0x5C05080F) over opaque s[i] */
TFUNC px_dim
        ENDPROLOG
        test ecx, ecx
        jle 9f
        cmp ecx, 4
        jb 5f
        cmp ecx, 8
        jb 3f
        cmp dword ptr [rip + draw_cpu], 2
        jne 3f
        mov eax, 0x7F7F7F
        vmovd xmm3, eax
        vpbroadcastd ymm3, xmm3
        mov eax, 0x1F1F1F
        vmovd xmm4, eax
        vpbroadcastd ymm4, xmm4
        mov eax, 0x030303
        vmovd xmm5, eax
        vpbroadcastd ymm5, xmm5
        mov eax, ecx
        shr eax, 3                      /* 8 pixels per round */
        jz 7f
1:      vmovdqu ymm0, ymmword ptr [r9]
        vpsrld ymm1, ymm0, 1
        vpsrld ymm2, ymm0, 3
        vpsrld ymm0, ymm0, 6
        vpand ymm1, ymm1, ymm3
        vpand ymm2, ymm2, ymm4
        vpand ymm0, ymm0, ymm5
        vpaddd ymm0, ymm0, ymm1
        vpaddd ymm0, ymm0, ymm2
        vpaddd ymm0, ymm0, ymmword ptr [rip + .Ldim_tint_y]
        vmovdqu ymmword ptr [r8], ymm0
        add r9, 32
        add r8, 32
        dec eax
        jnz 1b
7:      and ecx, 7
        jz 8f
        vmovdqu ymm0, ymmword ptr [r9 + rcx*4 - 32]
        vpsrld ymm1, ymm0, 1
        vpsrld ymm2, ymm0, 3
        vpsrld ymm0, ymm0, 6
        vpand ymm1, ymm1, ymm3
        vpand ymm2, ymm2, ymm4
        vpand ymm0, ymm0, ymm5
        vpaddd ymm0, ymm0, ymm1
        vpaddd ymm0, ymm0, ymm2
        vpaddd ymm0, ymm0, ymmword ptr [rip + .Ldim_tint_y]
        vmovdqu ymmword ptr [r8 + rcx*4 - 32], ymm0
8:      vzeroupper
        ret
3:      mov eax, 0x7F7F7F               /* SSE2, n >= 4 */
        movd xmm3, eax
        pshufd xmm3, xmm3, 0
        mov eax, 0x1F1F1F
        movd xmm4, eax
        pshufd xmm4, xmm4, 0
        mov eax, 0x030303
        movd xmm5, eax
        pshufd xmm5, xmm5, 0
        mov eax, ecx
        shr eax, 2
4:      movdqu xmm0, xmmword ptr [r9]
        movdqa xmm1, xmm0
        movdqa xmm2, xmm0
        psrld xmm0, 6
        psrld xmm1, 1
        psrld xmm2, 3
        pand xmm0, xmm5
        pand xmm1, xmm3
        pand xmm2, xmm4
        paddd xmm0, xmm1
        paddd xmm0, xmm2
        paddd xmm0, xmmword ptr [rip + .Ldim_tint_x]
        movdqu xmmword ptr [r8], xmm0
        add r9, 16
        add r8, 16
        dec eax
        jnz 4b
        and ecx, 3
        jz 9f
        movdqu xmm0, xmmword ptr [r9 + rcx*4 - 16]
        movdqa xmm1, xmm0
        movdqa xmm2, xmm0
        psrld xmm0, 6
        psrld xmm1, 1
        psrld xmm2, 3
        pand xmm0, xmm5
        pand xmm1, xmm3
        pand xmm2, xmm4
        paddd xmm0, xmm1
        paddd xmm0, xmm2
        paddd xmm0, xmmword ptr [rip + .Ldim_tint_x]
        movdqu xmmword ptr [r8 + rcx*4 - 16], xmm0
        ret
5:      mov eax, dword ptr [r9]
        mov edx, eax
        mov r10d, eax
        shr eax, 1
        shr edx, 3
        shr r10d, 6
        and eax, 0x7F7F7F
        and edx, 0x1F1F1F
        and r10d, 0x030303
        add eax, edx
        add eax, r10d
        add eax, 0xFF05080F
        mov dword ptr [r8], eax
        add r9, 4
        add r8, 4
        dec ecx
        jnz 5b
9:      ret
ENDF

/* r8: ecx pixels set to 0 */
TFUNC px_zero
        ENDPROLOG
        test ecx, ecx
        jle 9f
        cmp ecx, 4
        jb 5f
        cmp ecx, 8
        jb 3f
        cmp dword ptr [rip + draw_cpu], 2
        jne 3f
        vpxor ymm0, ymm0, ymm0
        mov eax, ecx
        shr eax, 4
        jz 2f
1:      vmovdqu ymmword ptr [r8], ymm0
        vmovdqu ymmword ptr [r8 + 32], ymm0
        add r8, 64
        dec eax
        jnz 1b
2:      test ecx, 8
        jz 7f
        vmovdqu ymmword ptr [r8], ymm0
        add r8, 32
7:      and ecx, 7
        jz 8f
        vmovdqu ymmword ptr [r8 + rcx*4 - 32], ymm0
8:      vzeroupper
        ret
3:      pxor xmm0, xmm0
        mov eax, ecx
        shr eax, 2
4:      movdqu xmmword ptr [r8], xmm0
        add r8, 16
        dec eax
        jnz 4b
        and ecx, 3
        jz 9f
        movdqu xmmword ptr [r8 + rcx*4 - 16], xmm0
        ret
5:      mov dword ptr [r8], 0
        add r8, 4
        dec ecx
        jnz 5b
9:      ret
ENDF

/* r8: ecx pixels |= 0xFF000000 */
TFUNC px_alpha
        ENDPROLOG
        test ecx, ecx
        jle 9f
        cmp ecx, 4
        jb 5f
        cmp ecx, 8
        jb 3f
        cmp dword ptr [rip + draw_cpu], 2
        jne 3f
        mov eax, 0xFF000000
        vmovd xmm1, eax
        vpbroadcastd ymm1, xmm1
        mov eax, ecx
        shr eax, 3
1:      vpor ymm0, ymm1, ymmword ptr [r8]
        vmovdqu ymmword ptr [r8], ymm0
        add r8, 32
        dec eax
        jnz 1b
        and ecx, 7
        jz 8f
        vpor ymm0, ymm1, ymmword ptr [r8 + rcx*4 - 32]
        vmovdqu ymmword ptr [r8 + rcx*4 - 32], ymm0
8:      vzeroupper
        ret
3:      mov eax, 0xFF000000
        movd xmm1, eax
        pshufd xmm1, xmm1, 0
        mov eax, ecx
        shr eax, 2
4:      movdqu xmm0, xmmword ptr [r8]
        por xmm0, xmm1
        movdqu xmmword ptr [r8], xmm0
        add r8, 16
        dec eax
        jnz 4b
        and ecx, 3
        jz 9f
        movdqu xmm0, xmmword ptr [r8 + rcx*4 - 16]
        por xmm0, xmm1
        movdqu xmmword ptr [r8 + rcx*4 - 16], xmm0
        ret
5:      or dword ptr [r8], 0xFF000000
        add r8, 4
        dec ecx
        jnz 5b
9:      ret
ENDF

/* ---- small helpers ---------------------------------------------------------------------- */

/* shot_pixel(&O.shot, edx, r8d) -> eax: 0 outside monitors. Clobbers rcx, r9-r11. */
TFUNC pix_at
        ENDPROLOG
        mov r9d, dword ptr Ov(OV_SHOT + SHOT_NTILE)
        lea r10, Ov(OV_SHOT + SHOT_TILE)
1:      test r9d, r9d
        jle 3f
        cmp qword ptr [r10 + TILE_BITS], 0
        je 2f
        cmp edx, dword ptr [r10 + TILE_RC + RC_L]
        jl 2f
        cmp edx, dword ptr [r10 + TILE_RC + RC_R]
        jge 2f
        cmp r8d, dword ptr [r10 + TILE_RC + RC_T]
        jl 2f
        cmp r8d, dword ptr [r10 + TILE_RC + RC_B]
        jge 2f
        mov eax, r8d
        sub eax, dword ptr [r10 + TILE_RC + RC_T]
        movsxd rax, eax
        movsxd r11, dword ptr [r10 + TILE_PITCH]
        imul rax, r11
        mov ecx, edx
        sub ecx, dword ptr [r10 + TILE_RC + RC_L]
        movsxd rcx, ecx
        lea rax, [rax + rcx*4]
        add rax, qword ptr [r10 + TILE_BITS]
        mov eax, dword ptr [rax]
        and eax, 0xFFFFFF
        ret
2:      add r10, TILE_BYTES
        dec r9d
        jmp 1b
3:      xor eax, eax
        ret
ENDF

/* d = surf_at(s, x, y) (x, y: 32-bit registers other than eax and edx); clobbers rax, rdx */
.macro SURF_AT d, s, x, y
        mov eax, \y
        sub eax, dword ptr [\s + SURF_OY]
        movsxd rax, eax
        movsxd rdx, dword ptr [\s + SURF_STRIDE]
        imul rax, rdx
        mov edx, \x
        sub edx, dword ptr [\s + SURF_OX]
        movsxd rdx, edx
        add rax, rdx
        mov rdx, qword ptr [\s + SURF_PX]
        lea \d, [rdx + rax*4]
.endm

/* void bright_rect(const Surf *s, RECT R): undimmed pixels of R, the canvas where
 * it covers, the screenshot elsewhere */
FUNC bright_rect
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        ALLOC 64                                /* [rsp + 32]: R, [rsp + 48]: I */
        ENDPROLOG
        mov rbx, rcx
        RCOPY([rsp+32], [rdx])
        JEMPTY(rsp + 32, .Lbr_ret)
        CPU_READY
        movsxd r15, dword ptr [rbx + SURF_STRIDE]
        shl r15, 2                              /* destination row step */
        xor esi, esi
.Lbr_tile:
        cmp esi, dword ptr Ov(OV_SHOT + SHOT_NTILE)
        jge .Lbr_canvas
        imul rdi, rsi, TILE_BYTES
        lea rax, Ov(OV_SHOT + SHOT_TILE)
        add rdi, rax                            /* t */
        inc esi
        cmp qword ptr [rdi + TILE_BITS], 0
        je .Lbr_tile
        lea rcx, [rsp + 48]
        lea rdx, [rsp + 32]
        lea r8, [rdi + TILE_RC]
        call ovp_isect
        JEMPTY(rsp + 48, .Lbr_tile)
        mov ecx, dword ptr [rsp + 48 + RC_L]
        mov r8d, dword ptr [rsp + 48 + RC_T]
        SURF_AT r12, rbx, ecx, r8d
        mov eax, r8d                            /* tile_row(t, I.left, I.top) */
        sub eax, dword ptr [rdi + TILE_RC + RC_T]
        movsxd rax, eax
        movsxd rdx, dword ptr [rdi + TILE_PITCH]
        imul rax, rdx
        sub ecx, dword ptr [rdi + TILE_RC + RC_L]
        movsxd rcx, ecx
        lea rax, [rax + rcx*4]
        add rax, qword ptr [rdi + TILE_BITS]
        mov r13, rax
        movsxd rdi, dword ptr [rdi + TILE_PITCH]
        mov r14d, dword ptr [rsp + 48 + RC_B]
        sub r14d, r8d                           /* rows */
1:      mov r8, r12
        mov r9, r13
        mov ecx, dword ptr [rsp + 48 + RC_R]
        sub ecx, dword ptr [rsp + 48 + RC_L]
        call px_copy
        add r12, r15
        add r13, rdi
        dec r14d
        jnz 1b
        jmp .Lbr_tile
.Lbr_canvas:
        cmp byte ptr Ov(OV_CANVAS_OK), 0
        je .Lbr_ret
        lea rcx, [rsp + 48]
        lea rdx, [rsp + 32]
        lea r8, Ov(OV_CRECT)
        call ovp_isect
        JEMPTY(rsp + 48, .Lbr_ret)
        mov ecx, dword ptr [rsp + 48 + RC_L]
        mov r8d, dword ptr [rsp + 48 + RC_T]
        SURF_AT r12, rbx, ecx, r8d
        mov eax, r8d                            /* O.canvas.px + (y - crect.top) * w + (x - crect.left) */
        sub eax, dword ptr Ov(OV_CRECT + RC_T)
        movsxd rax, eax
        movsxd rdi, dword ptr Ov(OV_CANVAS + IMG_W)
        imul rax, rdi
        sub ecx, dword ptr Ov(OV_CRECT + RC_L)
        movsxd rcx, ecx
        add rax, rcx
        mov rcx, qword ptr Ov(OV_CANVAS + IMG_PX)
        lea r13, [rcx + rax*4]
        shl rdi, 2
        mov r14d, dword ptr [rsp + 48 + RC_B]
        sub r14d, r8d
2:      mov r8, r12
        mov r9, r13
        mov ecx, dword ptr [rsp + 48 + RC_R]
        sub ecx, dword ptr [rsp + 48 + RC_L]
        call px_copy
        add r12, r15
        add r13, rdi
        dec r14d
        jnz 2b
.Lbr_ret:
        add rsp, 64
        pop r15
        pop r14
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* zero_rect(const Surf *s, RECT B): rdx = &B, its pixels transparent */
TFUNC zero_rect
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        ALLOC 56                                /* [rsp + 32]: B */
        ENDPROLOG
        mov rbx, rcx
        RCOPY([rsp+32], [rdx])
        CPU_READY
        mov edi, dword ptr [rsp + 32 + RC_B]
        mov r8d, dword ptr [rsp + 32 + RC_T]
        sub edi, r8d
        jle 2f
        mov ecx, dword ptr [rsp + 32 + RC_L]
        SURF_AT r12, rbx, ecx, r8d
        movsxd rsi, dword ptr [rbx + SURF_STRIDE]
        shl rsi, 2
1:      mov r8, r12
        mov ecx, dword ptr [rsp + 32 + RC_R]
        sub ecx, dword ptr [rsp + 32 + RC_L]
        call px_zero
        add r12, rsi
        dec edi
        jnz 1b
2:      add rsp, 56
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void compose_dc(const Surf *s, RECT B): the UI layer, transparent except the canvas
 * (all of it: the selection clips the layer) and the live annotations over the
 * bright area */
FUNC compose_dc
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        ALLOC 72                                /* [rsp + 32]: B, [rsp + 48]: tmp */
        ENDPROLOG
        mov rbx, rcx
        RCOPY([rsp+32], [rdx])
        call zero_rect
2:      cmp dword ptr Ov(OV_PHASE), PH_EDIT
        jne 4f
        cmp byte ptr Ov(OV_PIXELS), 0
        je 4f
        cmp byte ptr Ov(OV_CANVAS_OK), 0
        je 3f
        lea rcx, [rsp + 48]
        lea rdx, Ov(OV_CRECT)
        lea r8, [rsp + 32]
        call ovp_isect
        mov rcx, rbx
        lea rdx, [rsp + 48]
        call bright_rect
3:      lea rcx, [rsp + 48]
        lea rdx, Ov(OV_VIS + VIS_ACT)
        lea r8, Ov(OV_SEL)
        call ovp_isect
        lea rcx, [rsp + 48]
        lea rdx, [rsp + 32]
        mov r8, rcx
        call ovp_isect
        mov rcx, rbx
        lea rdx, [rsp + 48]
        call bright_rect
4:      add rsp, 72
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void alpha_fix(const Surf *s, RECT R): GDI text leaves alpha 0; opaque inside R */
FUNC alpha_fix
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        ALLOC 56                                /* [rsp + 32]: R within the clip */
        ENDPROLOG
        mov rbx, rcx
        CPU_READY
        lea rcx, [rsp + 32]
        lea r8, [rbx + SURF_CL]
        call ovp_isect
        JEMPTY(rsp + 32, 2f)
        mov ecx, dword ptr [rsp + 32 + RC_L]
        mov r8d, dword ptr [rsp + 32 + RC_T]
        SURF_AT r12, rbx, ecx, r8d
        movsxd rsi, dword ptr [rbx + SURF_STRIDE]
        shl rsi, 2
        mov edi, dword ptr [rsp + 32 + RC_B]
        sub edi, r8d
1:      mov r8, r12
        mov ecx, dword ptr [rsp + 32 + RC_R]
        sub ecx, dword ptr [rsp + 32 + RC_L]
        call px_alpha
        add r12, rsi
        dec edi
        jnz 1b
2:      add rsp, 56
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void compose_gdi(const Surf *s, RECT B): the screenshot dimmed outside the bright
 * area, the canvas inside it. Runs on several threads at once (paint_worker). */
#define CG_B 32
#define CG_BR 48
#define CG_CR 64
#define CG_I 80
#define CG_A 96                 /* a, b, ca, cb as offsets from I.left (pixels) */
#define CG_BB 100
#define CG_CA 104
#define CG_CB 108
#define CG_DSTEP 112
#define CG_SSTEP 120
#define CG_CSTEP 128
FUNC compose_gdi
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG rbp
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        ALLOC 136
        ENDPROLOG
        mov rsi, rcx
        RCOPY([rsp+CG_B], [rdx])
        CPU_READY
        RCOPY([rsp+CG_BR], Ov(OV_VIS+VIS_BRIGHT))
        xorps xmm0, xmm0
        movdqu xmmword ptr [rsp + CG_CR], xmm0
        cmp dword ptr Ov(OV_PHASE), PH_EDIT     /* inside the selection, the canvas where it has pixels */
        jne 1f
        cmp byte ptr Ov(OV_CANVAS_OK), 0
        je 1f
        lea rcx, [rsp + CG_CR]
        lea rdx, Ov(OV_CRECT)
        lea r8, [rsp + CG_BR]
        call ovp_isect
1:      cmp byte ptr Ov(OV_SHOT + SHOT_GAPS), 0
        je 2f
        RCOPY([rsp+CG_I], [rsp+CG_B])
        mov rcx, rsi
        lea rdx, [rsp + CG_I]
        xor r8d, r8d
        call d_fill
2:      movsxd rax, dword ptr [rsi + SURF_STRIDE]
        shl rax, 2
        mov qword ptr [rsp + CG_DSTEP], rax
        movsxd rax, dword ptr Ov(OV_CANVAS + IMG_W)
        shl rax, 2
        mov qword ptr [rsp + CG_CSTEP], rax
        xor ebp, ebp
.Lcg_tile:
        cmp ebp, dword ptr Ov(OV_SHOT + SHOT_NTILE)
        jge .Lcg_gaps
        imul rbx, rbp, TILE_BYTES
        lea rax, Ov(OV_SHOT + SHOT_TILE)
        add rbx, rax                            /* t */
        inc ebp
        cmp qword ptr [rbx + TILE_BITS], 0
        je .Lcg_tile
        lea rcx, [rsp + CG_I]
        lea rdx, [rsp + CG_B]
        lea r8, [rbx + TILE_RC]
        call ovp_isect
        JEMPTY(rsp + CG_I, .Lcg_tile)
        mov eax, dword ptr [rsp + CG_I + RC_L]
        mov ecx, dword ptr [rsp + CG_I + RC_R]
        mov r8d, dword ptr [rsp + CG_BR + RC_L]
        CLAMP r8d, eax, ecx, r10d               /* a */
        mov r9d, dword ptr [rsp + CG_BR + RC_R]
        CLAMP r9d, eax, ecx, r10d               /* b */
        mov r10d, dword ptr [rsp + CG_CR + RC_L]
        CLAMP r10d, r8d, r9d, r11d              /* ca */
        mov r11d, dword ptr [rsp + CG_CR + RC_R]
        CLAMP r11d, r8d, r9d, edx               /* cb */
        sub r8d, eax
        sub r9d, eax
        sub r10d, eax
        sub r11d, eax
        mov dword ptr [rsp + CG_A], r8d
        mov dword ptr [rsp + CG_BB], r9d
        mov dword ptr [rsp + CG_CA], r10d
        mov dword ptr [rsp + CG_CB], r11d
        movsxd rax, dword ptr [rbx + TILE_PITCH]
        mov qword ptr [rsp + CG_SSTEP], rax
        mov edi, dword ptr [rsp + CG_I + RC_T]  /* y */
        mov edx, edi                            /* src = tile_row(t, I.left, y) */
        sub edx, dword ptr [rbx + TILE_RC + RC_T]
        movsxd rdx, edx
        imul rdx, rax
        mov eax, dword ptr [rsp + CG_I + RC_L]
        sub eax, dword ptr [rbx + TILE_RC + RC_L]
        cdqe
        lea rdx, [rdx + rax*4]
        add rdx, qword ptr [rbx + TILE_BITS]
        mov r13, rdx
        mov ecx, dword ptr [rsp + CG_I + RC_L]  /* dst = surf_at(s, I.left, y) */
        SURF_AT r12, rsi, ecx, edi
        mov eax, edi                            /* the canvas at (ca, y) */
        sub eax, dword ptr Ov(OV_CRECT + RC_T)
        movsxd rax, eax
        movsxd rdx, dword ptr Ov(OV_CANVAS + IMG_W)
        imul rax, rdx
        mov edx, dword ptr [rsp + CG_I + RC_L]
        add edx, dword ptr [rsp + CG_CA]
        sub edx, dword ptr Ov(OV_CRECT + RC_L)
        movsxd rdx, edx
        add rax, rdx
        mov rdx, qword ptr Ov(OV_CANVAS + IMG_PX)
        lea r14, [rdx + rax*4]
        mov r15d, dword ptr [rsp + CG_I + RC_R]
        sub r15d, dword ptr [rsp + CG_I + RC_L] /* row width */
.Lcg_row:
        cmp edi, dword ptr [rsp + CG_I + RC_B]
        jge .Lcg_tile
        mov eax, dword ptr [rsp + CG_BB]
        cmp eax, dword ptr [rsp + CG_A]
        jle .Lcg_dim
        cmp edi, dword ptr [rsp + CG_BR + RC_T]
        jl .Lcg_dim
        cmp edi, dword ptr [rsp + CG_BR + RC_B]
        jge .Lcg_dim
        mov r8, r12                             /* dimmed left of the bright area */
        mov r9, r13
        mov ecx, dword ptr [rsp + CG_A]
        call px_dim
        mov eax, dword ptr [rsp + CG_CB]
        cmp eax, dword ptr [rsp + CG_CA]
        jle 2f
        cmp edi, dword ptr [rsp + CG_CR + RC_T]
        jl 2f
        cmp edi, dword ptr [rsp + CG_CR + RC_B]
        jge 2f
        movsxd rax, dword ptr [rsp + CG_A]      /* screenshot, canvas, screenshot */
        lea r8, [r12 + rax*4]
        lea r9, [r13 + rax*4]
        mov ecx, dword ptr [rsp + CG_CA]
        sub ecx, eax
        call px_copy
        movsxd rax, dword ptr [rsp + CG_CA]
        lea r8, [r12 + rax*4]
        mov r9, r14
        mov ecx, dword ptr [rsp + CG_CB]
        sub ecx, eax
        call px_copy
        movsxd rax, dword ptr [rsp + CG_CB]
        lea r8, [r12 + rax*4]
        lea r9, [r13 + rax*4]
        mov ecx, dword ptr [rsp + CG_BB]
        sub ecx, eax
        call px_copy
        jmp 3f
2:      movsxd rax, dword ptr [rsp + CG_A]      /* the screenshot */
        lea r8, [r12 + rax*4]
        lea r9, [r13 + rax*4]
        mov ecx, dword ptr [rsp + CG_BB]
        sub ecx, eax
        call px_copy
3:      movsxd rax, dword ptr [rsp + CG_BB]     /* dimmed right of it */
        lea r8, [r12 + rax*4]
        lea r9, [r13 + rax*4]
        mov ecx, r15d
        sub ecx, eax
        call px_dim
        jmp .Lcg_next
.Lcg_dim:
        mov r8, r12
        mov r9, r13
        mov ecx, r15d
#if OVP_BREAK == 1 /* a deliberately broken build, for the tests: the last pixel of dimmed rows is left out */
        dec ecx
#endif
        call px_dim
.Lcg_next:
        add r12, qword ptr [rsp + CG_DSTEP]
        add r13, qword ptr [rsp + CG_SSTEP]
        add r14, qword ptr [rsp + CG_CSTEP]
        inc edi
        jmp .Lcg_row
.Lcg_gaps:                                      /* annotations may cover parts outside every monitor */
        cmp byte ptr Ov(OV_SHOT + SHOT_GAPS), 0
        je .Lcg_ret
        lea rcx, [rsp + CG_I]
        lea rdx, [rsp + CG_B]
        lea r8, [rsp + CG_CR]
        call ovp_isect
        JEMPTY(rsp + CG_I, .Lcg_ret)
        mov ecx, dword ptr [rsp + CG_I + RC_L]
        mov edi, dword ptr [rsp + CG_I + RC_T]
        SURF_AT r12, rsi, ecx, edi
        mov eax, edi
        sub eax, dword ptr Ov(OV_CRECT + RC_T)
        movsxd rax, eax
        movsxd rdx, dword ptr Ov(OV_CANVAS + IMG_W)
        imul rax, rdx
        sub ecx, dword ptr Ov(OV_CRECT + RC_L)
        movsxd rcx, ecx
        add rax, rcx
        mov rdx, qword ptr Ov(OV_CANVAS + IMG_PX)
        lea r14, [rdx + rax*4]
        mov r15d, dword ptr [rsp + CG_I + RC_B]
        sub r15d, edi
4:      mov r8, r12
        mov r9, r14
        mov ecx, dword ptr [rsp + CG_I + RC_R]
        sub ecx, dword ptr [rsp + CG_I + RC_L]
        call px_copy
        add r12, qword ptr [rsp + CG_DSTEP]
        add r14, qword ptr [rsp + CG_CSTEP]
        dec r15d
        jnz 4b
.Lcg_ret:
        add rsp, 136
        pop r15
        pop r14
        pop r13
        pop r12
        pop rbp
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void compose_base(const Surf *s, RECT B): the picture under the UI */
FUNC compose_base
        ENDPROLOG
        cmp byte ptr Ov(OV_DC), 0
        je compose_gdi
        jmp compose_pass
ENDF

/* composition mode, by pass: the UI layer's own picture; rounded panels start
 * transparent so their AA corners and alpha masks emit clean premultiplied pixels */
TFUNC compose_pass
        ENDPROLOG
        movzx eax, byte ptr [rip + ovp_pass]
        test eax, eax                           /* PASS_UI */
        jz compose_dc
        jmp zero_rect
ENDF

/* void draw_frame(const Surf *s, const Visual *v): the accent frame and the handles */
#define DF_R 64
#define DF_XS 80
#define DF_YS 96
FUNC draw_frame
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        ALLOC 112                               /* [rsp + 32..56): call args; DF_R/DF_XS/DF_YS above */
        ENDPROLOG
        mov rbx, rcx
        mov rsi, rdx
        cmp byte ptr Ov(OV_PICKER), 0  /* the picker has no selection frame */
        jne .Ldf_ret
        JEMPTY(rsi + VIS_BRIGHT, .Ldf_ret)
        ST_ENSURE
        mov edi, dword ptr [rip + ovp_st + ST_BORDER]
        lea rcx, [rsp + DF_R]
        lea rdx, [rsi + VIS_BRIGHT]
        mov r8d, edi
        call ovp_inflate
        mov qword ptr [rsp + DF_XS], 0          /* client rect */
        mov eax, dword ptr Ov(OV_SHOT + SHOT_VW)
        mov dword ptr [rsp + DF_XS + 8], eax
        mov eax, dword ptr Ov(OV_SHOT + SHOT_VH)
        mov dword ptr [rsp + DF_XS + 12], eax
        lea rcx, [rsp + DF_R]
        mov rdx, rcx
        lea r8, [rsp + DF_XS]
        call ovp_isect
        mov rcx, rbx
        lea rdx, [rsp + DF_R]
        call touches
        test eax, eax
        jz 1f
        mov rcx, rbx
        lea rdx, [rsp + DF_R]
        mov r8d, edi
        mov r9d, ACCENT
        call d_frame
1:      cmp byte ptr [rsi + VIS_HANDLES], 0
        je .Ldf_ret
        mov eax, dword ptr [rsi + VIS_BRIGHT + RC_L]    /* xs = {l, (l + r) / 2, r} */
        mov ecx, dword ptr [rsi + VIS_BRIGHT + RC_R]
        mov dword ptr [rsp + DF_XS], eax
        mov dword ptr [rsp + DF_XS + 8], ecx
        add eax, ecx
        mov edx, eax
        shr edx, 31
        add eax, edx
        sar eax, 1
        mov dword ptr [rsp + DF_XS + 4], eax
        mov eax, dword ptr [rsi + VIS_BRIGHT + RC_T]    /* ys */
        mov ecx, dword ptr [rsi + VIS_BRIGHT + RC_B]
        mov dword ptr [rsp + DF_YS], eax
        mov dword ptr [rsp + DF_YS + 8], ecx
        add eax, ecx
        mov edx, eax
        shr edx, 31
        add eax, edx
        sar eax, 1
        mov dword ptr [rsp + DF_YS + 4], eax
        mov r12d, dword ptr [rip + ovp_st + ST_HS]        /* hs */
        mov r13d, r12d
        shr r13d, 1                             /* hs / 2 */
        xor r14d, r14d                          /* j */
2:      xor r15d, r15d                          /* i */
3:      cmp r14d, 1
        jne 4f
        cmp r15d, 1
        je 5f
4:      mov edi, dword ptr [rsp + r15*4 + DF_XS] /* x = CLAMPI(xs[i] - hs / 2, 0, vw - hs) */
        sub edi, r13d
        xor eax, eax
        mov ecx, dword ptr Ov(OV_SHOT + SHOT_VW)
        sub ecx, r12d
        CLAMP edi, eax, ecx, edx
        mov esi, dword ptr [rsp + r14*4 + DF_YS] /* y */
        sub esi, r13d
        mov ecx, dword ptr Ov(OV_SHOT + SHOT_VH)
        sub ecx, r12d
        CLAMP esi, eax, ecx, edx
        mov dword ptr [rsp + DF_R + RC_L], edi
        mov dword ptr [rsp + DF_R + RC_T], esi
        lea eax, [rdi + r12]
        mov dword ptr [rsp + DF_R + RC_R], eax
        lea eax, [rsi + r12]
        mov dword ptr [rsp + DF_R + RC_B], eax
        mov rcx, rbx
        lea rdx, [rsp + DF_R]
        call touches
        test eax, eax
        jz 5f
        movss xmm0, dword ptr Ov(OV_S)
        movss xmm2, dword ptr [rip + .Lf_6]
        mulss xmm2, xmm0
        movss xmm3, dword ptr [rip + .Lf_1_75]
        mulss xmm3, xmm0
        mov dword ptr [rsp + 32], 0xFFFFFF
        mov dword ptr [rsp + 40], ACCENT
        mov dword ptr [rsp + 48], 0
        mov rcx, rbx
        lea rdx, [rsp + DF_R]
        call ui_handle_draw
5:      inc r15d
        cmp r15d, 3
        jb 3b
        inc r14d
        cmp r14d, 3
        jb 2b
.Ldf_ret:
        add rsp, 112
        pop r15
        pop r14
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void draw_pick(const Surf *s): the picked annotation's handles, or a dashed box
 * around the kinds that can only be moved */
#define DP_BOX 72
#define DP_HP 88
#define DP_CODE 152
FUNC draw_pick
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        ALLOC 200
        ENDPROLOG
        mov rbx, rcx
        mov eax, dword ptr Ov(OV_PICK)
        test eax, eax
        js .Ldp_ret
        inc eax
        cmp eax, dword ptr Ov(OV_TE_EDIT1)      /* the editor shows the text instead */
        je .Ldp_ret
        ST_ENSURE
        lea rcx, [rsp + DP_HP]
        lea rdx, [rsp + DP_CODE]
        call pick_handles
        mov edi, eax                            /* n */
        mov r12d, dword ptr [rip + ovp_st + ST_HS]
        mov r13d, r12d
        shr r13d, 1
        test edi, edi
        jnz 2f
        movsxd r14, dword ptr Ov(OV_PICK)
        imul r14, r14, AN_BYTES
        add r14, qword ptr Ov(OV_ANN)           /* a */
        cmp dword ptr [r14 + AN_TOOL], T_NUMBER
        jne 0f
        mov rcx, rbx
        mov rdx, r14
        call ov_number_draw_pick
        jmp .Ldp_ret
0:      cmp dword ptr [r14 + AN_TOOL], T_TEXT
        jne 1f
        lea rcx, [rsp + DP_BOX]
        mov rdx, qword ptr [r14 + AN_TEXT]
        mov r8d, dword ptr [r14 + AN_NTEXT]
        mov rax, qword ptr [r14 + AN_PT]
        mov r9, qword ptr [rax]
        mov r10d, dword ptr [r14 + AN_STYLE]
        mov eax, r10d
        and eax, TEXT_STYLE_MASK
        shl eax, TEXT_STYLE_SHIFT
        shr r10d, AN_FONT_SHIFT
        and r10d, TEXT_FONT_MASK
        shl r10d, TEXT_FONT_SHIFT
        or eax, r10d
        mov r10d, dword ptr [r14 + AN_SIZE]
        and r10d, TEXT_PX_MASK
        or eax, r10d
        mov dword ptr [rsp + 32], eax
        mov qword ptr [rsp + 40], 0
        mov qword ptr [rsp + 48], 0
        call text_box
        lea rcx, [rsp + DP_BOX]
        mov rdx, rcx
        mov r8d, dword ptr [rip + ovp_st + ST_S4]
        call ovp_inflate
        jmp 9f
1:      lea rcx, [rsp + DP_BOX]
        mov rdx, r14
        call anno_bounds
        lea rcx, [rsp + DP_BOX]
        mov rdx, rcx
        mov r8d, dword ptr [rip + ovp_st + ST_S2]
        call ovp_inflate
9:      mov rcx, rbx
        lea rdx, [rsp + DP_BOX]
        xor r8d, r8d
        mov r9d, 0xFFFFFF
        mov eax, dword ptr [rip + ovp_st + ST_S3]
        mov dword ptr [rsp + 32], eax
        call d_dash_frame
        jmp .Ldp_ret
2:      mov rcx, rbx
        call ov_radius_draw
        xor esi, esi                            /* k */
3:      cmp esi, edi
        jge .Ldp_ret
        mov eax, dword ptr [rsp + rsi*8 + DP_HP + PT_X]
        sub eax, r13d
        mov ecx, dword ptr [rsp + rsi*8 + DP_HP + PT_Y]
        sub ecx, r13d
        mov dword ptr [rsp + DP_BOX + RC_L], eax
        mov dword ptr [rsp + DP_BOX + RC_T], ecx
        add eax, r12d
        add ecx, r12d
        mov dword ptr [rsp + DP_BOX + RC_R], eax
        mov dword ptr [rsp + DP_BOX + RC_B], ecx
        mov rcx, rbx
        lea rdx, [rsp + DP_BOX]
        call touches
        test eax, eax
        jz 4f
        mov r8d, 0xFFFFFF
        mov r9d, ACCENT
        test dword ptr [rsp + rsi*4 + DP_CODE], CTRL_A | CTRL_B
        jz 5f
        mov r8d, ACCENT                 /* solid handles bend the arrow */
        mov r9d, 0xFFFFFF
5:      mov dword ptr [rsp + 32], r8d
        mov dword ptr [rsp + 40], r9d
        xor eax, eax
        cmp byte ptr Ov(OV_DC), 0
        setne al
        mov dword ptr [rsp + 48], eax
        movss xmm0, dword ptr Ov(OV_S)
        movss xmm2, dword ptr [rip + .Lf_6]
        mulss xmm2, xmm0
        movss xmm3, dword ptr [rip + .Lf_1_75]
        mulss xmm3, xmm0
        mov rcx, rbx
        lea rdx, [rsp + DP_BOX]
        call ui_handle_draw
4:      inc esi
        jmp 3b
.Ldp_ret:
        add rsp, 200
        pop r14
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* COLORREF of 0xRRGGBB in eax (clobbers ecx) */
.macro CREF
        mov ecx, eax
        bswap eax
        shr eax, 8                              /* 0x00BBGGRR */
.endm

/* void draw_text_at(RECT B, int x, int y, const WCHAR *t, uint32_t color) */
FUNC draw_text_at
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        ALLOC 48
        ENDPROLOG
        mov esi, edx                            /* x */
        mov edi, r8d                            /* y */
        mov r12, r9                             /* t */
        mov r13d, dword ptr [rsp + 48 + 40 + 40]        /* color */
        call band_clip
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        mov rdx, qword ptr Ov(OV_FONT_UI)
        API SelectObject
        mov rbx, rax
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        mov edx, W_TRANSPARENT
        API SetBkMode
        mov eax, r13d
        CREF
        mov edx, eax
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        API SetTextColor
        mov rax, r12                            /* lstrlenW */
1:      cmp word ptr [rax], 0
        je 2f
        add rax, 2
        jmp 1b
2:      sub rax, r12
        shr eax, 1
        mov dword ptr [rsp + 32], eax
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        mov edx, esi
        mov r8d, edi
        mov r9, r12
        API TextOutW
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        mov rdx, rbx
        API SelectObject
        add rsp, 48
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void draw_text_in(RECT B, RECT r, const WCHAR *t, uint32_t color): centered in r */
FUNC draw_text_in
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        ALLOC 56                                /* [rsp + 40]: r */
        ENDPROLOG
        RCOPY([rsp+40], [rdx])
        mov rsi, r8                             /* t */
        mov edi, r9d                            /* color */
        call band_clip
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        mov rdx, qword ptr Ov(OV_FONT_UI)
        API SelectObject
        mov rbx, rax
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        mov edx, W_TRANSPARENT
        API SetBkMode
        mov eax, edi
        CREF
        mov edx, eax
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        API SetTextColor
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        mov rdx, rsi
        mov r8d, -1
        lea r9, [rsp + 40]
        mov dword ptr [rsp + 32], W_DT_LABEL
        API DrawTextW
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        mov rdx, rbx
        API SelectObject
        add rsp, 56
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void draw_label(const Surf *s, RECT B, const Visual *v): the size label */
FUNC draw_label
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ALLOC 64                                /* [rsp + 32..48): call args, [rsp + 48]: rect */
        ENDPROLOG
        mov rbx, rcx
        mov rdi, rdx
        mov rsi, r8
        JEMPTY(rsi + VIS_LABEL, 1f)
        lea rdx, [rsi + VIS_LABEL]
        call touches
        test eax, eax
        jz 1f
        RCOPY([rsp+48], [rsi+VIS_LABEL])
        movss xmm2, dword ptr [rip + .Lf_6]
        mulss xmm2, dword ptr Ov(OV_S)
        mov rcx, rbx
        lea rdx, [rsp + 48]
        mov rax, qword ptr [rip + ui_pal]
        mov r9d, dword ptr [rax + P_TIP_BG*4]
        mov r8d, dword ptr [rax + P_TIP_EDGE*4]
        mov dword ptr [rsp + 32], r8d
        xor eax, eax
        cmp byte ptr Ov(OV_DC), 0
        je 2f
        cmp byte ptr [rip + ovp_pass], PASS_LABEL
        sete al
2:      mov dword ptr [rsp + 40], eax
        call ui_round_panel
        mov rcx, rdi
        lea rdx, [rsi + VIS_LABEL]
        lea r8, [rsi + VIS_LABEL_TEXT]
        mov rax, qword ptr [rip + ui_pal]
        mov r9d, dword ptr [rax + P_TIP_TEXT*4]
        call draw_text_in
        API GdiFlush
        cmp byte ptr Ov(OV_DC), 0
        je 1f
        cmp byte ptr [rip + ovp_pass], PASS_LABEL
        jne 1f
        RCOPY([rsp+48], [rsi+VIS_LABEL])
        movss xmm2, dword ptr [rip + .Lf_6]
        mulss xmm2, dword ptr Ov(OV_S)
        mov rcx, rbx
        lea rdx, [rsp + 48]
        mov r9d, 255
        call ui_round_mask_alpha
1:      add rsp, 64
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void draw_magnifier(const Surf *s, RECT B, const Visual *v): the zoomed pixels
 * around the cursor, its position and color */
#define DM_B 64
#define DM_TMP 80
#define DM_GRID 96
#define DM_L1 112
#define DM_L2 208
#define DM_INFO 304
#define DM_CX 320
#define DM_CY 324
#define DM_COL 328
#define DM_TY 332
#define DM_XA 336
#define DM_XB 340
#define DM_X0 344
#define DM_X1 348
#define DM_ROW 352
#define DM_V 360
#define DM_SX0 368
FUNC draw_magnifier
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG rbp
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        ALLOC 376
        ENDPROLOG
        mov rbx, rcx
        mov rsi, r8
        mov qword ptr [rsp + DM_V], r8
        RCOPY([rsp+DM_B], [rdx])
        JEMPTY(rsi + VIS_MAG, .Ldm_ret)
        lea rdx, [rsi + VIS_MAG]
        call touches
        test eax, eax
        jz .Ldm_ret
        ST_ENSURE
        CPU_READY
        RCOPY([rsp+DM_TMP], [rsi+VIS_MAG])
        movss xmm2, dword ptr [rip + .Lf_12]
        mulss xmm2, dword ptr Ov(OV_S)
        mov r9d, 0x0F172A
        mov dword ptr [rsp + 32], 0x334155
        xor eax, eax
        cmp byte ptr Ov(OV_DC), 0
        je .Ldm_dc0
        cmp byte ptr [rip + ovp_pass], PASS_MAG
        sete al
.Ldm_dc0:
        mov dword ptr [rsp + 40], eax
        mov rcx, rbx
        lea rdx, [rsp + DM_TMP]
        call ui_round_panel
        mov r15d, dword ptr [rip + ovp_st + ST_CELL]      /* cell */
        imul ecx, r15d, MAG_COLS                /* grid inside card padding, centered if widened */
        mov eax, dword ptr [rsi + VIS_MAG + RC_R]
        sub eax, dword ptr [rsi + VIS_MAG + RC_L]
        sub eax, ecx
        sar eax, 1
        add eax, dword ptr [rsi + VIS_MAG + RC_L]
        mov dword ptr [rsp + DM_GRID + RC_L], eax
        add eax, ecx
        mov dword ptr [rsp + DM_GRID + RC_R], eax
        mov edx, dword ptr [rip + ovp_st + ST_S9]
        mov eax, dword ptr [rsi + VIS_MAG + RC_T]
        lea eax, [rax + rdx + 1]
        mov dword ptr [rsp + DM_GRID + RC_T], eax
        imul ecx, r15d, MAG_ROWS
        add eax, ecx
        mov dword ptr [rsp + DM_GRID + RC_B], eax
        mov eax, dword ptr [rsi + VIS_MAG_PT + PT_X]
        sub eax, MAG_COLS / 2
        mov dword ptr [rsp + DM_SX0], eax
        /* the cells: per cell row, one pixel row is filled and copied to the others */
        mov eax, dword ptr [rsp + DM_GRID + RC_L]
        cmp eax, dword ptr [rbx + SURF_CL]
        cmovl eax, dword ptr [rbx + SURF_CL]
        mov ecx, dword ptr [rsp + DM_GRID + RC_R]
        cmp ecx, dword ptr [rbx + SURF_CR]
        cmovg ecx, dword ptr [rbx + SURF_CR]
        cmp ecx, eax
        jle .Ldm_cells_done
        mov dword ptr [rsp + DM_XA], eax
        mov dword ptr [rsp + DM_XB], ecx
        xor r14d, r14d                          /* j */
.Ldm_crow:
        mov edi, r14d
        imul edi, r15d
        add edi, dword ptr [rsp + DM_GRID + RC_T]       /* cy */
        cmp edi, dword ptr [rbx + SURF_CB]
        jge .Ldm_crow_next
        lea eax, [rdi + r15]
        cmp eax, dword ptr [rbx + SURF_CT]
        jle .Ldm_crow_next
        mov esi, edi                            /* ya = MAXI(cy, clip.top) */
        cmp esi, dword ptr [rbx + SURF_CT]
        cmovl esi, dword ptr [rbx + SURF_CT]
        lea r13d, [rdi + r15]                   /* yb = MINI(cy + cell, clip.bottom) */
        cmp r13d, dword ptr [rbx + SURF_CB]
        cmovg r13d, dword ptr [rbx + SURF_CB]
        mov rax, qword ptr [rsp + DM_V]
        mov r12d, dword ptr [rax + VIS_MAG_PT + PT_Y]
        sub r12d, MAG_ROWS / 2
        add r12d, r14d                          /* py */
        mov ecx, dword ptr [rsp + DM_XA]
        SURF_AT rbp, rbx, ecx, esi
        xor edi, edi                            /* i */
.Ldm_cell:
        mov eax, edi
        imul eax, r15d
        add eax, dword ptr [rsp + DM_GRID + RC_L]       /* x0 */
        lea ecx, [rax + r15]                    /* x1 */
        cmp eax, dword ptr [rsp + DM_XA]
        cmovl eax, dword ptr [rsp + DM_XA]
        cmp ecx, dword ptr [rsp + DM_XB]
        cmovg ecx, dword ptr [rsp + DM_XB]
        cmp ecx, eax
        jle .Ldm_cell_next
        mov dword ptr [rsp + DM_X0], eax
        mov dword ptr [rsp + DM_X1], ecx
        mov edx, dword ptr [rsp + DM_SX0]
        add edx, edi                            /* px */
        xor eax, eax
        test edx, edx
        js 1f
        test r12d, r12d
        js 1f
        cmp edx, dword ptr Ov(OV_SHOT + SHOT_VW)
        jge 1f
        cmp r12d, dword ptr Ov(OV_SHOT + SHOT_VH)
        jge 1f
        mov r8d, r12d
        call pix_at
1:      or eax, 0xFF000000
        mov ecx, dword ptr [rsp + DM_X0]
        mov edx, dword ptr [rsp + DM_X1]
        sub edx, ecx
        sub ecx, dword ptr [rsp + DM_XA]
        lea r8, [rbp + rcx*4]
2:      mov dword ptr [r8], eax
        add r8, 4
        dec edx
        jnz 2b
.Ldm_cell_next:
        inc edi
        cmp edi, MAG_COLS
        jb .Ldm_cell
        mov qword ptr [rsp + DM_ROW], rbp
        movsxd rdi, dword ptr [rbx + SURF_STRIDE]
        shl rdi, 2
3:      inc esi
        cmp esi, r13d
        jge .Ldm_crow_next
        add rbp, rdi
        mov r8, rbp
        mov r9, qword ptr [rsp + DM_ROW]
        mov ecx, dword ptr [rsp + DM_XB]
        sub ecx, dword ptr [rsp + DM_XA]
        call px_copy
        jmp 3b
.Ldm_crow_next:
        inc r14d
        cmp r14d, MAG_ROWS
        jb .Ldm_crow
.Ldm_cells_done:
        mov rsi, qword ptr [rsp + DM_V]
        mov eax, dword ptr [rsp + DM_GRID + RC_L]       /* the cross through the center cell */
        imul ecx, r15d, MAG_COLS / 2
        add eax, ecx
        mov dword ptr [rsp + DM_CX], eax
        mov eax, dword ptr [rsp + DM_GRID + RC_T]
        imul ecx, r15d, MAG_ROWS / 2
        add eax, ecx
        mov dword ptr [rsp + DM_CY], eax
        mov eax, dword ptr [rsp + DM_GRID + RC_L]       /* h1 = {grid.l, cyy, cx, cyy + cell} */
        mov dword ptr [rsp + DM_TMP + RC_L], eax
        mov eax, dword ptr [rsp + DM_CY]
        mov dword ptr [rsp + DM_TMP + RC_T], eax
        add eax, r15d
        mov dword ptr [rsp + DM_TMP + RC_B], eax
        mov eax, dword ptr [rsp + DM_CX]
        mov dword ptr [rsp + DM_TMP + RC_R], eax
        mov rcx, rbx
        lea rdx, [rsp + DM_TMP]
        mov r8d, ACCENT
        mov r9d, 90
        call d_fill_alpha
        mov eax, dword ptr [rsp + DM_CX]        /* h2 = {cx + cell, cyy, grid.r, cyy + cell} */
        add eax, r15d
        mov dword ptr [rsp + DM_TMP + RC_L], eax
        mov eax, dword ptr [rsp + DM_CY]
        mov dword ptr [rsp + DM_TMP + RC_T], eax
        add eax, r15d
        mov dword ptr [rsp + DM_TMP + RC_B], eax
        mov eax, dword ptr [rsp + DM_GRID + RC_R]
        mov dword ptr [rsp + DM_TMP + RC_R], eax
        mov rcx, rbx
        lea rdx, [rsp + DM_TMP]
        mov r8d, ACCENT
        mov r9d, 90
        call d_fill_alpha
        mov eax, dword ptr [rsp + DM_CX]        /* v1 = {cx, grid.t, cx + cell, cyy} */
        mov dword ptr [rsp + DM_TMP + RC_L], eax
        add eax, r15d
        mov dword ptr [rsp + DM_TMP + RC_R], eax
        mov eax, dword ptr [rsp + DM_GRID + RC_T]
        mov dword ptr [rsp + DM_TMP + RC_T], eax
        mov eax, dword ptr [rsp + DM_CY]
        mov dword ptr [rsp + DM_TMP + RC_B], eax
        mov rcx, rbx
        lea rdx, [rsp + DM_TMP]
        mov r8d, ACCENT
        mov r9d, 90
        call d_fill_alpha
        mov eax, dword ptr [rsp + DM_CX]        /* v2 = {cx, cyy + cell, cx + cell, grid.b} */
        mov dword ptr [rsp + DM_TMP + RC_L], eax
        add eax, r15d
        mov dword ptr [rsp + DM_TMP + RC_R], eax
        mov eax, dword ptr [rsp + DM_CY]
        add eax, r15d
        mov dword ptr [rsp + DM_TMP + RC_T], eax
        mov eax, dword ptr [rsp + DM_GRID + RC_B]
        mov dword ptr [rsp + DM_TMP + RC_B], eax
        mov rcx, rbx
        lea rdx, [rsp + DM_TMP]
        mov r8d, ACCENT
        mov r9d, 90
        call d_fill_alpha
        mov eax, dword ptr [rsp + DM_CX]        /* ctr = {cx - 1, cyy - 1, cx + cell + 1, cyy + cell + 1} */
        dec eax
        mov dword ptr [rsp + DM_TMP + RC_L], eax
        lea eax, [rax + r15 + 2]
        mov dword ptr [rsp + DM_TMP + RC_R], eax
        mov eax, dword ptr [rsp + DM_CY]
        dec eax
        mov dword ptr [rsp + DM_TMP + RC_T], eax
        lea eax, [rax + r15 + 2]
        mov dword ptr [rsp + DM_TMP + RC_B], eax
        mov rcx, rbx
        lea rdx, [rsp + DM_TMP]
        mov r8d, 1
        mov r9d, 0xFFFFFF
        call d_frame
        mov eax, dword ptr [rsp + DM_GRID + RC_L]       /* gframe = {grid.l - 1, grid.t - 1, grid.r + 1, grid.b + 1} */
        dec eax
        mov dword ptr [rsp + DM_TMP + RC_L], eax
        mov eax, dword ptr [rsp + DM_GRID + RC_T]
        dec eax
        mov dword ptr [rsp + DM_TMP + RC_T], eax
        mov eax, dword ptr [rsp + DM_GRID + RC_R]
        inc eax
        mov dword ptr [rsp + DM_TMP + RC_R], eax
        mov eax, dword ptr [rsp + DM_GRID + RC_B]
        inc eax
        mov dword ptr [rsp + DM_TMP + RC_B], eax
        movss xmm0, dword ptr Ov(OV_S)
        movss xmm2, dword ptr [rip + .Lf_4]
        mulss xmm2, xmm0
        movss xmm3, dword ptr [rip + .Lf_1_5]
        mulss xmm3, xmm0
        mov dword ptr [rsp + 32], 0x334155
        mov dword ptr [rsp + 40], 255
        mov rcx, rbx
        lea rdx, [rsp + DM_TMP]
        call ui_round_border
        mov eax, dword ptr [rsi + VIS_MAG + RC_L]       /* info = {m.l, grid.b + 1, m.r, m.b} */
        mov dword ptr [rsp + DM_INFO + RC_L], eax
        mov eax, dword ptr [rsp + DM_GRID + RC_B]
        inc eax
        mov dword ptr [rsp + DM_INFO + RC_T], eax
        mov eax, dword ptr [rsi + VIS_MAG + RC_R]
        mov dword ptr [rsp + DM_INFO + RC_R], eax
        mov eax, dword ptr [rsi + VIS_MAG + RC_B]
        mov dword ptr [rsp + DM_INFO + RC_B], eax
        mov edx, dword ptr [rsi + VIS_MAG_PT + PT_X]
        mov r8d, dword ptr [rsi + VIS_MAG_PT + PT_Y]
        call pix_at
        mov dword ptr [rsp + DM_COL], eax
        /* swr = {info.l + S(9), info.t + S(8) + S(18) + (S(18) - S(10)) / 2, ... + S(10)} */
        mov eax, dword ptr [rip + ovp_st + ST_S18]
        sub eax, dword ptr [rip + ovp_st + ST_S10]
        mov edx, eax
        shr edx, 31
        add eax, edx
        sar eax, 1
        add eax, dword ptr [rsp + DM_INFO + RC_T]
        add eax, dword ptr [rip + ovp_st + ST_S8]
        add eax, dword ptr [rip + ovp_st + ST_S18]
        mov dword ptr [rsp + DM_TMP + RC_T], eax
        mov ecx, eax
        add ecx, dword ptr [rip + ovp_st + ST_S10]
        mov dword ptr [rsp + DM_TMP + RC_B], ecx
        mov eax, dword ptr [rsp + DM_INFO + RC_L]
        add eax, dword ptr [rip + ovp_st + ST_S9]
        mov dword ptr [rsp + DM_TMP + RC_L], eax
        add eax, dword ptr [rip + ovp_st + ST_S10]
        mov dword ptr [rsp + DM_TMP + RC_R], eax
        mov r12d, eax                           /* swr.right */
        movss xmm2, dword ptr [rip + .Lf_3]
        mulss xmm2, dword ptr Ov(OV_S)
        mov r9d, dword ptr [rsp + DM_COL]
        mov dword ptr [rsp + 32], 0x64748B
        mov dword ptr [rsp + 40], 0
        mov rcx, rbx
        lea rdx, [rsp + DM_TMP]
        call ui_round_panel
        cmp byte ptr [rsi + VIS_MAG_HINT], 0
        je .Ldm_no_sep
        mov eax, dword ptr [rsp + DM_INFO + RC_L]
        add eax, dword ptr [rip + ovp_st + ST_S9]
        mov dword ptr [rsp + DM_TMP + RC_L], eax
        mov eax, dword ptr [rsp + DM_INFO + RC_R]
        sub eax, dword ptr [rip + ovp_st + ST_S9]
        mov dword ptr [rsp + DM_TMP + RC_R], eax
        mov eax, dword ptr [rsp + DM_INFO + RC_T]
        add eax, dword ptr [rip + ovp_st + ST_S8]
        mov ecx, dword ptr [rip + ovp_st + ST_S18]
        lea eax, [rax + rcx*2]
        add eax, dword ptr [rip + ovp_st + ST_S5]
        mov dword ptr [rsp + DM_TMP + RC_T], eax
        inc eax
        mov dword ptr [rsp + DM_TMP + RC_B], eax
        mov rcx, rbx
        lea rdx, [rsp + DM_TMP]
        mov r8d, 0x334155
        mov r9d, 180
        call d_fill_alpha
.Ldm_no_sep:
        /* ty = info.t + S(8) + (lh - S(16)) / 2; text lines at ty and ty + lh */
        mov eax, dword ptr [rip + ovp_st + ST_S18]
        sub eax, dword ptr [rip + ovp_st + ST_S16]
        mov edx, eax
        shr edx, 31
        add eax, edx
        sar eax, 1
        add eax, dword ptr [rsp + DM_INFO + RC_T]
        add eax, dword ptr [rip + ovp_st + ST_S8]
        mov dword ptr [rsp + DM_TY], eax
        /* the text's glyphs stay within [ty, ty + lh + 2 * S(12)) (or + 2*S(18) + S(10)
         * when the two hint lines are shown): a band farther away gets no pixel of it */
        mov ecx, dword ptr [rip + ovp_st + ST_S12]
        mov edx, eax
        sub edx, ecx
        cmp dword ptr [rsp + DM_B + RC_B], edx
        jle .Ldm_mask
        lea edx, [rcx + rcx*2]
        add edx, eax
        add edx, dword ptr [rip + ovp_st + ST_S18]
        cmp byte ptr [rsi + VIS_MAG_HINT], 0
        je .Ldm_band_cmp
        mov ecx, dword ptr [rip + ovp_st + ST_S18]
        lea edx, [rdx + rcx*2]
        add edx, dword ptr [rip + ovp_st + ST_S10]
.Ldm_band_cmp:
        cmp dword ptr [rsp + DM_B + RC_T], edx
        jge .Ldm_mask
        lea r8, [rsp + DM_L1]                   /* L"%d, %d" */
        mov eax, dword ptr [rsi + VIS_MAG_PT + PT_X]
        add eax, dword ptr Ov(OV_SHOT + SHOT_VX)
        call ovp_put_int
        mov dword ptr [r8], 0x0020002C
        add r8, 4
        mov eax, dword ptr [rsi + VIS_MAG_PT + PT_Y]
        add eax, dword ptr Ov(OV_SHOT + SHOT_VY)
        call ovp_put_int
        mov word ptr [r8], 0
        lea r8, [rsp + DM_L2]
        cmp byte ptr [rsi + VIS_MAG_HEX], 0
        je 5f
        mov word ptr [r8], 0x23                 /* L"#%06X" */
        mov edx, dword ptr [rsp + DM_COL]
        mov ecx, 20
4:      mov eax, edx
        shr eax, cl
        and eax, 15
        lea r9d, [rax + 0x30]
#if OVP_BREAK == 3 /* broken: lowercase hex digits */
        add eax, 0x57
#else
        add eax, 0x37                           /* 'A' - 10 */
#endif
        cmp r9d, 0x39
        cmovbe eax, r9d
        mov word ptr [r8 + 2], ax
        add r8, 2
        sub ecx, 4
        jns 4b
        mov word ptr [r8 + 2], 0
        jmp 6f
5:      mov eax, dword ptr [rsp + DM_COL]       /* L"%d, %d, %d" */
        shr eax, 16
        and eax, 255
        call ovp_put_int
        mov dword ptr [r8], 0x0020002C
        add r8, 4
        mov eax, dword ptr [rsp + DM_COL]
        shr eax, 8
        and eax, 255
        call ovp_put_int
        mov dword ptr [r8], 0x0020002C
        add r8, 4
        mov eax, dword ptr [rsp + DM_COL]
        and eax, 255
        call ovp_put_int
        mov word ptr [r8], 0
6:      lea rcx, [rsp + DM_B]
        mov edx, dword ptr [rsp + DM_INFO + RC_L]
        add edx, dword ptr [rip + ovp_st + ST_S9]
        mov r8d, dword ptr [rsp + DM_TY]
        lea r9, [rsp + DM_L1]
        mov dword ptr [rsp + 32], 0xCBD5E1
        call draw_text_at
        lea rcx, [rsp + DM_B]
        mov edx, r12d
        add edx, dword ptr [rip + ovp_st + ST_S6]
        mov r8d, dword ptr [rsp + DM_TY]
        add r8d, dword ptr [rip + ovp_st + ST_S18]
        lea r9, [rsp + DM_L2]
        mov dword ptr [rsp + 32], 0xF8FAFC
        call draw_text_at
        cmp byte ptr [rsi + VIS_MAG_HINT], 0
        je .Ldm_flush
        lea rcx, [rsp + DM_B]
        mov edx, dword ptr [rsp + DM_INFO + RC_L]
        add edx, dword ptr [rip + ovp_st + ST_S9]
        mov r8d, dword ptr [rsp + DM_TY]
        mov eax, dword ptr [rip + ovp_st + ST_S18]
        add r8d, eax
        add r8d, eax
        add r8d, dword ptr [rip + ovp_st + ST_S10]
        TR r9, MAG_HINT_COPY
        mov dword ptr [rsp + 32], 0x94A3B8
        call draw_text_at
        lea rcx, [rsp + DM_B]
        mov edx, dword ptr [rsp + DM_INFO + RC_L]
        add edx, dword ptr [rip + ovp_st + ST_S9]
        mov r8d, dword ptr [rsp + DM_TY]
        mov eax, dword ptr [rip + ovp_st + ST_S18]
        imul eax, eax, 3
        add r8d, eax
        add r8d, dword ptr [rip + ovp_st + ST_S10]
        TR r9, MAG_HINT_FMT
        mov dword ptr [rsp + 32], 0x94A3B8
        call draw_text_at
.Ldm_flush:
        API GdiFlush
.Ldm_mask:
        cmp byte ptr Ov(OV_DC), 0
        je .Ldm_ret
        cmp byte ptr [rip + ovp_pass], PASS_MAG
        jne .Ldm_ret
        RCOPY([rsp+DM_TMP], [rsi+VIS_MAG])
        movss xmm2, dword ptr [rip + .Lf_12]
        mulss xmm2, dword ptr Ov(OV_S)
        mov rcx, rbx
        lea rdx, [rsp + DM_TMP]
        mov r9d, 255
        call ui_round_mask_alpha
.Ldm_ret:
        add rsp, 376
        pop r15
        pop r14
        pop r13
        pop r12
        pop rbp
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void draw_toolbar(const Surf *s, RECT B, const Visual *v): bars, buttons, tooltip */
#define DT_B 80
#define DT_TMP 96
#define DT_HTIP 128
#define DT_HTB 132
#define DT_HPB 133
#define DT_PS 136
#define DT_PC 140
#define DT_ITEMS 144
FUNC draw_toolbar
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG rbp
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        ALLOC DT_ITEMS + BAR_ITEMS_BYTES + 8
        ENDPROLOG
        mov rbx, rcx
        mov rsi, r8
        RCOPY([rsp+DT_B], [rdx])
        JEMPTY(rsi + VIS_TB, .Ldt_ret)
        ST_ENSURE
        mov rcx, rbx
        lea rdx, [rsi + VIS_TB]
        call touches
        mov r12d, eax                           /* hit_tb */
        xor r13d, r13d                          /* hit_pb */
        JEMPTY(rsi + VIS_PB, 1f)
        mov rcx, rbx
        lea rdx, [rsi + VIS_PB]
        call touches
        mov r13d, eax
1:      xor r14d, r14d                          /* hit_tip */
        JEMPTY(rsi + VIS_TIP, 2f)
        mov rcx, rbx
        lea rdx, [rsi + VIS_TIP]
        call touches
        mov r14d, eax
2:      cmp byte ptr Ov(OV_DC), 0               /* composition: the bars and the tooltip apart */
        je 3f
        cmp byte ptr [rip + ovp_pass], PASS_TIP
        jne 1f
        mov dword ptr [rsp + DT_HTIP], r14d
        test r14d, r14d
        jz .Ldt_ret
        jmp .Ldt_tip
1:      cmp byte ptr [rip + ovp_pass], PASS_BAR
        jne .Ldt_ret
        xor r14d, r14d
3:      mov dword ptr [rsp + DT_HTIP], r14d
        mov byte ptr [rsp + DT_HTB], r12b
        mov byte ptr [rsp + DT_HPB], r13b
        mov eax, r12d
        or eax, r13d
        or eax, r14d
        jz .Ldt_ret
        test r12d, r12d                         /* the bars */
        jz 3f
        RCOPY([rsp+DT_TMP], [rsi+VIS_TB])
        movss xmm2, dword ptr [rip + .Lf_11]
        mulss xmm2, dword ptr Ov(OV_S)
        mov rax, qword ptr [rip + ui_pal]
        mov r9d, dword ptr [rax + P_BG*4]
        mov ecx, dword ptr [rax + P_EDGE*4]
        mov dword ptr [rsp + 32], ecx
        xor eax, eax
        cmp byte ptr Ov(OV_DC), 0
        setne al
        mov dword ptr [rsp + 40], eax
        mov rcx, rbx
        lea rdx, [rsp + DT_TMP]
        call ui_round_panel
3:      test r13d, r13d
        jz 4f
        RCOPY([rsp+DT_TMP], [rsi+VIS_PB])
        movss xmm2, dword ptr [rip + .Lf_10]
        mulss xmm2, dword ptr Ov(OV_S)
        mov rax, qword ptr [rip + ui_pal]
        mov r9d, dword ptr [rax + P_BG*4]
        mov ecx, dword ptr [rax + P_EDGE*4]
        mov dword ptr [rsp + 32], ecx
        xor eax, eax
        cmp byte ptr Ov(OV_DC), 0
        setne al
        mov dword ptr [rsp + 40], eax
        mov rcx, rbx
        lea rdx, [rsp + DT_TMP]
        call ui_round_panel
4:      call prop_color_idx
        mov dword ptr [rsp + DT_PC], eax
        mov rcx, rsi
        lea rdx, [rsp + DT_ITEMS]
        call tb_items
        mov r15d, eax                           /* items left */
        lea rdi, [rsp + DT_ITEMS]
.Ldt_item:
        test r15d, r15d
        jle .Ldt_bars_done
        lea rax, [rsp + DT_ITEMS]               /* a gap after the button before it in its bar: */
        cmp rdi, rax                            /* a separator in the middle */
        je 0f
        mov eax, dword ptr [rdi + ITEM_RC + RC_T]
        cmp eax, dword ptr [rdi - ITEM_BYTES + ITEM_RC + RC_T]
        jne 0f
        mov ecx, dword ptr [rdi - ITEM_BYTES + ITEM_RC + RC_R]
        cmp ecx, dword ptr [rdi + ITEM_RC + RC_L]
        jge 0f
        mov edx, dword ptr [rip + ovp_st + ST_S9]
        shr edx, 1
        add ecx, edx
        mov dword ptr [rsp + DT_TMP + RC_L], ecx
        inc ecx
        mov dword ptr [rsp + DT_TMP + RC_R], ecx
        add eax, dword ptr [rip + ovp_st + ST_S6]
        mov dword ptr [rsp + DT_TMP + RC_T], eax
        mov eax, dword ptr [rdi + ITEM_RC + RC_B]
        sub eax, dword ptr [rip + ovp_st + ST_S6]
        mov dword ptr [rsp + DT_TMP + RC_B], eax
        mov rcx, rbx
        lea rdx, [rsp + DT_TMP]
        call touches
        test eax, eax
        jz 0f
        mov rcx, rbx
        lea rdx, [rsp + DT_TMP]
        mov rax, qword ptr [rip + ui_pal]
        mov r8d, dword ptr [rax + P_SEP*4]
        call d_fill
0:      OVERLAP rdi + ITEM_RC, rbx + SURF_CL, .Ldt_next
        mov ebp, dword ptr [rdi + ITEM_ID]      /* id */
        xor r12d, r12d                          /* active */
        lea eax, [rbp - T_RECT]
        cmp eax, T_LAST - T_RECT
        ja 1f
        cmp ebp, dword ptr Ov(OV_TOOL)
        jne 1f
        mov r12d, 1
1:      mov ecx, ebp
        call ov_style_active
        movzx eax, al
        or r12d, eax
        xor r13d, r13d                          /* disabled */
        cmp ebp, B_UNDO
        jne 3f
        cmp dword ptr Ov(OV_NOPS), 0
        jne 3f
        mov r13d, 1
3:      cmp ebp, B_REDO
        jne 4f
        mov eax, dword ptr Ov(OV_NOPS)
        cmp eax, dword ptr Ov(OV_NOPS_ALL)
        jl 4f
        mov r13d, 1
4:      cmp ebp, B_FRONT                        /* front, back: the key's bit, id + 4, says the pick can go there */
        jb 16f
        cmp ebp, B_BACK
        ja 16f
        lea eax, [rbp + 4]
        mov rcx, qword ptr [rsi + VIS_TB_KEY]
        bt rcx, rax
        jc 16f
        mov r13d, 1
16:     mov ecx, ebp
        call ov_style_disabled
        movzx eax, al
        or r13d, eax
        cmp ebp, B_OK                           /* B_OK: solid green pill */
        jne 17f
        test r13d, r13d
        jnz 17f
        mov rax, qword ptr [rip + ui_pal]
        mov r8d, dword ptr [rax + P_OK*4]
        cmp ebp, dword ptr Ov(OV_HOVER)
        jne 5f
        mov edx, 0x15803D
        mov ecx, 0x16A34A
        cmp dword ptr [rax + P_OK*4], 0x22C55E
        cmove edx, ecx
        mov r8d, edx
        cmp dword ptr Ov(OV_DRAG), DR_BUTTON
        jne 5f
        cmp dword ptr Ov(OV_BTN_DOWN), B_OK
        jne 5f
        mov edx, 0x166534
        mov ecx, 0x15803D
        cmp dword ptr [rax + P_OK*4], 0x22C55E
        cmove edx, ecx
        mov r8d, edx
        jmp 5f
17:     lea eax, [rbp - B_COLOR]                /* swatches show selection ring, never P_ON fill */
        cmp eax, B_CUSTOM - B_COLOR
        jbe 18f
        mov rax, qword ptr [rip + ui_pal]
        mov r8d, dword ptr [rax + P_ON*4]
        test r12d, r12d
        jnz 5f
        jmp 19f
18:     test r12d, r12d
        jnz 6f
        mov rax, qword ptr [rip + ui_pal]
19:     test r13d, r13d
        jnz 6f
        cmp ebp, dword ptr Ov(OV_HOVER)
        jne 6f
        mov r8d, dword ptr [rax + P_HOVER*4]
        cmp dword ptr Ov(OV_DRAG), DR_BUTTON
        jne 5f
        cmp ebp, dword ptr Ov(OV_BTN_DOWN)
        jne 5f
        mov r8d, dword ptr [rax + P_DOWN*4]
5:      mov eax, dword ptr [rdi + ITEM_RC + RC_L]
        add eax, dword ptr [rip + ovp_st + ST_S1]
        mov dword ptr [rsp + DT_TMP + RC_L], eax
        mov eax, dword ptr [rdi + ITEM_RC + RC_T]
        mov dword ptr [rsp + DT_TMP + RC_T], eax
        mov eax, dword ptr [rdi + ITEM_RC + RC_R]
        sub eax, dword ptr [rip + ovp_st + ST_S1]
        mov dword ptr [rsp + DT_TMP + RC_R], eax
        mov eax, dword ptr [rdi + ITEM_RC + RC_B]
        mov dword ptr [rsp + DT_TMP + RC_B], eax
        movss xmm2, dword ptr [rip + .Lf_7]
        mulss xmm2, dword ptr Ov(OV_S)
        mov r9d, r8d
        mov dword ptr [rsp + 32], 255
        mov rcx, rbx
        lea rdx, [rsp + DT_TMP]
        call ui_round_fill
6:      mov rcx, rbx
        mov edx, ebp
        lea r8, [rdi + ITEM_RC]
        lea r9, [rsp + DT_B]
        call ov_style_button
        test al, al
        jnz .Ldt_next
        mov r8d, dword ptr [rip + ovp_st + ST_S18]        /* center icon inside button's own w x h */
        mov eax, dword ptr [rdi + ITEM_RC + RC_R]
        sub eax, dword ptr [rdi + ITEM_RC + RC_L]
        sub eax, r8d
        xorps xmm0, xmm0
        cvtsi2ss xmm0, eax
        mulss xmm0, dword ptr [rip + .Lf_half]
        xorps xmm2, xmm2
        cvtsi2ss xmm2, dword ptr [rdi + ITEM_RC + RC_L]
        addss xmm2, xmm0
        mov eax, dword ptr [rdi + ITEM_RC + RC_B]
        sub eax, dword ptr [rdi + ITEM_RC + RC_T]
        sub eax, r8d
        xorps xmm0, xmm0
        cvtsi2ss xmm0, eax
        mulss xmm0, dword ptr [rip + .Lf_half]
        xorps xmm3, xmm3
        cvtsi2ss xmm3, dword ptr [rdi + ITEM_RC + RC_T]
        addss xmm3, xmm0
        mov rdx, qword ptr [rip + ui_pal]                 /* ic = disabled ? off : active ? on : the plain one */
        mov eax, dword ptr [rdx + P_ICON*4]
        test r12d, r12d
        cmovnz eax, dword ptr [rdx + P_ICON_ON*4]
        test r13d, r13d
        cmovnz eax, dword ptr [rdx + P_ICON_OFF*4]
        lea ecx, [rbp - T_RECT]
        cmp ecx, T_LAST - T_RECT
        ja 7f
        lea edx, [rcx + DIC_RECT]                /* a tool */
        jmp 8f
7:      lea ecx, [rbp - B_UNDO]
        cmp ecx, B_LAST - B_UNDO
        ja 11f
        cmp ebp, B_OK                           /* B_OK icon: crisp white on green pill */
        jne 10f
        test r13d, r13d
        jnz 10f
        mov eax, 0xFFFFFF
10:     lea edx, [rcx + DIC_UNDO]
        cmp ebp, B_OK                           /* it copies a capture, and only gives back a given picture */
        jne 8f
        cmp byte ptr [rip + ov_picture], 0
        je 8f
        mov edx, DIC_CHECK
8:      mov dword ptr [rsp + 40], eax
        xorps xmm0, xmm0
        cvtsi2ss xmm0, dword ptr [rip + ovp_st + ST_S18]
        movss dword ptr [rsp + 32], xmm0
        mov rcx, rbx
        call d_icon
        jmp .Ldt_next
11:     lea ecx, [rbp - B_COLOR]
        cmp ecx, B_CUSTOM - B_COLOR - 1
        ja .Ldt_next
        mov r12d, ecx                           /* 15x15 centered rounded swatch */
        call ov_style_swatch_color
        mov r13d, eax
        mov r8d, dword ptr [rdi + ITEM_RC + RC_R]
        sub r8d, dword ptr [rdi + ITEM_RC + RC_L]       /* bw */
        mov r9d, dword ptr [rdi + ITEM_RC + RC_B]
        sub r9d, dword ptr [rdi + ITEM_RC + RC_T]       /* bh */
        mov eax, r8d
        cmp eax, r9d
        cmovg eax, r9d
        sub eax, 2                              /* max swatch fits inside clip */
        mov ecx, dword ptr [rip + ovp_st + ST_S15]
        cmp ecx, 5
        mov edx, 5
        cmovl ecx, edx
        cmp eax, ecx
        cmovg eax, ecx                          /* side */
        mov edx, r8d
        sub edx, eax
        sar edx, 1
        add edx, dword ptr [rdi + ITEM_RC + RC_L]
        mov dword ptr [rsp + DT_TMP + RC_L], edx
        add edx, eax
        mov dword ptr [rsp + DT_TMP + RC_R], edx
        mov edx, r9d
        sub edx, eax
        sar edx, 1
        add edx, dword ptr [rdi + ITEM_RC + RC_T]
        mov dword ptr [rsp + DT_TMP + RC_T], edx
        add edx, eax
        mov dword ptr [rsp + DT_TMP + RC_B], edx
        mov rdx, qword ptr [rip + ui_pal]
        mov eax, dword ptr [rdx + P_SWATCH*4]
        mov dword ptr [rsp + 32], eax
        mov eax, dword ptr [rdx + P_BG*4]
        mov dword ptr [rsp + 40], eax
        mov eax, dword ptr [rdx + P_RING*4]
        mov dword ptr [rsp + 48], eax
        xor eax, eax
        cmp r12d, dword ptr [rsp + DT_PC]
        sete al
        mov dword ptr [rsp + 56], eax
        mov eax, dword ptr Ov(OV_S)
        mov dword ptr [rsp + 64], eax
        mov r9d, r13d
        movss xmm2, dword ptr [rip + .Lf_4]
        mulss xmm2, dword ptr Ov(OV_S)
        mov rcx, rbx
        lea rdx, [rsp + DT_TMP]
        call ui_swatch_draw
.Ldt_next:
        add rdi, ITEM_BYTES
        dec r15d
        jmp .Ldt_item
.Ldt_bars_done:
        cmp byte ptr Ov(OV_DC), 0
        je .Ldt_tip
        cmp byte ptr [rip + ovp_pass], PASS_BAR
        jne .Ldt_tip
        cmp byte ptr [rsp + DT_HTB], 0
        je 21f
        RCOPY([rsp+DT_TMP], [rsi+VIS_TB])
        movss xmm2, dword ptr [rip + .Lf_11]
        mulss xmm2, dword ptr Ov(OV_S)
        mov rcx, rbx
        lea rdx, [rsp + DT_TMP]
        mov r9d, 255
        call ui_round_mask_alpha
21:     cmp byte ptr [rsp + DT_HPB], 0
        je .Ldt_tip
        RCOPY([rsp+DT_TMP], [rsi+VIS_PB])
        movss xmm2, dword ptr [rip + .Lf_10]
        mulss xmm2, dword ptr Ov(OV_S)
        mov rcx, rbx
        lea rdx, [rsp + DT_TMP]
        mov r9d, 255
        call ui_round_mask_alpha
.Ldt_tip:
        cmp dword ptr [rsp + DT_HTIP], 0
        je .Ldt_ret
        RCOPY([rsp+DT_TMP], [rsi+VIS_TIP])
        movss xmm2, dword ptr [rip + .Lf_6]
        mulss xmm2, dword ptr Ov(OV_S)
        mov rax, qword ptr [rip + ui_pal]
        mov r9d, dword ptr [rax + P_TIP_BG*4]
        mov ecx, dword ptr [rax + P_TIP_EDGE*4]
        mov dword ptr [rsp + 32], ecx
        xor eax, eax
        cmp byte ptr Ov(OV_DC), 0
        setne al
        mov dword ptr [rsp + 40], eax
        mov rcx, rbx
        lea rdx, [rsp + DT_TMP]
        call ui_round_panel
        mov ecx, dword ptr Ov(OV_TIP)
        mov rdx, qword ptr [rsi + VIS_TB_KEY]
        shr rdx, 35                             /* the property bar's tool */
        and edx, 15
        call tip_text
        mov r8, rax
        lea rcx, [rsp + DT_B]
        lea rdx, [rsi + VIS_TIP]
        mov rax, qword ptr [rip + ui_pal]
        mov r9d, dword ptr [rax + P_TIP_TEXT*4]
        call draw_text_in
        API GdiFlush
        cmp byte ptr Ov(OV_DC), 0
        je .Ldt_ret
        RCOPY([rsp+DT_TMP], [rsi+VIS_TIP])
        movss xmm2, dword ptr [rip + .Lf_6]
        mulss xmm2, dword ptr Ov(OV_S)
        mov rcx, rbx
        lea rdx, [rsp + DT_TMP]
        mov r9d, 255
        call ui_round_mask_alpha
.Ldt_ret:
        add rsp, DT_ITEMS + BAR_ITEMS_BYTES + 8
        pop r15
        pop r14
        pop r13
        pop r12
        pop rbp
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF
