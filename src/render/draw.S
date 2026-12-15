/* draw.S: the software rasterizer (see draw.h).
 *
 * The baseline is SSE2, which every x86-64 CPU has. Where it pays, an AVX2 path
 * is chosen at run time: draw_cpu is 0 = not probed yet, 1 = SSE2, 2 = AVX2. Both
 * paths give the same pixels to the last bit: floating point is evaluated in one
 * fixed order, operation by operation.
 *
 * What makes it fast: the rows of an arrow or polygon visit only the span its
 * edges allow, not the whole bounding box; a stroke's mask skips empty runs eight
 * bytes at a time, 64 with AVX2; the hot loops run eight pixels per step with AVX2. */
#include "core/asm.inc"
#include "render/draw_internal.inc"

        .section .rdata,"dr"
        .balign 32
.Lv_iota:       .long 0, 1, 2, 3, 4, 5, 6, 7
/* vpshufb: four pixels by channel, B B B B G G G G R R R R A A A A */
.Lk_planes:     .byte 0, 4, 8, 12, 1, 5, 9, 13, 2, 6, 10, 14, 3, 7, 11, 15
.Lk_7f:         .long 0x7F7F7F, 0x7F7F7F, 0x7F7F7F, 0x7F7F7F
.Lk_0f:         .long 0x0F0F0F, 0x0F0F0F, 0x0F0F0F, 0x0F0F0F
.Lk_b:          .long 0x0000FF, 0x0000FF, 0x0000FF, 0x0000FF
.Lk_g:          .long 0x00FF00, 0x00FF00, 0x00FF00, 0x00FF00
.Lk_r:          .long 0xFF0000, 0xFF0000, 0xFF0000, 0xFF0000
.Lk_alpha:      .long 0xFF000000, 0xFF000000, 0xFF000000, 0xFF000000

        .bss
        .balign 8
g_mask:         .space 8                /* coverage mask of d_polyline, kept between calls */
g_mask_cap:     .space 8
        .globl draw_cpu
draw_cpu:       .space 4

/* ---- CPU level ------------------------------------------------------------------ */

/* eax = 1 (SSE2) or 2 (AVX2 usable); also stored in draw_cpu. Keeps every other register. */
FUNC draw_cpu_probe
        PUSHREG rbx
        PUSHREG rcx
        PUSHREG rdx
        ENDPROLOG
        mov eax, 1
        xor ecx, ecx
        cpuid
        and ecx, 0x18000000             /* OSXSAVE and AVX */
        cmp ecx, 0x18000000
        jne 1f
        xor ecx, ecx
        xgetbv
        and eax, 6                      /* the OS saves xmm and ymm state */
        cmp eax, 6
        jne 1f
        mov eax, 7
        xor ecx, ecx
        cpuid
        test ebx, 0x20                  /* AVX2 */
        jz 1f
        mov eax, 2
        jmp 2f
1:      mov eax, 1
2:      mov dword ptr [rip + draw_cpu], eax
        pop rdx
        pop rcx
        pop rbx
        ret
ENDF

/* ---- void d_dim_row(uint32_t *d, const uint32_t *s, int n) -------------------------
 * d[i] = ((s[i] & 0xFEFEFE) >> 1) + ((s[i] & 0xF0F0F0) >> 4): 56% brightness. d may
 * be s. */

FUNC d_dim_row
        ENDPROLOG
        test r8d, r8d
        jle .Ldr_ret
        CPU_LEVEL
        cmp eax, 2
        jne .Ldr_sse
        cmp r8d, 8
        jb .Ldr_sse
        vpbroadcastd ymm4, dword ptr [rip + .Lk_7f]
        vpbroadcastd ymm5, dword ptr [rip + .Lk_0f]
        movsxd r9, r8d
        vmovdqu ymm3, ymmword ptr [rdx + r9*4 - 32]     /* the last 8, read before the loop */
        lea r9, [rcx + r9*4 - 32]                       /* may dim some of them in place */
        mov eax, r8d
        shr eax, 4                      /* 16 pixels per round */
        jz .Ldr_a8
.Ldr_a16:
        vmovdqu ymm0, ymmword ptr [rdx]
        vmovdqu ymm1, ymmword ptr [rdx + 32]
        vpsrld ymm2, ymm0, 1
        vpsrld ymm0, ymm0, 4
        vpand ymm2, ymm2, ymm4
        vpand ymm0, ymm0, ymm5
        vpaddd ymm0, ymm0, ymm2
        vpsrld ymm2, ymm1, 1
        vpsrld ymm1, ymm1, 4
        vpand ymm2, ymm2, ymm4
        vpand ymm1, ymm1, ymm5
        vpaddd ymm1, ymm1, ymm2
        vmovdqu ymmword ptr [rcx], ymm0
        vmovdqu ymmword ptr [rcx + 32], ymm1
        add rdx, 64
        add rcx, 64
        dec eax
        jnz .Ldr_a16
.Ldr_a8:
        test r8d, 8
        jz .Ldr_at
        vmovdqu ymm0, ymmword ptr [rdx]
        vpsrld ymm2, ymm0, 1
        vpsrld ymm0, ymm0, 4
        vpand ymm2, ymm2, ymm4
        vpand ymm0, ymm0, ymm5
        vpaddd ymm0, ymm0, ymm2
        vmovdqu ymmword ptr [rcx], ymm0
.Ldr_at:
        test r8d, 7                     /* the last 1..7 pixels: the final 8 again */
        jz .Ldr_avx_done
        vpsrld ymm2, ymm3, 1
        vpsrld ymm3, ymm3, 4
        vpand ymm2, ymm2, ymm4
        vpand ymm3, ymm3, ymm5
        vpaddd ymm3, ymm3, ymm2
        vmovdqu ymmword ptr [r9], ymm3
.Ldr_avx_done:
        vzeroupper
        ret
.Ldr_sse:
        movdqa xmm4, xmmword ptr [rip + .Lk_7f]
        movdqa xmm5, xmmword ptr [rip + .Lk_0f]
        mov eax, r8d
        shr eax, 2
        jz .Ldr_s1
.Ldr_s4:
        movdqu xmm0, xmmword ptr [rdx]
        movdqa xmm1, xmm0
        psrld xmm0, 4
        psrld xmm1, 1
        pand xmm0, xmm5
        pand xmm1, xmm4
        paddd xmm0, xmm1
        movdqu xmmword ptr [rcx], xmm0
        add rdx, 16
        add rcx, 16
        dec eax
        jnz .Ldr_s4
.Ldr_s1:
        and r8d, 3
        jz .Ldr_ret
.Ldr_s1_loop:
        mov eax, dword ptr [rdx]
        mov r9d, eax
        shr eax, 1
        shr r9d, 4
        and eax, 0x7F7F7F
        and r9d, 0x0F0F0F
        add eax, r9d
        mov dword ptr [rcx], eax
        add rdx, 4
        add rcx, 4
        dec r8d
        jnz .Ldr_s1_loop
.Ldr_ret:
        ret
ENDF

/* ---- void d_fill(const Surf *s, RECT r, uint32_t c) ---------------------------------
 * rcx = s, rdx = &r, r8d = color. Leaf: uses no stack. */

FUNC d_fill
        ENDPROLOG
        mov eax, dword ptr [rdx + RC_L]
        mov r9d, dword ptr [rdx + RC_T]
        mov r10d, dword ptr [rdx + RC_R]
        mov r11d, dword ptr [rdx + RC_B]
        cmp eax, dword ptr [rcx + SURF_CL]
        cmovl eax, dword ptr [rcx + SURF_CL]
        cmp r9d, dword ptr [rcx + SURF_CT]
        cmovl r9d, dword ptr [rcx + SURF_CT]
        cmp r10d, dword ptr [rcx + SURF_CR]
        cmovg r10d, dword ptr [rcx + SURF_CR]
        cmp r11d, dword ptr [rcx + SURF_CB]
        cmovg r11d, dword ptr [rcx + SURF_CB]
        cmp r10d, eax
        jle .Lfi_ret
        cmp r11d, r9d
        jle .Lfi_ret
        sub r10d, eax                   /* width */
        sub r11d, r9d                   /* height */
        or r8d, 0xFF000000
        sub r9d, dword ptr [rcx + SURF_OY]
        movsxd r9, r9d
        movsxd rdx, dword ptr [rcx + SURF_STRIDE]
        imul r9, rdx
        sub eax, dword ptr [rcx + SURF_OX]
        cdqe
        add r9, rax
        mov rax, qword ptr [rcx + SURF_PX]
        lea r9, [rax + r9*4]            /* first pixel */
        shl rdx, 2                      /* bytes per row */
        cmp r10d, 4
        jb .Lfi_narrow
        movd xmm0, r8d
        pshufd xmm0, xmm0, 0
        lea ecx, [r10 - 4]              /* where the last, possibly overlapping, store goes */
.Lfi_row:
        mov rax, r9
        mov r8d, r10d
        shr r8d, 2
        .p2align 4                      /* the store loop in one 16-byte block: its speed is not left to the size of the code before it */
.Lfi_4:
        movdqu xmmword ptr [rax], xmm0
        add rax, 16
        dec r8d
        jnz .Lfi_4
        movdqu xmmword ptr [r9 + rcx*4], xmm0
        add r9, rdx
        dec r11d
        jnz .Lfi_row
        ret
.Lfi_narrow:                            /* 1 to 3 pixels wide */
        mov rax, r9
        mov ecx, r10d
.Lfi_n1:
        mov dword ptr [rax], r8d
        add rax, 4
        dec ecx
        jnz .Lfi_n1
        add r9, rdx
        dec r11d
        jnz .Lfi_narrow
.Lfi_ret:
        ret
ENDF

/* ---- void d_fill_alpha(const Surf *s, RECT r, uint32_t c, int a) -----------------------
 * Each channel becomes (c * w + d * (256 - w)) >> 8 with w = a + (a >> 7). */

FUNC d_fill_alpha
        cmp r9d, 255
        jge d_fill
        test r9d, r9d
        jle .Lfa_ret
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG rbp
        ENDPROLOG
        mov eax, dword ptr [rdx + RC_L]
        mov r10d, dword ptr [rdx + RC_T]
        mov r11d, dword ptr [rdx + RC_R]
        mov ebx, dword ptr [rdx + RC_B]
        cmp eax, dword ptr [rcx + SURF_CL]
        cmovl eax, dword ptr [rcx + SURF_CL]
        cmp r10d, dword ptr [rcx + SURF_CT]
        cmovl r10d, dword ptr [rcx + SURF_CT]
        cmp r11d, dword ptr [rcx + SURF_CR]
        cmovg r11d, dword ptr [rcx + SURF_CR]
        cmp ebx, dword ptr [rcx + SURF_CB]
        cmovg ebx, dword ptr [rcx + SURF_CB]
        cmp r11d, eax
        jle .Lfa_pop
        cmp ebx, r10d
        jle .Lfa_pop
        sub r11d, eax                   /* width */
        sub ebx, r10d                   /* height */
        sub r10d, dword ptr [rcx + SURF_OY]
        movsxd r10, r10d
        movsxd rdx, dword ptr [rcx + SURF_STRIDE]
        imul r10, rdx
        sub eax, dword ptr [rcx + SURF_OX]
        cdqe
        add r10, rax
        mov rax, qword ptr [rcx + SURF_PX]
        lea rsi, [rax + r10*4]          /* first pixel */
        shl rdx, 2                      /* bytes per row */
        mov eax, r9d
        shr eax, 7
        add r9d, eax                    /* w */
        mov r10d, 256
        sub r10d, r9d                   /* 256 - w */
        mov edi, r8d
        and edi, 0xFF00FF
        imul edi, r9d                   /* red and blue of c, times w */
        mov ecx, r8d
        and ecx, 0x00FF00
        imul ecx, r9d                   /* green of c, times w */
        pxor xmm5, xmm5
        mov eax, r8d
        and eax, 0xFFFFFF
        movd xmm3, eax
        punpcklbw xmm3, xmm5
        punpcklqdq xmm3, xmm3           /* B, G, R, 0 as words, twice */
        movd xmm1, r9d
        pshuflw xmm1, xmm1, 0
        punpcklqdq xmm1, xmm1
        pmullw xmm3, xmm1               /* c * w per channel */
        movd xmm4, r10d
        pshuflw xmm4, xmm4, 0
        punpcklqdq xmm4, xmm4           /* 256 - w in every word */
        movdqa xmm2, xmmword ptr [rip + .Lk_alpha]
.Lfa_row:
        mov rax, rsi
        mov r8d, r11d
        cmp r8d, 4
        jb .Lfa_tail
.Lfa_4:
        movdqu xmm0, xmmword ptr [rax]
        movdqa xmm1, xmm0
        punpcklbw xmm0, xmm5
        punpckhbw xmm1, xmm5
        pmullw xmm0, xmm4
        pmullw xmm1, xmm4
        paddw xmm0, xmm3
        paddw xmm1, xmm3
        psrlw xmm0, 8
        psrlw xmm1, 8
        packuswb xmm0, xmm1
        por xmm0, xmm2
        movdqu xmmword ptr [rax], xmm0
        add rax, 16
        sub r8d, 4
        cmp r8d, 4
        jae .Lfa_4
.Lfa_tail:
        test r8d, r8d
        jz .Lfa_next
.Lfa_1:
        mov r9d, dword ptr [rax]
        mov ebp, r9d
        and r9d, 0xFF00FF
        imul r9d, r10d
        add r9d, edi
        shr r9d, 8
        and r9d, 0xFF00FF
        and ebp, 0x00FF00
        imul ebp, r10d
        add ebp, ecx
        shr ebp, 8
        and ebp, 0x00FF00
        or r9d, ebp
        or r9d, 0xFF000000
        mov dword ptr [rax], r9d
        add rax, 4
        dec r8d
        jnz .Lfa_1
.Lfa_next:
        add rsi, rdx
        dec ebx
        jnz .Lfa_row
.Lfa_pop:
        pop rbp
        pop rdi
        pop rsi
        pop rbx
.Lfa_ret:
        ret
ENDF

/* ---- void d_frame(const Surf *s, RECT r, int t, uint32_t c) ------------------------------
 * A border of thickness t inside r: four fills. */

FUNC d_frame
        mov eax, dword ptr [rdx + RC_R]
        cmp eax, dword ptr [rdx + RC_L]
        jle .Lfr_ret
        mov r10d, dword ptr [rdx + RC_B]
        cmp r10d, dword ptr [rdx + RC_T]
        jle .Lfr_ret
        test r8d, r8d
        jle .Lfr_ret
        sub eax, dword ptr [rdx + RC_L]         /* width */
        sub r10d, dword ptr [rdx + RC_T]        /* height */
        lea r11d, [r8 + r8]
        cmp r11d, eax
        jge 1f
        cmp r11d, r10d
        jl 2f
1:      mov r8d, r9d                            /* too thick for a hole: one fill */
        jmp d_fill
2:      ALLOC 0x58
        ENDPROLOG
        mov qword ptr [rsp + 0x30], rcx         /* s */
        mov qword ptr [rsp + 0x38], rdx         /* &r */
        mov dword ptr [rsp + 0x40], r8d         /* t */
        mov dword ptr [rsp + 0x44], r9d         /* color */
        /* top: left, top, right, top + t */
        mov eax, dword ptr [rdx + RC_L]
        mov dword ptr [rsp + 0x20], eax
        mov eax, dword ptr [rdx + RC_R]
        mov dword ptr [rsp + 0x28], eax
        mov eax, dword ptr [rdx + RC_T]
        mov dword ptr [rsp + 0x24], eax
        add eax, r8d
        mov dword ptr [rsp + 0x2C], eax
        lea rdx, [rsp + 0x20]
        mov r8d, r9d
        call d_fill
        /* bottom: left, bottom - t, right, bottom */
        mov rdx, qword ptr [rsp + 0x38]
        mov eax, dword ptr [rdx + RC_B]
        mov dword ptr [rsp + 0x2C], eax
        sub eax, dword ptr [rsp + 0x40]
        mov dword ptr [rsp + 0x24], eax
        mov rcx, qword ptr [rsp + 0x30]
        lea rdx, [rsp + 0x20]
        mov r8d, dword ptr [rsp + 0x44]
        call d_fill
        /* left: left, top + t, left + t, bottom - t */
        mov rdx, qword ptr [rsp + 0x38]
        mov eax, dword ptr [rdx + RC_T]
        add eax, dword ptr [rsp + 0x40]
        mov dword ptr [rsp + 0x24], eax
        mov eax, dword ptr [rdx + RC_B]
        sub eax, dword ptr [rsp + 0x40]
        mov dword ptr [rsp + 0x2C], eax
        mov eax, dword ptr [rdx + RC_L]
        mov dword ptr [rsp + 0x20], eax
        add eax, dword ptr [rsp + 0x40]
        mov dword ptr [rsp + 0x28], eax
        mov rcx, qword ptr [rsp + 0x30]
        lea rdx, [rsp + 0x20]
        mov r8d, dword ptr [rsp + 0x44]
        call d_fill
        /* right: right - t, top + t, right, bottom - t (top and bottom still set) */
        mov rdx, qword ptr [rsp + 0x38]
        mov eax, dword ptr [rdx + RC_R]
        mov dword ptr [rsp + 0x28], eax
        sub eax, dword ptr [rsp + 0x40]
        mov dword ptr [rsp + 0x20], eax
        mov rcx, qword ptr [rsp + 0x30]
        lea rdx, [rsp + 0x20]
        mov r8d, dword ptr [rsp + 0x44]
        call d_fill
        add rsp, 0x58
.Lfr_ret:
        ret
ENDF

/* ---- void d_dash_frame(const Surf *s, RECT r, uint32_t c1, uint32_t c2, int dash) -------
 * One-pixel outline alternating c1 and c2 every `dash` pixels. */

FUNC d_dash_frame
        mov eax, dword ptr [rdx + RC_R]
        cmp eax, dword ptr [rdx + RC_L]
        jle .Ldf_ret0
        mov eax, dword ptr [rdx + RC_B]
        cmp eax, dword ptr [rdx + RC_T]
        jle .Ldf_ret0
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        PUSHREG rbp
        ENDPROLOG
        mov ebx, dword ptr [rsp + 40 + 64]      /* dash */
        mov eax, 1
        cmp ebx, 1
        cmovl ebx, eax
        or r8d, 0xFF000000                      /* c1 */
        or r9d, 0xFF000000
        xor r9d, r8d                            /* c1 ^ c2: toggles the color */
        mov r10d, dword ptr [rdx + RC_L]
        mov r11d, dword ptr [rdx + RC_T]
        mov esi, dword ptr [rdx + RC_R]
        mov edi, dword ptr [rdx + RC_B]
        movsxd r12, dword ptr [rcx + SURF_STRIDE]
        movsxd r13, dword ptr [rcx + SURF_OX]
        mov r14, qword ptr [rcx + SURF_PX]
        /* rax, rdx = address of pixel (0, y) on the top and the bottom row, 0 when clipped away */
        xor eax, eax
        cmp r11d, dword ptr [rcx + SURF_CT]
        jl 1f
        cmp r11d, dword ptr [rcx + SURF_CB]
        jge 1f
        mov eax, r11d
        sub eax, dword ptr [rcx + SURF_OY]
        cdqe
        imul rax, r12
        sub rax, r13
        lea rax, [r14 + rax*4]
1:
        xor edx, edx
        lea ebp, [rdi - 1]
        cmp ebp, dword ptr [rcx + SURF_CT]
        jl 2f
        cmp ebp, dword ptr [rcx + SURF_CB]
        jge 2f
        sub ebp, dword ptr [rcx + SURF_OY]
        movsxd rdx, ebp
        imul rdx, r12
        sub rdx, r13
        lea rdx, [r14 + rdx*4]
2:
        mov r15d, ebx                           /* pixels left in this dash */
        mov ebp, r8d                            /* current color */
        movsxd r13, r10d                        /* x */
        movsxd r14, esi                         /* right */
.Ldf_h:
        cmp r13d, dword ptr [rcx + SURF_CL]
        jl .Ldf_hn
        cmp r13d, dword ptr [rcx + SURF_CR]
        jge .Ldf_hn
        test rax, rax
        jz 3f
        mov dword ptr [rax + r13*4], ebp
3:
        test rdx, rdx
        jz .Ldf_hn
        mov dword ptr [rdx + r13*4], ebp
.Ldf_hn:
        dec r15d
        jnz 4f
        mov r15d, ebx
        xor ebp, r9d
4:
        inc r13
        cmp r13, r14
        jl .Ldf_h
        /* the two columns */
        mov eax, r11d
        sub eax, dword ptr [rcx + SURF_OY]
        cdqe
        imul rax, r12
        movsxd r13, dword ptr [rcx + SURF_OX]
        sub rax, r13
        mov r14, qword ptr [rcx + SURF_PX]
        lea rax, [r14 + rax*4]                  /* pixel (0, top) */
        lea rdx, [r12*4]                        /* bytes per row */
        xor r13d, r13d                          /* left column inside the clip? */
        cmp r10d, dword ptr [rcx + SURF_CL]
        jl 5f
        cmp r10d, dword ptr [rcx + SURF_CR]
        jge 5f
        mov r13d, 1
5:
        movsxd r10, r10d
        lea r12d, [rsi - 1]
        xor r14d, r14d                          /* right column inside the clip? */
        cmp r12d, dword ptr [rcx + SURF_CL]
        jl 6f
        cmp r12d, dword ptr [rcx + SURF_CR]
        jge 6f
        mov r14d, 1
6:
        movsxd r12, r12d
        mov r15d, ebx
        mov ebp, r8d
.Ldf_v:
        cmp r11d, dword ptr [rcx + SURF_CT]
        jl .Ldf_vn
        cmp r11d, dword ptr [rcx + SURF_CB]
        jge .Ldf_vn
        test r13d, r13d
        jz 7f
        mov dword ptr [rax + r10*4], ebp
7:
        test r14d, r14d
        jz .Ldf_vn
        mov dword ptr [rax + r12*4], ebp
.Ldf_vn:
        dec r15d
        jnz 8f
        mov r15d, ebx
        xor ebp, r9d
8:
        add rax, rdx
        inc r11d
        cmp r11d, edi
        jl .Ldf_v
        pop rbp
        pop r15
        pop r14
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbx
.Ldf_ret0:
        ret
ENDF

/* ---- void d_mosaic(const Surf *dst, const Surf *src, RECT r, int b) -------------------------
 * Every b x b block of r becomes the average of its source pixels. The grid is
 * anchored at r's top-left corner. */

#define MO_FILL 0x20            /* RECT handed to d_fill */
#define MO_AL 0x30              /* area = r, clipped to both surfaces */
#define MO_AT 0x34
#define MO_AR 0x38
#define MO_AB 0x3C
#define MO_BX0 0x40
#define MO_CNT 0x44
#define MO_SL 0x48              /* AVX2: what the averages read = r, clipped to the source */
#define MO_ST 0x4C
#define MO_SR 0x50
#define MO_SB 0x54
#define MO_SRC 0x58             /* pixel (0, 0) of the source */
#define MO_DST 0x60             /* and of the destination */
#define MO_INV 0x68             /* 2^32 / (b * b), rounded up */
#define MO_FULL 0x70            /* b * b, the pixels of a whole block; 0 when b > 64 */

.macro MOS_ACC                  /* add the B, G and R bytes of xmm0 to xmm2, xmm3, xmm4 */
        movdqa xmm1, xmm0
        pand xmm1, xmmword ptr [rip + .Lk_b]
        psadbw xmm1, xmm5
        paddq xmm2, xmm1
        movdqa xmm1, xmm0
        pand xmm1, xmmword ptr [rip + .Lk_g]
        psadbw xmm1, xmm5
        paddq xmm3, xmm1
        pand xmm0, xmmword ptr [rip + .Lk_r]
        psadbw xmm0, xmm5
        paddq xmm4, xmm0
.endm

/* The same for the eight pixels of ymm0 (AVX2): the B, G, R, A sums are dwords in each
 * half of ymm4. ymm2 = .Lk_planes, ymm5 = bytes of 1, ymm3 = words of 1. */
.macro MOS_ACC8
        vpshufb ymm0, ymm0, ymm2
        vpmaddubsw ymm0, ymm0, ymm5             /* pairs of a channel */
        vpmaddwd ymm0, ymm0, ymm3               /* four of a channel */
        vpaddd ymm4, ymm4, ymm0
.endm

/* [rsp + slot] = where pixel (0, 0) of the surface s would lie, stride = its bytes per row */
.macro MOS_ORIGIN s, stride, slot
        movsxd \stride, dword ptr [\s + SURF_STRIDE]
        movsxd rax, dword ptr [\s + SURF_OY]
        imul rax, \stride
        movsxd rcx, dword ptr [\s + SURF_OX]
        add rax, rcx
        shl rax, 2
        neg rax
        add rax, qword ptr [\s + SURF_PX]
        mov qword ptr [rsp + \slot], rax
        shl \stride, 2
.endm

FUNC d_mosaic
        PUSH_NV8
        ALLOC 0x78
        ENDPROLOG
        mov r12, rcx                    /* dst */
        mov r13, rdx                    /* src */
        mov r14, r8                     /* &r */
        mov r15d, 2
        cmp r9d, 2
        cmovge r15d, r9d                /* block size, at least 2 */
        mov eax, dword ptr [r14 + RC_L]
        cmp eax, dword ptr [r12 + SURF_CL]
        cmovl eax, dword ptr [r12 + SURF_CL]
        cmp eax, dword ptr [r13 + SURF_CL]
        cmovl eax, dword ptr [r13 + SURF_CL]
        mov dword ptr [rsp + MO_AL], eax
        mov eax, dword ptr [r14 + RC_T]
        cmp eax, dword ptr [r12 + SURF_CT]
        cmovl eax, dword ptr [r12 + SURF_CT]
        cmp eax, dword ptr [r13 + SURF_CT]
        cmovl eax, dword ptr [r13 + SURF_CT]
        mov dword ptr [rsp + MO_AT], eax
        mov eax, dword ptr [r14 + RC_R]
        cmp eax, dword ptr [r12 + SURF_CR]
        cmovg eax, dword ptr [r12 + SURF_CR]
        cmp eax, dword ptr [r13 + SURF_CR]
        cmovg eax, dword ptr [r13 + SURF_CR]
        mov dword ptr [rsp + MO_AR], eax
        cmp eax, dword ptr [rsp + MO_AL]
        jle .Lmo_ret
        mov eax, dword ptr [r14 + RC_B]
        cmp eax, dword ptr [r12 + SURF_CB]
        cmovg eax, dword ptr [r12 + SURF_CB]
        cmp eax, dword ptr [r13 + SURF_CB]
        cmovg eax, dword ptr [r13 + SURF_CB]
        mov dword ptr [rsp + MO_AB], eax
        cmp eax, dword ptr [rsp + MO_AT]
        jle .Lmo_ret
        /* the first block that reaches into the area */
        mov eax, dword ptr [rsp + MO_AL]
        sub eax, dword ptr [r14 + RC_L]
        cdq
        idiv r15d
        imul eax, r15d
        add eax, dword ptr [r14 + RC_L]
        mov dword ptr [rsp + MO_BX0], eax
        mov eax, dword ptr [rsp + MO_AT]
        sub eax, dword ptr [r14 + RC_T]
        cdq
        idiv r15d
        imul eax, r15d
        add eax, dword ptr [r14 + RC_T]
        mov ebp, eax                    /* by */
        CPU_LEVEL
        cmp eax, 2
        je .Lma_begin
        pxor xmm5, xmm5
.Lmo_by:
        cmp ebp, dword ptr [rsp + MO_AB]
        jge .Lmo_ret
        mov ebx, dword ptr [rsp + MO_BX0]       /* bx */
.Lmo_bx:
        cmp ebx, dword ptr [rsp + MO_AR]
        jge .Lmo_by_next
        /* the block's source pixels: block, r and the source clip */
        mov esi, ebx
        cmp esi, dword ptr [r14 + RC_L]
        cmovl esi, dword ptr [r14 + RC_L]
        cmp esi, dword ptr [r13 + SURF_CL]
        cmovl esi, dword ptr [r13 + SURF_CL]
        mov edi, ebp
        cmp edi, dword ptr [r14 + RC_T]
        cmovl edi, dword ptr [r14 + RC_T]
        cmp edi, dword ptr [r13 + SURF_CT]
        cmovl edi, dword ptr [r13 + SURF_CT]
        lea r8d, [rbx + r15]
        cmp r8d, dword ptr [r14 + RC_R]
        cmovg r8d, dword ptr [r14 + RC_R]
        cmp r8d, dword ptr [r13 + SURF_CR]
        cmovg r8d, dword ptr [r13 + SURF_CR]
        lea r9d, [rbp + r15]
        cmp r9d, dword ptr [r14 + RC_B]
        cmovg r9d, dword ptr [r14 + RC_B]
        cmp r9d, dword ptr [r13 + SURF_CB]
        cmovg r9d, dword ptr [r13 + SURF_CB]
        cmp r8d, esi
        jle .Lmo_next
        cmp r9d, edi
        jle .Lmo_next
        sub r8d, esi                    /* width */
        sub r9d, edi                    /* height */
        mov eax, edi
        sub eax, dword ptr [r13 + SURF_OY]
        cdqe
        movsxd r11, dword ptr [r13 + SURF_STRIDE]
        imul rax, r11
        mov ecx, esi
        sub ecx, dword ptr [r13 + SURF_OX]
        movsxd rcx, ecx
        add rax, rcx
        mov r10, qword ptr [r13 + SURF_PX]
        lea r10, [r10 + rax*4]          /* first source pixel */
        shl r11, 2                      /* bytes per row */
        mov eax, r8d
        imul eax, r9d
        mov dword ptr [rsp + MO_CNT], eax
        pxor xmm2, xmm2                 /* blue, green, red sums */
        pxor xmm3, xmm3
        pxor xmm4, xmm4
.Lmo_row:
        mov rax, r10
        mov edx, r8d
        cmp edx, 4
        jb .Lmo_t
.Lmo_4:
        movdqu xmm0, xmmword ptr [rax]
        MOS_ACC
        add rax, 16
        sub edx, 4
        cmp edx, 4
        jae .Lmo_4
.Lmo_t:
        test edx, edx
        jz .Lmo_rn
.Lmo_1:
        movd xmm0, dword ptr [rax]
        MOS_ACC
        add rax, 4
        dec edx
        jnz .Lmo_1
.Lmo_rn:
        add r10, r11
        dec r9d
        jnz .Lmo_row
        pshufd xmm0, xmm2, 0xEE
        paddq xmm2, xmm0
        movd esi, xmm2                  /* blue */
        pshufd xmm0, xmm3, 0xEE
        paddq xmm3, xmm0
        movd edi, xmm3                  /* green */
        pshufd xmm0, xmm4, 0xEE
        paddq xmm4, xmm0
        movd r8d, xmm4                  /* red */
        mov ecx, dword ptr [rsp + MO_CNT]
        mov r9d, ecx
        shr r9d, 1                      /* round to nearest */
        lea eax, [r8 + r9]
        xor edx, edx
        div ecx
        shl eax, 16
        mov r8d, eax
        lea eax, [rdi + r9]
        xor edx, edx
        div ecx
        shl eax, 8
        or r8d, eax
        lea eax, [rsi + r9]
        xor edx, edx
        div ecx
        or r8d, eax                     /* the average color */
        /* fill the block's part of the area */
        mov eax, ebx
        cmp eax, dword ptr [rsp + MO_AL]
        cmovl eax, dword ptr [rsp + MO_AL]
        mov dword ptr [rsp + MO_FILL + RC_L], eax
        mov eax, ebp
        cmp eax, dword ptr [rsp + MO_AT]
        cmovl eax, dword ptr [rsp + MO_AT]
        mov dword ptr [rsp + MO_FILL + RC_T], eax
        lea eax, [rbx + r15]
        cmp eax, dword ptr [rsp + MO_AR]
        cmovg eax, dword ptr [rsp + MO_AR]
        mov dword ptr [rsp + MO_FILL + RC_R], eax
        lea eax, [rbp + r15]
        cmp eax, dword ptr [rsp + MO_AB]
        cmovg eax, dword ptr [rsp + MO_AB]
        mov dword ptr [rsp + MO_FILL + RC_B], eax
        mov rcx, r12
        lea rdx, [rsp + MO_FILL]
        call d_fill
        pxor xmm5, xmm5
.Lmo_next:
        add ebx, r15d
        jmp .Lmo_bx
.Lmo_by_next:
        add ebp, r15d
        jmp .Lmo_by

        /* ---- AVX2: eight source pixels per step ----
         * The same blocks in the same order as above, the fill inline. ebx = bx, ebp = by,
         * r15d = b, r8 / r9 = bytes per row of the source / the destination; for a row of
         * blocks rsi / rdi = pixel (0, first row) to read / to fill, r10d / r11d = rows. */
.Lma_begin:
        mov eax, dword ptr [r14 + RC_L]
        cmp eax, dword ptr [r13 + SURF_CL]
        cmovl eax, dword ptr [r13 + SURF_CL]
        mov dword ptr [rsp + MO_SL], eax
        mov eax, dword ptr [r14 + RC_T]
        cmp eax, dword ptr [r13 + SURF_CT]
        cmovl eax, dword ptr [r13 + SURF_CT]
        mov dword ptr [rsp + MO_ST], eax
        mov eax, dword ptr [r14 + RC_R]
        cmp eax, dword ptr [r13 + SURF_CR]
        cmovg eax, dword ptr [r13 + SURF_CR]
        mov dword ptr [rsp + MO_SR], eax
        mov eax, dword ptr [r14 + RC_B]
        cmp eax, dword ptr [r13 + SURF_CB]
        cmovg eax, dword ptr [r13 + SURF_CB]
        mov dword ptr [rsp + MO_SB], eax
        MOS_ORIGIN r13, r8, MO_SRC
        MOS_ORIGIN r12, r9, MO_DST
        /* x / (b * b) = (x * inv) >> 32 for every x a whole block can sum up to, while b <= 64 */
        mov ecx, r15d
        imul ecx, r15d
        xor eax, eax
        cmp r15d, 64
        ja 1f
        mov eax, 0xFFFFFFFF
        xor edx, edx
        div ecx
        inc eax
        mov qword ptr [rsp + MO_INV], rax
        mov eax, ecx
1:      mov dword ptr [rsp + MO_FULL], eax
        vbroadcasti128 ymm2, xmmword ptr [rip + .Lk_planes]
        vpcmpeqd ymm3, ymm3, ymm3
        vpabsb ymm5, ymm3                       /* bytes of 1 */
        vpsrlw ymm3, ymm3, 15                   /* words of 1 */
.Lma_by:
        cmp ebp, dword ptr [rsp + MO_AB]
        jge .Lma_done
        mov eax, ebp
        cmp eax, dword ptr [rsp + MO_ST]
        cmovl eax, dword ptr [rsp + MO_ST]
        lea r10d, [rbp + r15]
        cmp r10d, dword ptr [rsp + MO_SB]
        cmovg r10d, dword ptr [rsp + MO_SB]
        sub r10d, eax                           /* source rows */
        jle .Lma_by_next
        cdqe
        imul rax, r8
        add rax, qword ptr [rsp + MO_SRC]
        mov rsi, rax
        mov eax, ebp
        cmp eax, dword ptr [rsp + MO_AT]
        cmovl eax, dword ptr [rsp + MO_AT]
        lea r11d, [rbp + r15]
        cmp r11d, dword ptr [rsp + MO_AB]
        cmovg r11d, dword ptr [rsp + MO_AB]
        sub r11d, eax                           /* rows to fill */
        jle .Lma_by_next
        cdqe
        imul rax, r9
        add rax, qword ptr [rsp + MO_DST]
        mov rdi, rax
        mov ebx, dword ptr [rsp + MO_BX0]       /* bx */
.Lma_bx:
        cmp ebx, dword ptr [rsp + MO_AR]
        jge .Lma_by_next
        mov eax, ebx
        cmp eax, dword ptr [rsp + MO_SL]
        cmovl eax, dword ptr [rsp + MO_SL]
        lea r12d, [rbx + r15]
        cmp r12d, dword ptr [rsp + MO_SR]
        cmovg r12d, dword ptr [rsp + MO_SR]
        sub r12d, eax                           /* source width */
        jle .Lma_next
        cdqe
        lea r13, [rsi + rax*4]                  /* first source pixel */
        lea eax, [r12 - 1]
        mov r14d, eax
        shr r14d, 3
        shl r14, 5                              /* bytes of a row before its last vector */
        add r13, r14
        neg r14
        and eax, 7
        inc eax
        vmovd xmm1, eax
        vpbroadcastd ymm1, xmm1
        vpcmpgtd ymm1, ymm1, ymmword ptr [rip + .Lv_iota]       /* the lanes of that vector */
        vpxor xmm4, xmm4, xmm4
        mov ecx, r10d
        test r14, r14
        jz .Lma_row1
.Lma_row:
        mov rdx, r14
1:      vmovdqu ymm0, ymmword ptr [r13 + rdx]
        MOS_ACC8
        add rdx, 32
        jnz 1b
        vpmaskmovd ymm0, ymm1, ymmword ptr [r13]
        MOS_ACC8
        add r13, r8
        dec ecx
        jnz .Lma_row
        jmp .Lma_avg
.Lma_row1:                                      /* up to eight pixels wide: that vector alone */
        vpmaskmovd ymm0, ymm1, ymmword ptr [r13]
        MOS_ACC8
        add r13, r8
        dec ecx
        jnz .Lma_row1
.Lma_avg:
        vextracti128 xmm0, ymm4, 1
        vpaddd xmm0, xmm0, xmm4
        vmovd r13d, xmm0                        /* blue */
        vpextrd r14d, xmm0, 1                   /* green */
        vpextrd eax, xmm0, 2                    /* red */
        mov ecx, r12d
        imul ecx, r10d                          /* pixels */
        mov edx, ecx
        shr edx, 1                              /* round to nearest */
        add r13d, edx
        add r14d, edx
        add eax, edx
        cmp ecx, dword ptr [rsp + MO_FULL]
        jne 2f
        mov rdx, qword ptr [rsp + MO_INV]       /* a whole block: by the reciprocal */
        imul rax, rdx
        imul r14, rdx
        imul r13, rdx
        shr rax, 32
        shr r14, 32
        shr r13, 32
        shl eax, 16
        shl r14d, 8
        or eax, r14d
        or eax, r13d
        jmp 3f
2:      xor edx, edx
        div ecx
        shl eax, 16
        mov r12d, eax
        mov eax, r14d
        xor edx, edx
        div ecx
        shl eax, 8
        or r12d, eax
        mov eax, r13d
        xor edx, edx
        div ecx
        or eax, r12d
3:      or eax, 0xFF000000                      /* the average color */
        vmovd xmm0, eax
        vpbroadcastd ymm0, xmm0
        /* fill the block's part of the area */
        mov edx, ebx
        cmp edx, dword ptr [rsp + MO_AL]
        cmovl edx, dword ptr [rsp + MO_AL]
        lea r12d, [rbx + r15]
        cmp r12d, dword ptr [rsp + MO_AR]
        cmovg r12d, dword ptr [rsp + MO_AR]
        sub r12d, edx                           /* width */
        jle .Lma_next
        movsxd rdx, edx
        lea r13, [rdi + rdx*4]
        mov ecx, r11d
        cmp r12d, 8
        jb .Lma_fill4
        /* r14 = where a row's last, possibly overlapping, store goes */
        lea r14, [r12*4 - 32]
.Lma_fill8:
        xor edx, edx
        jmp 5f
4:      vmovdqu ymmword ptr [r13 + rdx], ymm0
        add rdx, 32
5:      cmp rdx, r14
        jb 4b
        vmovdqu ymmword ptr [r13 + r14], ymm0
        add r13, r9
        dec ecx
        jnz .Lma_fill8
        jmp .Lma_next
.Lma_fill4:
        cmp r12d, 4
        jb .Lma_fill1
6:      vmovdqu xmmword ptr [r13], xmm0         /* 4 to 7 pixels: two stores that may overlap */
        vmovdqu xmmword ptr [r13 + r12*4 - 16], xmm0
        add r13, r9
        dec ecx
        jnz 6b
        jmp .Lma_next
.Lma_fill1:                                     /* 1 to 3 pixels */
        mov rdx, r13
        mov r14d, r12d
7:      mov dword ptr [rdx], eax
        add rdx, 4
        dec r14d
        jnz 7b
        add r13, r9
        dec ecx
        jnz .Lma_fill1
.Lma_next:
        add ebx, r15d
        jmp .Lma_bx
.Lma_by_next:
        add ebp, r15d
        jmp .Lma_by
.Lma_done:
        vzeroupper
.Lmo_ret:
        add rsp, 0x78
        POP_NV8
        ret
ENDF

/* ---- void d_spot(const Surf *s, const RECT *h, int n) ---------------------------------
 * Everything inside the clip is dimmed like d_dim_row, except the n rectangles at h.
 * Row by row: the run from x to the nearest rectangle's left edge ahead is dimmed, a
 * rectangle that holds x is skipped. */

FUNC d_spot
        PUSH_NV8
        ALLOC 0x28
        ENDPROLOG
        mov rbx, rcx                    /* s */
        mov rsi, rdx                    /* h */
        mov edi, r8d                    /* n */
        mov r12d, dword ptr [rbx + SURF_CT]     /* y */
        mov r15d, dword ptr [rbx + SURF_CR]
        cmp r15d, dword ptr [rbx + SURF_CL]
        jle .Lsp_ret
        mov eax, r12d                   /* r13 = the pixel at (0, y), as if the row began at x = 0 */
        sub eax, dword ptr [rbx + SURF_OY]
        cdqe
        movsxd rbp, dword ptr [rbx + SURF_STRIDE]
        imul rax, rbp
        movsxd rcx, dword ptr [rbx + SURF_OX]
        sub rax, rcx
        mov r13, qword ptr [rbx + SURF_PX]
        lea r13, [r13 + rax*4]
        shl rbp, 2                      /* bytes per row */
.Lsp_row:
        cmp r12d, dword ptr [rbx + SURF_CB]
        jge .Lsp_ret
        mov r14d, dword ptr [rbx + SURF_CL]     /* x */
.Lsp_run:                               /* r8d = where the run from x ends */
        mov r8d, r15d
        mov rdx, rsi
        mov ecx, edi
.Lsp_hole:
        dec ecx
        js .Lsp_dim
        cmp r12d, dword ptr [rdx + RC_T]
        jl .Lsp_next
        cmp r12d, dword ptr [rdx + RC_B]
        jge .Lsp_next
        mov eax, dword ptr [rdx + RC_L]
        cmp r14d, eax
        jl .Lsp_ahead
        cmp r14d, dword ptr [rdx + RC_R]
        jge .Lsp_next
        mov r14d, dword ptr [rdx + RC_R]        /* x is in this one: on from its right edge */
        cmp r14d, r15d
        jl .Lsp_run
        jmp .Lsp_row_next
.Lsp_ahead:
        cmp eax, r8d
        cmovl r8d, eax
.Lsp_next:
        add rdx, RC_SIZE
        jmp .Lsp_hole
.Lsp_dim:
        movsxd rax, r14d
        lea rcx, [r13 + rax*4]
        mov rdx, rcx
        mov r14d, r8d                   /* x = the run's end */
        sub r8d, eax
        call d_dim_row
        cmp r14d, r15d
        jl .Lsp_run
.Lsp_row_next:
        add r13, rbp
        inc r12d
        jmp .Lsp_row
.Lsp_ret:
        add rsp, 0x28
        POP_NV8
        ret
ENDF

/* ---- void d_lens(const Surf *dst, const Surf *src, RECT r, int z) -------------------------
 * r shows its own middle z times larger: the pixel at (x, y) of r becomes src's pixel
 * at (sl + (x - r.left) / z, st + (y - r.top) / z), where (sl, st) is the corner of the
 * middle part, (w + z - 1) / z by (h + z - 1) / z pixels, centered in r. Pixels whose
 * source is outside src's clip stay as they are. r is left as it is. src may be dst
 * (the canvas). Each source row is copied, z times wider, into the coverage mask, which
 * is left zeroed. */

#define LN_XA 0x20              /* the part of r that is drawn */
#define LN_XB 0x24
#define LN_YA 0x28
#define LN_YB 0x2C
#define LN_SL 0x30
#define LN_ST 0x34
#define LN_JA 0x38              /* the first source column, counted from sl */
#define LN_N 0x3C               /* source pixels per row */
#define LN_OFF 0x40             /* where xa is in the copied row (bytes) */
#define LN_ROWB 0x44            /* bytes per destination row */
#define LN_TMP 0x48             /* the copied row */
#define LN_END 0x50             /* the source row index the pass ends before */
#define LN_KA 0x54              /* the first source row index */
#define LN_STEP 0x58

/* One axis: \lo, \hi = r's edges, \clo, \chi = the clip edges' offsets, \s, \a, \b =
 * where the middle part's start and the drawn range go. Jumps to .Lln_ret when
 * nothing is drawn. Clobbers rax, rcx, rdx, r8, r9, rbx. */
.macro LN_AXIS lo, hi, clo, chi, s, a, b
        mov ebx, dword ptr [r14 + \hi]
        sub ebx, dword ptr [r14 + \lo]  /* the size */
        jle .Lln_ret
        lea eax, [rbx + r15 - 1]
        cdq
        idiv r15d
        mov ecx, eax                    /* the middle part's size */
        mov eax, ebx
        sub eax, ecx
        shr eax, 1
        add eax, dword ptr [r14 + \lo]
        mov dword ptr [rsp + \s], eax
        mov r8d, dword ptr [r14 + \lo]
        cmp r8d, dword ptr [r12 + \clo]
        cmovl r8d, dword ptr [r12 + \clo]
        mov r9d, dword ptr [r14 + \hi]
        cmp r9d, dword ptr [r12 + \chi]
        cmovg r9d, dword ptr [r12 + \chi]
        mov edx, dword ptr [r13 + \clo] /* the source clip cuts the middle part: */
        sub edx, eax                    /* the first source pixel inside it */
        jle 1f
        cmp edx, ecx
        jge .Lln_ret
        imul edx, r15d
        add edx, dword ptr [r14 + \lo]
        cmp r8d, edx
        cmovl r8d, edx
1:      mov edx, dword ptr [r13 + \chi]
        sub edx, eax                    /* the source pixels before its end */
        jle .Lln_ret
        cmp edx, ecx
        jge 2f
        imul edx, r15d
        add edx, dword ptr [r14 + \lo]
        cmp r9d, edx
        cmovg r9d, edx
2:      cmp r9d, r8d
        jle .Lln_ret
        mov dword ptr [rsp + \a], r8d
        mov dword ptr [rsp + \b], r9d
.endm

FUNC d_lens
        PUSH_NV8
        ALLOC 0x68
        ENDPROLOG
        mov r12, rcx                    /* dst */
        mov r13, rdx                    /* src */
        mov r14, r8                     /* &r */
        mov r15d, r9d                   /* z */
        cmp r15d, 2
        jl .Lln_ret
        LN_AXIS RC_L, RC_R, SURF_CL, SURF_CR, LN_SL, LN_XA, LN_XB
        LN_AXIS RC_T, RC_B, SURF_CT, SURF_CB, LN_ST, LN_YA, LN_YB
        /* the source columns ja..jb, and where xa is among their copies */
        mov eax, dword ptr [rsp + LN_XA]
        sub eax, dword ptr [r14 + RC_L]
        cdq
        idiv r15d
        mov dword ptr [rsp + LN_JA], eax
        shl edx, 2
        mov dword ptr [rsp + LN_OFF], edx
        mov ecx, eax
        mov eax, dword ptr [rsp + LN_XB]
        dec eax
        sub eax, dword ptr [r14 + RC_L]
        cdq
        idiv r15d
        sub eax, ecx
        inc eax
        mov dword ptr [rsp + LN_N], eax
        imul eax, r15d
        shl eax, 2
        movsxd rcx, eax
        mov eax, dword ptr [rsp + LN_XB]
        sub eax, dword ptr [rsp + LN_XA]
        shl eax, 2
        mov dword ptr [rsp + LN_ROWB], eax
        call draw_mask_get
        test rax, rax
        jz .Lln_ret
        mov qword ptr [rsp + LN_TMP], rax
        /* source rows ka..kb (ebp counts them). Source row kc lies among the z rows it
         * fills; a later one lies above the rows it fills, an earlier one below them.
         * So kb..kc + 1 are done first, last to first, then ka..kc: a row that is a
         * source is always read before it is written. */
        mov eax, dword ptr [rsp + LN_YA]
        sub eax, dword ptr [r14 + RC_T]
        cdq
        idiv r15d
        mov dword ptr [rsp + LN_KA], eax
        mov eax, dword ptr [rsp + LN_YB]
        dec eax
        sub eax, dword ptr [r14 + RC_T]
        cdq
        idiv r15d
        mov ebp, eax                    /* kb */
        mov eax, dword ptr [rsp + LN_ST]
        sub eax, dword ptr [r14 + RC_T]
        cdq
        lea ecx, [r15 - 1]
        idiv ecx                        /* kc */
        mov ecx, dword ptr [rsp + LN_KA]
        dec ecx
        cmp eax, ecx
        cmovl eax, ecx
        cmp eax, ebp
        cmovg eax, ebp                  /* kept within ka - 1 .. kb */
        mov dword ptr [rsp + LN_END], eax
        mov dword ptr [rsp + LN_STEP], -1
.Lln_group:
        cmp ebp, dword ptr [rsp + LN_END]
        je .Lln_turn
        /* the source row, z times wider, into the copy */
        mov eax, dword ptr [rsp + LN_ST]
        add eax, ebp
        sub eax, dword ptr [r13 + SURF_OY]
        cdqe
        movsxd rcx, dword ptr [r13 + SURF_STRIDE]
        imul rax, rcx
        mov ecx, dword ptr [rsp + LN_SL]
        add ecx, dword ptr [rsp + LN_JA]
        sub ecx, dword ptr [r13 + SURF_OX]
        movsxd rcx, ecx
        add rax, rcx
        mov rsi, qword ptr [r13 + SURF_PX]
        lea rsi, [rsi + rax*4]
        mov rdi, qword ptr [rsp + LN_TMP]
        mov ecx, dword ptr [rsp + LN_N]
        cmp r15d, 2
        je .Lln_x2
        cmp r15d, 3
        je .Lln_x3
        cmp r15d, 4
        jne .Lln_x1
.Lln_x4:
        cmp ecx, 4
        jb .Lln_x1
        movdqu xmm0, xmmword ptr [rsi]
        pshufd xmm1, xmm0, 0x00
        pshufd xmm2, xmm0, 0x55
        pshufd xmm3, xmm0, 0xAA
        pshufd xmm0, xmm0, 0xFF
        movdqu xmmword ptr [rdi], xmm1
        movdqu xmmword ptr [rdi + 16], xmm2
        movdqu xmmword ptr [rdi + 32], xmm3
        movdqu xmmword ptr [rdi + 48], xmm0
        add rsi, 16
        add rdi, 64
        sub ecx, 4
        jmp .Lln_x4
.Lln_x3:
        cmp ecx, 4
        jb .Lln_x1
        movdqu xmm0, xmmword ptr [rsi]
        pshufd xmm1, xmm0, 0x40         /* a a a b */
        pshufd xmm2, xmm0, 0xA5         /* b b c c */
        pshufd xmm0, xmm0, 0xFE         /* c d d d */
        movdqu xmmword ptr [rdi], xmm1
        movdqu xmmword ptr [rdi + 16], xmm2
        movdqu xmmword ptr [rdi + 32], xmm0
        add rsi, 16
        add rdi, 48
        sub ecx, 4
        jmp .Lln_x3
.Lln_x2:
        cmp ecx, 4
        jb .Lln_x1
        movdqu xmm0, xmmword ptr [rsi]
        movdqa xmm1, xmm0
        punpckldq xmm0, xmm0            /* a a b b */
        punpckhdq xmm1, xmm1            /* c c d d */
        movdqu xmmword ptr [rdi], xmm0
        movdqu xmmword ptr [rdi + 16], xmm1
        add rsi, 16
        add rdi, 32
        sub ecx, 4
        jmp .Lln_x2
.Lln_x1:                                /* the last pixels, and any other z: one at a time */
        test ecx, ecx
        jz .Lln_rows
1:      mov eax, dword ptr [rsi]
        add rsi, 4
        mov edx, r15d
2:      mov dword ptr [rdi], eax
        add rdi, 4
        dec edx
        jnz 2b
        dec ecx
        jnz 1b
.Lln_rows:                              /* into the rows it fills, as far as they are drawn */
        mov eax, ebp
        imul eax, r15d
        add eax, dword ptr [r14 + RC_T]
        lea ebx, [rax + r15]
        cmp eax, dword ptr [rsp + LN_YA]
        cmovl eax, dword ptr [rsp + LN_YA]
        cmp ebx, dword ptr [rsp + LN_YB]
        cmovg ebx, dword ptr [rsp + LN_YB]
        sub ebx, eax                    /* rows */
        sub eax, dword ptr [r12 + SURF_OY]
        cdqe
        movsxd rdx, dword ptr [r12 + SURF_STRIDE]
        imul rax, rdx
        mov ecx, dword ptr [rsp + LN_XA]
        sub ecx, dword ptr [r12 + SURF_OX]
        movsxd rcx, ecx
        add rax, rcx
        mov r8, qword ptr [r12 + SURF_PX]
        lea r8, [r8 + rax*4]
        shl rdx, 2
        mov r9d, dword ptr [rsp + LN_OFF]
        add r9, qword ptr [rsp + LN_TMP]
        mov r10d, dword ptr [rsp + LN_ROWB]
3:      mov rdi, r8
        mov rsi, r9
        mov ecx, r10d
        rep movsb
        add r8, rdx
        dec ebx
        jnz 3b
        add ebp, dword ptr [rsp + LN_STEP]
        jmp .Lln_group
.Lln_turn:                              /* kb..kc + 1 are done: now ka..kc; after those, the end */
        cmp dword ptr [rsp + LN_STEP], 1
        je .Lln_clear
        mov dword ptr [rsp + LN_STEP], 1
        inc dword ptr [rsp + LN_END]    /* kc + 1 */
        mov ebp, dword ptr [rsp + LN_KA]
        jmp .Lln_group
.Lln_clear:
        mov rdi, qword ptr [rsp + LN_TMP]
        mov ecx, dword ptr [rsp + LN_N]
        imul ecx, r15d
        shl ecx, 2
        xor eax, eax
        rep stosb
.Lln_ret:
        add rsp, 0x68
        POP_NV8
        ret
ENDF

/* ---- coverage mask ------------------------------------------------------------------------ */

FUNC draw_release
        ALLOC 0x28
        ENDPROLOG
        mov rcx, qword ptr [rip + g_mask]
        call mem_free
        xor eax, eax
        mov qword ptr [rip + g_mask], rax
        mov qword ptr [rip + g_mask_cap], rax
        add rsp, 0x28
        ret
ENDF

/* rax = zeroed buffer of rcx bytes (plus 64 spare, so steps of up to 64 bytes may
 * run past the end), or NULL. The buffer is reused between calls: whoever writes
 * into it leaves it zeroed. */
FUNC draw_mask_get
        PUSHREG rsi
        ALLOC 0x20
        ENDPROLOG
        lea rsi, [rcx + 64]
        mov rax, qword ptr [rip + g_mask]
        cmp rsi, qword ptr [rip + g_mask_cap]
        jbe 1f
        mov rcx, rax
        call mem_free
        mov rcx, rsi
        call mem_alloc                  /* returns zeroed memory */
        mov qword ptr [rip + g_mask], rax
        xor ecx, ecx
        test rax, rax
        cmovnz rcx, rsi
        mov qword ptr [rip + g_mask_cap], rcx
1:      add rsp, 0x20
        pop rsi
        ret
ENDF
