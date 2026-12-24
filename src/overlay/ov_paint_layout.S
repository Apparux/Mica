/* ov_paint_layout.S: scale table, CPU feature probe, RECT/number helpers,
 * text-width cache, toolbar/HUD layout, hit testing (tb_hit, place_label),
 * and visual state computation (compute_visual). */
#include "core/asm.inc"
#include "overlay/ov_layout.inc"
#include "core/lang.inc"
#include "overlay/ov_paint_internal.inc"

/* ---- constant data ------------------------------------------------------------------ */

        .section .rdata$ov_paint_layout,"dr"
        .balign 4
.Lf_1_5:        .long 0x3FC00000                /* 1.5f */
.Lf_8:          .long 0x41000000                /* 8.0f */
        .balign 2
/* L"" */
.Lw_empty: .short 0x0000
/* by tool: the runs of its property bar (a mosaic has no color, a spotlight neither
 * size nor color; the magnifier's sizes are its factors) */
.Lpb_of: .byte 0, PB_SIZES | PB_COLORS | PB_FILL, PB_SIZES | PB_COLORS | PB_FILL, PB_SIZES | PB_COLORS | PB_STROKE, PB_SIZES | PB_COLORS | PB_ARROW | PB_STROKE
         .byte PB_SIZES | PB_COLORS, PB_SIZES | PB_COLORS | PB_FILL, PB_SIZES | PB_MOSAIC, PB_SIZES | PB_COLORS, PB_SIZES | PB_COLORS | PB_FILL
         .byte PB_SPOT, PB_SIZES | PB_COLORS, PB_SPOT | PB_COLORS
        .if . - .Lpb_of != T_HIGHLIGHT + 1
        .error "one entry per tool"
        .endif

/* ---- state of this part -------------------------------------------------------------- */

        .section .data$ov_paint,"dw"
        .balign 4
/* O.s (its bits) the scale table holds; never a real scale at first. The table also holds
 * the tool bar's width, so ov_toolbar_begin invalidates it when taking the layout for a capture. */
        .globl ovp_scale_key
ovp_scale_key:  .long 0xFFFFFFFF

        .section .bss$ov_paint_layout,"bw"
        .balign 16
        .globl ovp_st
ovp_st:         .space ST_BYTES
/* measured text widths: valid for one font (handle, scale), measuring DC and language */
        .balign 8
.Ltx_tr:        .space 8                /* g_tr when they were measured */
.Ltx_font:      .space 8
.Ltx_mdc:       .space 8
.Ltx_fs:        .space 4
.Ltx_tbgen:     .space 4
.Ltx_fgen:      .space 4
.Llab_ok:       .space 4                /* the label's width below is valid */
.Llab_w:        .space 4                /* for this bright size */
.Llab_h:        .space 4
.Llab_cx:       .space 4
.Lmag_hint_ok:  .space 4                /* .Lmag_hint_cx is valid for the current font/language */
.Lmag_hint_cx:  .space 4                /* max measured width of MAG_HINT_COPY and MAG_HINT_FMT */
.Ltip_cx:       .space 4 * 64           /* by tooltip id; the magnifier's sizes at their ids + 3 */
.Ltip_ok:       .space 64

/* ---- scale table ------------------------------------------------------------------------ */

.macro SVAL v, dst                      /* dst = S(v) = MAXI(1, lroundf(v * O.s)); xmm1 = O.s */
        mov eax, \v
        xorps xmm0, xmm0
        cvtsi2ss xmm0, eax
        mulss xmm0, xmm1
        LROUNDF eax, xmm0, xmm2
        mov edx, 1
        cmp eax, edx
        cmovl eax, edx
        mov dword ptr [rip + ovp_st + \dst], eax
.endm

/* Fills the table for the current O.s. Keeps every register but rax and flags. */
FUNC ovp_scale_tab
        PUSHREG rcx
        PUSHREG rdx
        PUSHREG r8
        ALLOC 48
        ENDPROLOG
        movdqu xmmword ptr [rsp], xmm0
        movdqu xmmword ptr [rsp + 16], xmm1
        movdqu xmmword ptr [rsp + 32], xmm2
        movss xmm1, dword ptr Ov(OV_S)
        SVAL 1, ST_S1
        SVAL 2, ST_S2
        SVAL 3, ST_S3
        SVAL 4, ST_S4
        SVAL 5, ST_S5
        SVAL 6, ST_S6
        SVAL 7, ST_S7
        SVAL 8, ST_S8
        SVAL 9, ST_S9
        SVAL 10, ST_S10
        SVAL 11, ST_S11
        SVAL 12, ST_S12
        SVAL 14, ST_S14
        SVAL 15, ST_S15
        SVAL 16, ST_S16
        SVAL 18, ST_S18
        SVAL 20, ST_S20
        SVAL 22, ST_S22
        SVAL 24, ST_S24
        SVAL 28, ST_S28
        SVAL 30, ST_S30
        SVAL 32, ST_S32
        SVAL 40, ST_S40
        SVAL 46, ST_S46
        SVAL 56, ST_S56
        movss xmm0, dword ptr [rip + .Lf_1_5]   /* border_t(): MAXI(1, lroundf(1.5f * O.s)) */
        mulss xmm0, xmm1
        LROUNDF eax, xmm0, xmm2
        mov edx, 1
        cmp eax, edx
        cmovl eax, edx
        mov dword ptr [rip + ovp_st + ST_BORDER], eax
        mov edx, dword ptr [rip + ovp_st + ST_S12]        /* handle_sz(): S(12) */
        mov dword ptr [rip + ovp_st + ST_HS], edx
        lea eax, [rax + rdx + 3]                /* ring_w() */
        mov dword ptr [rip + ovp_st + ST_RING], eax
        mov eax, dword ptr [rip + ovp_st + ST_S5]         /* mag_cell(): MAXI(3, S(5)) */
        mov edx, 3
        cmp eax, edx
        cmovl eax, edx
        mov dword ptr [rip + ovp_st + ST_CELL], eax
        mov ecx, dword ptr [rip + ovp_st + ST_S9]         /* mag card: 2*pad + grid + 2 + gap(S8) + 2*S(18) */
        lea ecx, [rcx*2 + 2]
        imul edx, eax, MAG_COLS
        add edx, ecx
        mov dword ptr [rip + ovp_st + ST_MAG_W], edx
        imul edx, eax, MAG_ROWS
        add edx, ecx
        add edx, dword ptr [rip + ovp_st + ST_S8]
        mov ecx, dword ptr [rip + ovp_st + ST_S18]
        lea edx, [rdx + rcx*2]
        mov dword ptr [rip + ovp_st + ST_MAG_H], edx
        /* bars: buttons (S(32), B_OK = S(46)) and separators (S(9)) of the toolbar's order */
        xor ecx, ecx                            /* x sum of buttons & separators */
        xor edx, edx
        lea r8, [rip + tb_order]
1:      cmp edx, dword ptr [rip + tb_count]
        jae 1f
        mov eax, dword ptr [r8 + rdx*4]
        inc edx
        test eax, eax
        jns 2f
        add ecx, dword ptr [rip + ovp_st + ST_S9]
        jmp 1b
2:      cmp eax, B_OK
        jne 3f
        add ecx, dword ptr [rip + ovp_st + ST_S46]
        jmp 1b
3:      add ecx, dword ptr [rip + ovp_st + ST_S32]
        jmp 1b
1:      mov eax, dword ptr [rip + ovp_st + ST_S7]
        lea edx, [rcx + rax*2]                  /* tw = 2 * pad_x + items */
        mov dword ptr [rip + ovp_st + ST_TW], edx
        mov eax, dword ptr [rip + ovp_st + ST_S5]
        mov ecx, dword ptr [rip + ovp_st + ST_S30]
        lea edx, [rcx + rax*2]                  /* th = 2 * pad_y(5) + btn_h(30) */
        mov dword ptr [rip + ovp_st + ST_TH], edx
        mov eax, dword ptr [rip + ovp_st + ST_S4]
        mov ecx, dword ptr [rip + ovp_st + ST_S28]
        lea edx, [rcx + rax*2]                  /* ph = 2 * pad_y(4) + btn_h(28) */
        mov dword ptr [rip + ovp_st + ST_PH], edx
        /* pw: 2 * pad_x, the runs' buttons and a S(9) separator between two runs */
        lea r8, [rip + ovp_st + ST_PW]
        mov edx, 1
2:      mov eax, dword ptr [rip + ovp_st + ST_S7]
        add eax, eax
        sub eax, dword ptr [rip + ovp_st + ST_S9]
        test edx, PB_SIZES
        jz 3f
        add eax, dword ptr [rip + ovp_st + ST_S46]        /* compact size pill */
        add eax, dword ptr [rip + ovp_st + ST_S9]
3:      test edx, PB_COLORS
        jz 4f
        mov ecx, dword ptr [rip + ovp_st + ST_S28]
        add eax, ecx                            /* screen sampler (swatches + custom added dynamically) */
        add eax, dword ptr [rip + ovp_st + ST_S9]
4:      mov ecx, dword ptr [rip + ovp_st + ST_S28]
        test edx, PB_ORDER
        jz 5f
        lea eax, [rax + rcx*2]
        add eax, dword ptr [rip + ovp_st + ST_S9]
5:      test edx, PB_FILL
        jz 6f
        lea eax, [rax + rcx*2]
        add eax, ecx
        add eax, dword ptr [rip + ovp_st + ST_S9]
6:      test edx, PB_SPOT | PB_MOSAIC | PB_ARROW
        jz 7f
        lea eax, [rax + rcx*2]
        add eax, dword ptr [rip + ovp_st + ST_S9]
        test edx, PB_MOSAIC
        jz 61f
        add eax, ecx
61:     test edx, PB_ARROW
        jz 7f
        add eax, dword ptr [rip + ovp_st + ST_S40]
7:      test edx, PB_STROKE
        jz 8f
        add eax, ecx
        add eax, dword ptr [rip + ovp_st + ST_S9]
8:      mov dword ptr [r8 + rdx*4], eax
        inc edx
        cmp edx, PB_STROKE * 2
        jb 2b
        mov eax, dword ptr Ov(OV_S)
        mov dword ptr [rip + ovp_scale_key], eax
        movdqu xmm0, xmmword ptr [rsp]
        movdqu xmm1, xmmword ptr [rsp + 16]
        movdqu xmm2, xmmword ptr [rsp + 32]
        add rsp, 48
        pop r8
        pop rdx
        pop rcx
        ret
ENDF

/* draw_cpu = 1 (SSE2) or 2 (AVX2 usable), as draw.S probes it. Keeps every register. */
FUNC ovp_cpu
        PUSHREG rax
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
        pop rax
        ret
ENDF

/* ---- RECT helpers (leaf; never write their inputs) ------------------------------------- */

/* [rcx] = rect_isect([rdx], [r8]). Keeps rcx, r8; clobbers rax, rdx, r9-r11. */
FUNC ovp_isect
        ENDPROLOG
        mov eax, dword ptr [rdx + RC_L]
        mov r9d, dword ptr [rdx + RC_T]
        mov r10d, dword ptr [rdx + RC_R]
        mov r11d, dword ptr [rdx + RC_B]
        mov edx, dword ptr [r8 + RC_L]
        cmp eax, edx
        cmovl eax, edx
        mov edx, dword ptr [r8 + RC_T]
        cmp r9d, edx
        cmovl r9d, edx
        mov edx, dword ptr [r8 + RC_R]
        cmp r10d, edx
        cmovg r10d, edx
        mov edx, dword ptr [r8 + RC_B]
        cmp r11d, edx
        cmovg r11d, edx
        cmp r10d, eax
        jle 1f
        cmp r11d, r9d
        jle 1f
        mov dword ptr [rcx + RC_L], eax
        mov dword ptr [rcx + RC_T], r9d
        mov dword ptr [rcx + RC_R], r10d
        mov dword ptr [rcx + RC_B], r11d
        ret
1:      xor eax, eax
        mov qword ptr [rcx + RC_L], rax
        mov qword ptr [rcx + RC_R], rax
        ret
ENDF

/* [rcx] = rect_union([rdx], [r8]): empty inputs are ignored. Keeps rcx; clobbers rax, rdx, r8-r11. */
FUNC ovp_union
        ENDPROLOG
        mov eax, dword ptr [rdx + RC_R]
        cmp eax, dword ptr [rdx + RC_L]
        jle 2f
        mov eax, dword ptr [rdx + RC_B]
        cmp eax, dword ptr [rdx + RC_T]
        jle 2f
        mov eax, dword ptr [r8 + RC_R]
        cmp eax, dword ptr [r8 + RC_L]
        jle 1f
        mov eax, dword ptr [r8 + RC_B]
        cmp eax, dword ptr [r8 + RC_T]
        jle 1f
        mov eax, dword ptr [rdx + RC_L]
        mov r9d, dword ptr [rdx + RC_T]
        mov r10d, dword ptr [rdx + RC_R]
        mov r11d, dword ptr [rdx + RC_B]
        mov edx, dword ptr [r8 + RC_L]
        cmp eax, edx
        cmovg eax, edx
        mov edx, dword ptr [r8 + RC_T]
        cmp r9d, edx
        cmovg r9d, edx
        mov edx, dword ptr [r8 + RC_R]
        cmp r10d, edx
        cmovl r10d, edx
        mov edx, dword ptr [r8 + RC_B]
        cmp r11d, edx
        cmovl r11d, edx
        mov dword ptr [rcx + RC_L], eax
        mov dword ptr [rcx + RC_T], r9d
        mov dword ptr [rcx + RC_R], r10d
        mov dword ptr [rcx + RC_B], r11d
        ret
1:      mov r8, rdx
2:      movdqu xmm0, xmmword ptr [r8]
        movdqu xmmword ptr [rcx], xmm0
        ret
ENDF

/* [rcx] = rect_inflate([rdx], r8d): an empty rect stays as it is. Keeps rcx, r8; clobbers rax, r9-r11. */
FUNC ovp_inflate
        ENDPROLOG
        mov eax, dword ptr [rdx + RC_L]
        mov r9d, dword ptr [rdx + RC_T]
        mov r10d, dword ptr [rdx + RC_R]
        mov r11d, dword ptr [rdx + RC_B]
        cmp r10d, eax
        jle 1f
        cmp r11d, r9d
        jle 1f
        sub eax, r8d
        sub r9d, r8d
        add r10d, r8d
        add r11d, r8d
1:      mov dword ptr [rcx + RC_L], eax
        mov dword ptr [rcx + RC_T], r9d
        mov dword ptr [rcx + RC_R], r10d
        mov dword ptr [rcx + RC_B], r11d
        ret
ENDF

/* bool touches(const Surf *s, RECT r): r meets s->clip */
FUNC touches
        ENDPROLOG
        mov eax, dword ptr [rdx + RC_L]
        mov r8d, dword ptr [rdx + RC_R]
        cmp eax, dword ptr [rcx + SURF_CL]
        cmovl eax, dword ptr [rcx + SURF_CL]
        cmp r8d, dword ptr [rcx + SURF_CR]
        cmovg r8d, dword ptr [rcx + SURF_CR]
        cmp r8d, eax
        jle 1f
        mov eax, dword ptr [rdx + RC_T]
        mov r8d, dword ptr [rdx + RC_B]
        cmp eax, dword ptr [rcx + SURF_CT]
        cmovl eax, dword ptr [rcx + SURF_CT]
        cmp r8d, dword ptr [rcx + SURF_CB]
        cmovg r8d, dword ptr [rcx + SURF_CB]
        cmp r8d, eax
        jle 1f
        mov eax, 1
        ret
1:      xor eax, eax
        ret
ENDF

/* r8 = destination: the decimal digits of eax (wsprintfW "%d"); r8 = past them.
 * Clobbers rax, rdx, r9, r10. */
FUNC ovp_put_int
        ENDPROLOG
        test eax, eax
        jns 1f
        mov word ptr [r8], 0x2D         /* - */
        add r8, 2
        neg eax                         /* INT_MIN stays 0x80000000: right as unsigned */
1:      mov r9, r8
        mov r10d, 10
2:      xor edx, edx
        div r10d
        add edx, 0x30
        mov word ptr [r8], dx
        add r8, 2
        test eax, eax
        jnz 2b
        lea r10, [r8 - 2]               /* reverse the digits */
3:      cmp r9, r10
        jae 4f
        movzx eax, word ptr [r9]
        movzx edx, word ptr [r10]
        mov word ptr [r9], dx
        mov word ptr [r10], ax
        add r9, 2
        sub r10, 2
        jmp 3b
4:      ret
ENDF

/* ecx = toolbar id, edx = the property bar's tool -> rax = the id's tooltip text in
 * the language in use, "" for an id without one. The tools, the commands, the three
 * sizes (the magnifier's: its factors) and the eight colors are each a run of
 * consecutive ids, and a run of consecutive texts in the same order (lang_text.h):
 * the text is the run's first one plus the id's place in the run. Clobbers rcx. */
FUNC tip_text
        ENDPROLOG
        lea eax, [rcx - B_SAMPLE]
        cmp eax, B_HIGHLIGHT_MODE - B_SAMPLE
        jbe .Ltip_style
        lea eax, [rcx - B_COLOR]
        cmp eax, B_CUSTOM - B_COLOR
        jbe .Ltip_style
        lea eax, [rcx - T_RECT]
        cmp eax, T_LAST - T_RECT
        jbe .Ltip_tb
        lea eax, [rcx - B_UNDO]
        cmp eax, B_LAST - B_UNDO
        jbe .Ltip_tb
2:      lea eax, [rcx - B_SIZE]
        cmp eax, 2
        ja 4f
        cmp ecx, B_SIZE
        jne 21f
        cmp edx, T_NUMBER
        je 6f
        cmp edx, T_TEXT
        je 71f
21:     mov rcx, qword ptr [rip + g_tr]
        cmp edx, T_LENS
        je 5f
        mov rax, qword ptr [rcx + rax*8 + 8 * S_TIP_SIZE0]
        ret
5:      mov rax, qword ptr [rcx + rax*8 + 8 * S_TIP_ZOOM2]
        ret
6:      mov rcx, qword ptr [rip + g_tr]
        mov rax, qword ptr [rcx + 8 * S_TIP_NUMBER_OPT]
        ret
71:     mov rcx, qword ptr [rip + g_tr]
        mov rax, qword ptr [rcx + 8 * S_TIP_TEXT_OPT]
        ret
4:      lea rax, [rip + .Lw_empty]
        ret
.Ltip_tb:
        jmp ov_toolbar_tip
.Ltip_style:
        jmp ov_style_tip
ENDF

/* eax = what the property bar holds (PB_*), ecx = the picked annotation's tool, else
 * O.tool: the runs of that tool's bar, and for a pick the two that restack it. Leaf. */
TFUNC pb_runs
        ENDPROLOG
        mov ecx, dword ptr Ov(OV_TOOL)
        movsxd rax, dword ptr Ov(OV_PICK)
        test eax, eax
        js 1f
        imul rax, rax, AN_BYTES
        add rax, qword ptr Ov(OV_ANN)
        mov edx, dword ptr [rax + AN_FILL]
        mov ecx, dword ptr [rax + AN_TOOL]
        lea rax, [rip + .Lpb_of]
        movzx eax, byte ptr [rax + rcx]
        jmp 2f
1:      cmp ecx, T_SPOT
        jne 4f
        cmp byte ptr Ov(OV_HIGHLIGHT), 0
        je 4f
        mov ecx, T_HIGHLIGHT
4:      mov edx, dword ptr Ov(OV_FILL)
        lea rax, [rip + .Lpb_of]
        movzx eax, byte ptr [rax + rcx]
        test eax, PB_STROKE
        jz 2f
        mov edx, dword ptr Ov(OV_STROKE)
2:      test eax, eax
        jz 3f
        or eax, PB_ORDER
        test eax, PB_STROKE
        jz 5f
        test edx, STROKE_GRADIENT
        jnz 6f
5:      test eax, PB_FILL
        jz 3f
        cmp ecx, T_NUMBER
        je 3f
        cmp ecx, T_MARKER
        je 3f
        cmp edx, SHAPE_GRADIENT
        jne 3f
6:      and eax, ~PB_COLORS
3:      ret
ENDF

/* The text width cache belongs to one font and one language (a tooltip's text is
 * another one in another language, and a font handle can come back with the same
 * value): forget it when either changed. Clobbers rax, rcx, flags. */
TFUNC tx_check
        ENDPROLOG
        mov rax, qword ptr [rip + g_tr]
        cmp rax, qword ptr [rip + .Ltx_tr]
        jne 1f
        mov rax, qword ptr Ov(OV_FONT_UI)
        cmp rax, qword ptr [rip + .Ltx_font]
        jne 1f
        mov rax, qword ptr Ov(OV_MDC)
        cmp rax, qword ptr [rip + .Ltx_mdc]
        jne 1f
        mov eax, dword ptr Ov(OV_FONT_S)
        cmp eax, dword ptr [rip + .Ltx_fs]
        jne 1f
        mov eax, dword ptr [rip + tb_tip_gen]
        cmp eax, dword ptr [rip + .Ltx_tbgen]
        jne 1f
        mov eax, dword ptr [rip + g_ui_font_gen]
        cmp eax, dword ptr [rip + .Ltx_fgen]
        jne 1f
        ret
1:      mov rax, qword ptr [rip + g_tr]
        mov qword ptr [rip + .Ltx_tr], rax
        mov rax, qword ptr Ov(OV_FONT_UI)
        mov qword ptr [rip + .Ltx_font], rax
        mov rax, qword ptr Ov(OV_MDC)
        mov qword ptr [rip + .Ltx_mdc], rax
        mov eax, dword ptr Ov(OV_FONT_S)
        mov dword ptr [rip + .Ltx_fs], eax
        mov eax, dword ptr [rip + tb_tip_gen]
        mov dword ptr [rip + .Ltx_tbgen], eax
        mov eax, dword ptr [rip + g_ui_font_gen]
        mov dword ptr [rip + .Ltx_fgen], eax
        mov dword ptr [rip + .Llab_ok], 0
        mov dword ptr [rip + .Lmag_hint_ok], 0
        xor eax, eax
        mov ecx, 8
        lea rax, [rip + .Ltip_ok]
2:      mov qword ptr [rax], 0
        add rax, 8
        dec ecx
        jnz 2b
        ret
ENDF

/* ---- toolbar layout --------------------------------------------------------------------- */

/* In tb_items: the item id at rsi, columns r8d .. r8d + bs (r10d), rows r9d .. r12d;
 * rsi and r8d move on */
.macro TB_ITEM id
        mov dword ptr [rsi + ITEM_ID], \id
        mov dword ptr [rsi + ITEM_RC + RC_L], r8d
        mov dword ptr [rsi + ITEM_RC + RC_T], r9d
        add r8d, r10d
        mov dword ptr [rsi + ITEM_RC + RC_R], r8d
        mov dword ptr [rsi + ITEM_RC + RC_B], r12d
        add rsi, ITEM_BYTES
.endm

/* int tb_items(const Visual *v, Item *it) */
FUNC tb_items
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        ALLOC 40
        ENDPROLOG
        ST_ENSURE
        xor eax, eax
        mov r8d, dword ptr [rcx + VIS_TB + RC_L]
        mov r9d, dword ptr [rcx + VIS_TB + RC_T]
        cmp dword ptr [rcx + VIS_TB + RC_R], r8d
        jle .Lti_ret
        cmp dword ptr [rcx + VIS_TB + RC_B], r9d
        jle .Lti_ret
        mov rbx, rcx
        mov rsi, rdx                            /* next item */
        mov qword ptr [rsp + 32], rdx           /* the first */
        mov r10d, dword ptr [rip + ovp_st + ST_S32]       /* bs */
        mov eax, dword ptr [rip + ovp_st + ST_S7]         /* pad_x */
        mov ecx, dword ptr [rip + ovp_st + ST_S5]         /* pad_y */
        add r8d, eax                            /* x */
        add r9d, ecx                            /* y */
        mov r12d, dword ptr [rip + ovp_st + ST_S30]
        add r12d, r9d                           /* y + tb_h */
        lea rdi, [rip + tb_order]
        xor ecx, ecx
.Lti_order:
        mov edx, dword ptr [rdi + rcx*4]
        test edx, edx
        jns 1f
        add r8d, dword ptr [rip + ovp_st + ST_S9]
        jmp 2f
1:      mov r10d, dword ptr [rip + ovp_st + ST_S32]
        cmp edx, B_OK
        cmove r10d, dword ptr [rip + ovp_st + ST_S46]
        TB_ITEM edx
2:      inc ecx
        cmp ecx, dword ptr [rip + tb_count]
        jb .Lti_order
        mov r8d, dword ptr [rbx + VIS_PB + RC_L]
        mov r9d, dword ptr [rbx + VIS_PB + RC_T]
        cmp dword ptr [rbx + VIS_PB + RC_R], r8d
        jle .Lti_count
        cmp dword ptr [rbx + VIS_PB + RC_B], r9d
        jle .Lti_count
        add r8d, dword ptr [rip + ovp_st + ST_S7]         /* pb pad_x */
        add r9d, dword ptr [rip + ovp_st + ST_S4]         /* pb pad_y */
        mov r10d, dword ptr [rip + ovp_st + ST_S28]       /* pb btn_h / default btn_w */
        lea r12d, [r9 + r10]
        mov eax, dword ptr [rbx + VIS_PB_RUNS]  /* each run, a S(9) separator between two */
        test al, PB_SIZES
        jz 4f
        mov r10d, dword ptr [rip + ovp_st + ST_S46]
        TB_ITEM B_SIZE
        mov r10d, dword ptr [rip + ovp_st + ST_S28]
        test eax, (PB_COLORS | PB_ORDER | PB_FILL | PB_MOSAIC | PB_SPOT | PB_ARROW | PB_STROKE)
        jz 4f
        add r8d, dword ptr [rip + ovp_st + ST_S9]
4:      test al, PB_SPOT
        jz 7f
        TB_ITEM B_SPOT_MODE
        TB_ITEM B_HIGHLIGHT_MODE
        test eax, (PB_COLORS | PB_ORDER | PB_FILL | PB_MOSAIC | PB_ARROW | PB_STROKE)
        jz 7f
        add r8d, dword ptr [rip + ovp_st + ST_S9]
7:      test al, PB_COLORS
        jz .Lti_fill
        mov edi, r8d                            /* save x across call */
        call ov_style_palette_count
        mov ecx, eax                            /* n (1..12) */
        mov r8d, edi
        mov r9d, dword ptr [rbx + VIS_PB + RC_T]
        add r9d, dword ptr [rip + ovp_st + ST_S4]
        mov eax, dword ptr [rbx + VIS_PB_RUNS]
        mov r10d, dword ptr [rip + ovp_st + ST_S24]
        mov edx, B_COLOR
        add ecx, edx                            /* B_COLOR + n */
5:      cmp edx, ecx
        jae 51f
        TB_ITEM edx
        inc edx
        jmp 5b
51:     TB_ITEM B_CUSTOM
        mov r10d, dword ptr [rip + ovp_st + ST_S28]
        TB_ITEM B_SAMPLE
        test eax, (PB_ORDER | PB_FILL | PB_MOSAIC | PB_ARROW | PB_STROKE)
        jz .Lti_fill
        add r8d, dword ptr [rip + ovp_st + ST_S9]
.Lti_fill:
        test al, PB_STROKE
        jz 9f
        TB_ITEM B_STROKE_GRADIENT
        test eax, (PB_ARROW | PB_MOSAIC | PB_FILL | PB_ORDER)
        jz 9f
        add r8d, dword ptr [rip + ovp_st + ST_S9]
9:      test al, PB_ARROW
        jz 8f
        mov r10d, dword ptr [rip + ovp_st + ST_S40]
        TB_ITEM B_ARROW_HEAD
        mov r10d, dword ptr [rip + ovp_st + ST_S28]
        TB_ITEM B_ARROW_SOLID
        TB_ITEM B_ARROW_DASHED
        test eax, (PB_MOSAIC | PB_FILL | PB_ORDER)
        jz 8f
        add r8d, dword ptr [rip + ovp_st + ST_S9]
8:      test al, PB_MOSAIC
        jz 7f
        TB_ITEM B_PIXELATE
        TB_ITEM B_BLUR
        TB_ITEM B_MOSAIC_BRUSH
        test eax, (PB_FILL | PB_ORDER)
        jz 7f
        add r8d, dword ptr [rip + ovp_st + ST_S9]
7:      test al, PB_FILL
        jz .Lti_order_pb
        TB_ITEM B_FILL
        TB_ITEM B_FILL + SHAPE_SOLID
        TB_ITEM B_FILL + SHAPE_GRADIENT
        test eax, PB_ORDER
        jz .Lti_order_pb
        add r8d, dword ptr [rip + ovp_st + ST_S9]
.Lti_order_pb:
        test al, PB_ORDER
        jz .Lti_count
        TB_ITEM B_FRONT
        TB_ITEM B_BACK
.Lti_count:
        mov rax, rsi                            /* (end - it) / ITEM_BYTES */
        sub rax, qword ptr [rsp + 32]
        mov ecx, ITEM_BYTES
        xor edx, edx
        div ecx
.Lti_ret:
        add rsp, 40
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* In tb_hit: jump to no unless the point (edx, ecx) lies in the RECT at [r] */
.macro INSIDE r, no
        cmp ecx, dword ptr [\r + RC_T]
        jl \no
        cmp ecx, dword ptr [\r + RC_B]
        jge \no
        cmp edx, dword ptr [\r + RC_L]
        jl \no
        cmp edx, dword ptr [\r + RC_R]
        jge \no
.endm

/* In tb_hit: the property bar's run of n buttons from id0, x = edx from its left, bs = r9d:
 * eax = the button's id there (to 9f), or x moved past the run and its separator (to 8f
 * when it falls in the separator) */
.macro HIT_RUN id0, n
        mov eax, \id0
95:     cmp edx, r9d
        jl 9f
        sub edx, r9d
        inc eax
        cmp eax, \id0 + \n
        jb 95b
        sub edx, dword ptr [rip + ovp_st + ST_S9]
        js 8f
.endm

/* int tb_hit(POINT p): rcx = p (x low, y high) -> the id of the button at p, -1 elsewhere on
 * the bars, 0 off them. The bar holding p is walked as tb_items lays it out. */
HFUNC tb_hit, 16
        ALLOC 40
        ENDPROLOG
        mov edx, ecx                            /* x */
        shr rcx, 32                             /* y */
        lea r8, Ov(OV_VIS + VIS_TB)
        INSIDE r8, 1f
        jmp 2f
1:      lea r8, Ov(OV_VIS + VIS_PB)
        INSIDE r8, 7f
2:      ST_ENSURE
        sub edx, dword ptr [r8 + RC_L]
        sub edx, dword ptr [rip + ovp_st + ST_S7]         /* pad_x */
        test edx, edx
        js 8f
        sub ecx, dword ptr [r8 + RC_T]
        lea rax, Ov(OV_VIS + VIS_PB)
        cmp r8, rax
        je 5f
        sub ecx, dword ptr [rip + ovp_st + ST_S5]         /* tb pad_y */
        cmp ecx, dword ptr [rip + ovp_st + ST_S30]
        jae 8f
        lea r10, [rip + tb_order]               /* the tool bar: its order */
        xor r11d, r11d
3:      cmp r11d, dword ptr [rip + tb_count]
        jae 8f
        mov eax, dword ptr [r10 + r11*4]
        inc r11d
        test eax, eax
        js 4f
        mov r9d, dword ptr [rip + ovp_st + ST_S32]
        cmp eax, B_OK
        cmove r9d, dword ptr [rip + ovp_st + ST_S46]
        cmp edx, r9d
        jl 9f
        sub edx, r9d
        jmp 3b
4:      sub edx, dword ptr [rip + ovp_st + ST_S9]         /* a separator */
        jns 3b
        jmp 8f
5:      mov r9d, dword ptr [rip + ovp_st + ST_S28]        /* pb btn_h / default btn_w */
        sub ecx, dword ptr [rip + ovp_st + ST_S4]         /* pb pad_y */
        cmp ecx, r9d
        jae 8f
        mov r10d, dword ptr Ov(OV_VIS + VIS_PB_RUNS)    /* the property bar: its runs */
        test r10d, PB_SIZES
        jz 10f
        mov r11d, dword ptr [rip + ovp_st + ST_S46]
        mov eax, B_SIZE
        cmp edx, r11d
        jl 9f
        sub edx, r11d
        sub edx, dword ptr [rip + ovp_st + ST_S9]
        js 8f
10:     test r10d, PB_SPOT
        jz 12f
        HIT_RUN B_SPOT_MODE, 2
12:     test r10d, PB_COLORS
        jz 11f
        mov dword ptr [rsp + 32], edx
        call ov_style_palette_count
        mov ecx, eax                            /* n (1..12) */
        mov edx, dword ptr [rsp + 32]
        mov r9d, dword ptr [rip + ovp_st + ST_S28]
        mov r10d, dword ptr Ov(OV_VIS + VIS_PB_RUNS)
        mov r11d, dword ptr [rip + ovp_st + ST_S24]
        mov eax, B_COLOR
        add ecx, eax                            /* B_COLOR + n */
16:     cmp eax, ecx
        jae 161f
        cmp edx, r11d
        jl 9f
        sub edx, r11d
        inc eax
        jmp 16b
161:    mov eax, B_CUSTOM
        cmp edx, r11d
        jl 9f
        sub edx, r11d
        mov eax, B_SAMPLE
        cmp edx, r9d                            /* B_SAMPLE */
        jl 9f
        sub edx, r9d
        sub edx, dword ptr [rip + ovp_st + ST_S9]
        js 8f
11:     test r10d, PB_STROKE
        jz 14f
        HIT_RUN B_STROKE_GRADIENT, 1
14:     test r10d, PB_ARROW
        jz 13f
        mov r11d, dword ptr [rip + ovp_st + ST_S40]
        mov eax, B_ARROW_HEAD
        cmp edx, r11d
        jl 9f
        sub edx, r11d
        HIT_RUN B_ARROW_SOLID, 2
13:     test r10d, PB_MOSAIC
        jz 15f
        HIT_RUN B_PIXELATE, 3
15:     test r10d, PB_FILL
        jz 17f
        HIT_RUN B_FILL, 3
17:     test r10d, PB_ORDER
        jz 8f
        HIT_RUN B_FRONT, 2
8:      mov eax, -1                             /* the bars' background */
        jmp 9f
7:      xor eax, eax
9:      add rsp, 40
        ret
ENDF

/* void place_label(Visual *v): "w × h" above the bright area (below if no room) */
HFUNC place_label, 48
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ALLOC 48                                /* [rsp + 32]: monitor */
        ENDPROLOG
        mov rbx, rcx
        ST_ENSURE
        JEMPTY(rbx + VIS_BRIGHT, .Lpl_ret)
        mov esi, dword ptr [rbx + VIS_BRIGHT + RC_R]
        sub esi, dword ptr [rbx + VIS_BRIGHT + RC_L]    /* w */
        mov edi, dword ptr [rbx + VIS_BRIGHT + RC_B]
        sub edi, dword ptr [rbx + VIS_BRIGHT + RC_T]    /* h */
        lea r8, [rbx + VIS_LABEL_TEXT]          /* L"%d \x00D7 %d" */
        mov eax, esi
        call ovp_put_int
        mov dword ptr [r8], 0x00D70020
        mov word ptr [r8 + 4], 0x0020
        add r8, 6
        mov eax, edi
        call ovp_put_int
        mov word ptr [r8], 0
        lea rax, [rbx + VIS_LABEL_TEXT]
        sub r8, rax
        shr r8d, 1                              /* its length */
        call tx_check
        cmp dword ptr [rip + .Llab_ok], 0
        je 1f
        cmp esi, dword ptr [rip + .Llab_w]
        jne 1f
        cmp edi, dword ptr [rip + .Llab_h]
        jne 1f
        mov eax, dword ptr [rip + .Llab_cx]
        jmp 2f
1:      mov rcx, qword ptr Ov(OV_FONT_UI)
        lea rdx, [rbx + VIS_LABEL_TEXT]
        call text_size
        mov dword ptr [rip + .Llab_cx], eax
        mov dword ptr [rip + .Llab_w], esi
        mov dword ptr [rip + .Llab_h], edi
        mov dword ptr [rip + .Llab_ok], 1
2:      add eax, dword ptr [rip + ovp_st + ST_S20]
        mov esi, eax                            /* w */
        mov edi, dword ptr [rip + ovp_st + ST_S24]        /* h */
        lea rcx, [rsp + 32]
        mov edx, dword ptr [rbx + VIS_BRIGHT + RC_L]
        mov r8d, dword ptr [rbx + VIS_BRIGHT + RC_T]
        call mon_rect_at
        mov eax, dword ptr [rbx + VIS_BRIGHT + RC_L]    /* x */
        mov edx, dword ptr [rbx + VIS_BRIGHT + RC_T]
        mov ecx, edx
        sub ecx, edi
        sub ecx, dword ptr [rip + ovp_st + ST_S6]         /* y = b.top - h - S(6) */
        cmp ecx, dword ptr [rsp + 32 + RC_T]
        jge 3f
        mov ecx, edx
        add ecx, dword ptr [rip + ovp_st + ST_S6]         /* no room above: b.top + S(6) */
3:      mov r8d, dword ptr [rsp + 32 + RC_L]
        mov r9d, dword ptr [rsp + 32 + RC_R]
        sub r9d, esi
        CLAMP eax, r8d, r9d, r10d
        mov r8d, dword ptr [rsp + 32 + RC_T]
        mov r9d, dword ptr [rsp + 32 + RC_B]
        sub r9d, edi
        CLAMP ecx, r8d, r9d, r10d
        mov dword ptr [rbx + VIS_LABEL + RC_L], eax
        mov dword ptr [rbx + VIS_LABEL + RC_T], ecx
        add eax, esi
        mov dword ptr [rbx + VIS_LABEL + RC_R], eax
        add ecx, edi
        mov dword ptr [rbx + VIS_LABEL + RC_B], ecx
.Lpl_ret:
        add rsp, 48
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void place_ruler_label(Visual *v): "w × h  l px  a°" beside the ruler's B end */
FUNC place_ruler_label
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        ALLOC 56                                /* [rsp + 32]: monitor */
        ENDPROLOG
        mov rbx, rcx
        cmp byte ptr Ov(OV_RULER_ON), 0
        je .Lprl_clear
        lea rcx, [rbx + VIS_LABEL_TEXT]
        mov edx, 40
        lea r8, Ov(OV_RULER_AX)
        call ruler_label
        mov edi, eax                            /* length */
        test eax, eax
        jle .Lprl_clear
        mov rcx, qword ptr Ov(OV_FONT_UI)
        lea rdx, [rbx + VIS_LABEL_TEXT]
        mov r8d, edi
        call text_size
        add eax, dword ptr [rip + ovp_st + ST_S16]
        mov esi, eax                            /* width */
        mov r12d, dword ptr [rip + ovp_st + ST_S24]       /* height */
        lea rcx, [rsp + 32]
        mov edx, dword ptr Ov(OV_RULER_BX)
        mov r8d, dword ptr Ov(OV_RULER_BY)
        call mon_rect_at
        mov eax, dword ptr Ov(OV_RULER_BX)      /* x = B.x + S(12) */
        add eax, dword ptr [rip + ovp_st + ST_S12]
        lea ecx, [rax + rsi]
        cmp ecx, dword ptr [rsp + 32 + RC_R]
        jle 1f
        mov eax, dword ptr Ov(OV_RULER_BX)      /* no room right: left of B */
        sub eax, dword ptr [rip + ovp_st + ST_S12]
        sub eax, esi
1:      mov r8d, dword ptr [rsp + 32 + RC_L]
        mov r9d, dword ptr [rsp + 32 + RC_R]
        sub r9d, esi
        cmp r9d, r8d
        jge 2f
        mov r9d, r8d
2:      cmp eax, r8d
        cmovl eax, r8d
        cmp eax, r9d
        cmovg eax, r9d
        mov edx, dword ptr Ov(OV_RULER_BY)      /* y = B.y - h - S(12) */
        sub edx, r12d
        sub edx, dword ptr [rip + ovp_st + ST_S12]
        cmp edx, dword ptr [rsp + 32 + RC_T]
        jge 3f
        mov edx, dword ptr Ov(OV_RULER_BY)      /* no room above: below B */
        add edx, dword ptr [rip + ovp_st + ST_S12]
3:      mov r8d, dword ptr [rsp + 32 + RC_T]
        mov r9d, dword ptr [rsp + 32 + RC_B]
        sub r9d, r12d
        cmp r9d, r8d
        jge 4f
        mov r9d, r8d
4:      cmp edx, r8d
        cmovl edx, r8d
        cmp edx, r9d
        cmovg edx, r9d
        mov dword ptr [rbx + VIS_LABEL + RC_L], eax
        mov dword ptr [rbx + VIS_LABEL + RC_T], edx
        add eax, esi
        mov dword ptr [rbx + VIS_LABEL + RC_R], eax
        add edx, r12d
        mov dword ptr [rbx + VIS_LABEL + RC_B], edx
        jmp .Lprl_ret
.Lprl_clear:
        xorps xmm0, xmm0
        movups xmmword ptr [rbx + VIS_LABEL], xmm0
        mov word ptr [rbx + VIS_LABEL_TEXT], 0
.Lprl_ret:
        add rsp, 56
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void ruler_bounds(Visual *v): where the ruler line and its guides change */
FUNC ruler_bounds
        ENDPROLOG
        mov r11, rcx
        cmp byte ptr Ov(OV_RULER_ON), 0
        je .Lrb_zero
        movss xmm0, dword ptr Ov(OV_S)
        mulss xmm0, dword ptr [rip + .Lf_8]
        cvttss2si r10d, xmm0
        test r10d, r10d
        jg 1f
        mov r10d, 8
1:      mov eax, dword ptr Ov(OV_RULER_AX)
        mov edx, dword ptr Ov(OV_RULER_BX)
        mov r8d, eax
        cmp r8d, edx
        cmovg r8d, edx                          /* left */
        mov r9d, eax
        cmp r9d, edx
        cmovl r9d, edx                          /* right */
        sub r8d, r10d
        add r9d, r10d
        inc r9d
        mov eax, dword ptr Ov(OV_RULER_AY)
        mov edx, dword ptr Ov(OV_RULER_BY)
        mov ecx, eax
        cmp ecx, edx
        cmovg ecx, edx                          /* top */
        cmp eax, edx
        cmovl eax, edx                          /* bottom */
        sub ecx, r10d
        add eax, r10d
        inc eax
        xor r10d, r10d
        cmp r8d, r10d
        cmovl r8d, r10d
        cmp ecx, r10d
        cmovl ecx, r10d
        mov edx, dword ptr Ov(OV_SHOT + SHOT_VW)
        cmp r9d, edx
        cmovg r9d, edx
        mov edx, dword ptr Ov(OV_SHOT + SHOT_VH)
        cmp eax, edx
        cmovg eax, edx
        cmp r9d, r8d
        jle .Lrb_zero
        cmp eax, ecx
        jle .Lrb_zero
        mov dword ptr [r11 + VIS_ACT + RC_L], r8d
        mov dword ptr [r11 + VIS_ACT + RC_T], ecx
        mov dword ptr [r11 + VIS_ACT + RC_R], r9d
        mov dword ptr [r11 + VIS_ACT + RC_B], eax
        ret
.Lrb_zero:
        xorps xmm0, xmm0
        movups xmmword ptr [r11 + VIS_ACT], xmm0
        ret
ENDF

/* int mag_cell(void): MAXI(3, S(5)) */
FUNC mag_cell
        ENDPROLOG
        ST_ENSURE
        mov eax, dword ptr [rip + ovp_st + ST_CELL]
        ret
ENDF

/* void place_magnifier(Visual *v): beside the cursor, on its monitor */
FUNC place_magnifier
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ALLOC 48                                /* [rsp + 32]: monitor */
        ENDPROLOG
        mov rbx, rcx
        ST_ENSURE
        lea rcx, [rsp + 32]
        mov edx, dword ptr Ov(OV_CUR + PT_X)
        mov r8d, dword ptr Ov(OV_CUR + PT_Y)
        call mon_rect_at
        xor esi, esi
        cmp byte ptr Ov(OV_RULER), 0
        jne .Lpm_size
        cmp byte ptr Ov(OV_STYLE_PICK), 0
        jne .Lpm_size
        mov esi, 1
        call tx_check
        cmp dword ptr [rip + .Lmag_hint_ok], 0
        jne .Lpm_size
        TR rdx, MAG_HINT_COPY
        mov rax, rdx
.Lpm_len1:
        cmp word ptr [rax], 0
        je .Lpm_len1_done
        add rax, 2
        jmp .Lpm_len1
.Lpm_len1_done:
        sub rax, rdx
        shr eax, 1
        mov r8d, eax
        mov rcx, qword ptr Ov(OV_FONT_UI)
        call text_size
        mov edi, eax
        TR rdx, MAG_HINT_FMT
        mov rax, rdx
.Lpm_len2:
        cmp word ptr [rax], 0
        je .Lpm_len2_done
        add rax, 2
        jmp .Lpm_len2
.Lpm_len2_done:
        sub rax, rdx
        shr eax, 1
        mov r8d, eax
        mov rcx, qword ptr Ov(OV_FONT_UI)
        call text_size
        cmp eax, edi
        cmovl eax, edi
        mov dword ptr [rip + .Lmag_hint_cx], eax
        mov dword ptr [rip + .Lmag_hint_ok], 1
.Lpm_size:
        mov r8d, dword ptr [rip + ovp_st + ST_MAG_W]
        mov r9d, dword ptr [rip + ovp_st + ST_MAG_H]
        test esi, esi
        jz .Lpm_place
        mov eax, dword ptr [rip + ovp_st + ST_S9]
        lea eax, [rax*2 + 2]
        add eax, dword ptr [rip + .Lmag_hint_cx]
        cmp r8d, eax
        cmovl r8d, eax
        mov eax, dword ptr [rip + ovp_st + ST_S18]
        lea eax, [rax*2]
        add eax, dword ptr [rip + ovp_st + ST_S10]
        add r9d, eax
.Lpm_place:
        mov eax, dword ptr Ov(OV_CUR + PT_X)
        add eax, dword ptr [rip + ovp_st + ST_S20]        /* x */
        lea ecx, [rax + r8]
        cmp ecx, dword ptr [rsp + 32 + RC_R]
        jle 1f
        mov eax, dword ptr Ov(OV_CUR + PT_X)
        sub eax, dword ptr [rip + ovp_st + ST_S20]
        sub eax, r8d
1:      mov edx, dword ptr Ov(OV_CUR + PT_Y)
        add edx, dword ptr [rip + ovp_st + ST_S24]        /* y */
        lea ecx, [rdx + r9]
        cmp ecx, dword ptr [rsp + 32 + RC_B]
        jle 2f
        mov edx, dword ptr Ov(OV_CUR + PT_Y)
        sub edx, dword ptr [rip + ovp_st + ST_S24]
        sub edx, r9d
2:      mov r10d, dword ptr [rsp + 32 + RC_L]
        mov r11d, dword ptr [rsp + 32 + RC_R]
        sub r11d, r8d
        CLAMP eax, r10d, r11d, ecx
        mov r10d, dword ptr [rsp + 32 + RC_T]
        mov r11d, dword ptr [rsp + 32 + RC_B]
        sub r11d, r9d
        CLAMP edx, r10d, r11d, ecx
        mov dword ptr [rbx + VIS_MAG + RC_L], eax
        mov dword ptr [rbx + VIS_MAG + RC_T], edx
        add eax, r8d
        mov dword ptr [rbx + VIS_MAG + RC_R], eax
        add edx, r9d
        mov dword ptr [rbx + VIS_MAG + RC_B], edx
        mov rax, qword ptr Ov(OV_CUR)
        mov qword ptr [rbx + VIS_MAG_PT], rax
        mov al, byte ptr Ov(OV_HEX)
        mov byte ptr [rbx + VIS_MAG_HEX], al
        mov byte ptr [rbx + VIS_MAG_HINT], sil
        add rsp, 48
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void place_toolbar(Visual *v): the bars below the selection (above, or inside it,
 * when there is no room), what the property bar holds, the tooltip, and tb_key (what
 * the bars' look depends on) */
#define PT_M 32
#define PT_BELOW 48
#define PT_ABOVE 64
#define PT_TMP 80
#define PT_ITEMS 96
FUNC place_toolbar
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        ALLOC PT_ITEMS + BAR_ITEMS_BYTES
        ENDPROLOG
        mov rbx, rcx
        ST_ENSURE
        call pb_runs
        mov dword ptr [rbx + VIS_PB_RUNS], eax
        mov r12d, ecx                           /* pt */
        mov r13d, dword ptr [rip + ovp_st + ST_TH]        /* th */
        mov r14d, dword ptr [rip + ovp_st + ST_TW]        /* tw */
        lea rcx, [rip + ovp_st + ST_PW]
        mov r15d, dword ptr [rcx + rax*4]       /* pw, 0: no property bar */
        test dword ptr [rbx + VIS_PB_RUNS], PB_COLORS
        jz .Lpt_pw_ok
        call ov_style_palette_count
        inc eax                                 /* n swatches + custom slot */
        imul eax, dword ptr [rip + ovp_st + ST_S24]
        add r15d, eax
.Lpt_pw_ok:
        mov esi, dword ptr [rip + ovp_st + ST_S8]         /* sel gap */
        mov edi, r13d                           /* total = th + (pw ? S(7) + ph : 0) */
        test r15d, r15d
        jz 1f
        add edi, dword ptr [rip + ovp_st + ST_S7]
        add edi, dword ptr [rip + ovp_st + ST_PH]
1:      lea rcx, [rsp + PT_M]
        mov edx, dword ptr Ov(OV_SEL + RC_R)
        dec edx
        mov r8d, dword ptr Ov(OV_SEL + RC_B)
        dec r8d
        call mon_rect_at
        mov eax, dword ptr Ov(OV_SEL + RC_R)    /* x = CLAMPI(sel.right - tw, m.left, m.right - tw) */
        sub eax, r14d
        mov ecx, dword ptr [rsp + PT_M + RC_L]
        mov edx, dword ptr [rsp + PT_M + RC_R]
        sub edx, r14d
        CLAMP eax, ecx, edx, r8d
        mov dword ptr [rsp + PT_TMP], eax
        mov eax, dword ptr Ov(OV_SEL + RC_B)
        add eax, esi
        add eax, edi
        cmp eax, dword ptr [rsp + PT_M + RC_B]
        jg 2f
        mov eax, dword ptr Ov(OV_SEL + RC_B)    /* below */
        add eax, esi                            /* ty */
        lea ecx, [rax + r13]
        add ecx, dword ptr [rip + ovp_st + ST_S7]         /* py = ty + th + S(7) */
        jmp 4f
2:      mov eax, dword ptr Ov(OV_SEL + RC_T)
        sub eax, esi
        sub eax, edi
        cmp eax, dword ptr [rsp + PT_M + RC_T]
        jl 3f
        mov eax, dword ptr Ov(OV_SEL + RC_T)    /* above */
        sub eax, esi
        sub eax, r13d                           /* ty */
        mov ecx, eax
        sub ecx, dword ptr [rip + ovp_st + ST_S7]
        sub ecx, dword ptr [rip + ovp_st + ST_PH]         /* py = ty - S(7) - ph */
        jmp 4f
3:      mov eax, dword ptr [rsp + PT_M + RC_T]  /* inside */
        add eax, edi
        sub eax, r13d
        mov ecx, dword ptr Ov(OV_SEL + RC_B)
        sub ecx, esi
        sub ecx, r13d
        cmp eax, ecx
        cmovl eax, ecx
        mov ecx, dword ptr [rsp + PT_M + RC_B]
        sub ecx, r13d
        cmp eax, ecx
        cmovg eax, ecx
        mov ecx, eax
        sub ecx, dword ptr [rip + ovp_st + ST_S7]
        sub ecx, dword ptr [rip + ovp_st + ST_PH]
4:      mov edx, dword ptr [rsp + PT_TMP]
        mov dword ptr [rbx + VIS_TB + RC_L], edx
        mov dword ptr [rbx + VIS_TB + RC_T], eax
        lea r8d, [rdx + r14]
        mov dword ptr [rbx + VIS_TB + RC_R], r8d
        lea r8d, [rax + r13]
        mov dword ptr [rbx + VIS_TB + RC_B], r8d
        test r15d, r15d
        jz .Lpt_tip
        mov r8d, dword ptr [rsp + PT_M + RC_L]  /* px = CLAMPI(x, m.left, m.right - pw) */
        mov r9d, dword ptr [rsp + PT_M + RC_R]
        sub r9d, r15d
        CLAMP edx, r8d, r9d, r10d
        mov dword ptr [rbx + VIS_PB + RC_L], edx
        mov dword ptr [rbx + VIS_PB + RC_T], ecx
        add edx, r15d
        mov dword ptr [rbx + VIS_PB + RC_R], edx
        add ecx, dword ptr [rip + ovp_st + ST_PH]
        mov dword ptr [rbx + VIS_PB + RC_B], ecx
.Lpt_tip:
        cmp dword ptr Ov(OV_TIP), 0
        je .Lpt_key
        mov rcx, rbx
        lea rdx, [rsp + PT_ITEMS]
        call tb_items
        lea rsi, [rsp + PT_ITEMS]
        mov ecx, eax
        mov edx, dword ptr Ov(OV_TIP)
5:      test ecx, ecx
        jle .Lpt_key
        cmp dword ptr [rsi + ITEM_ID], edx
        je 6f
        add rsi, ITEM_BYTES
        dec ecx
        jmp 5b
6:      call tx_check                           /* the text's width, measured once per id; */
        mov edi, dword ptr Ov(OV_TIP)           /* the magnifier's sizes have texts of their */
        lea eax, [rdi - B_SIZE]                 /* own, kept 3 ids further (no button's ids) */
        cmp eax, 2
        ja 15f
        cmp r12d, T_LENS
        jne 14f
        add edi, 3
        jmp 15f
14:     cmp edi, B_SIZE
        jne 15f
        cmp r12d, T_NUMBER
        je 141f
        cmp r12d, T_TEXT
        jne 15f
        add edi, 7
        jmp 15f
141:    add edi, 6
15:     cmp edi, B_FILL
        jae 7f
        lea rax, [rip + .Ltip_ok]
        cmp byte ptr [rax + rdi], 0
        je 7f
        lea rax, [rip + .Ltip_cx]
        mov eax, dword ptr [rax + rdi*4]
        jmp 8f
7:      mov ecx, dword ptr Ov(OV_TIP)
        mov edx, r12d
        call tip_text
        mov rdx, rax
        mov r8, rax
10:     cmp word ptr [r8], 0
        je 11f
        add r8, 2
        jmp 10b
11:     sub r8, rax
        shr r8d, 1
        mov rcx, qword ptr Ov(OV_FONT_UI)
        call text_size
        cmp edi, B_FILL
        jae 8f
        lea rdx, [rip + .Ltip_cx]
        mov dword ptr [rdx + rdi*4], eax
        lea rdx, [rip + .Ltip_ok]
        mov byte ptr [rdx + rdi], 1
8:      add eax, dword ptr [rip + ovp_st + ST_S18]
        mov edi, eax                            /* w */
        mov r15d, dword ptr [rip + ovp_st + ST_S24]       /* h */
        lea r14, [rbx + VIS_TB]                 /* bar: the one holding the button */
        mov eax, dword ptr [rsi + ITEM_RC + RC_L]
        mov ecx, dword ptr [rsi + ITEM_RC + RC_T]
        cmp eax, dword ptr [rbx + VIS_PB + RC_L]
        jl 9f
        cmp eax, dword ptr [rbx + VIS_PB + RC_R]
        jge 9f
        cmp ecx, dword ptr [rbx + VIS_PB + RC_T]
        jl 9f
        cmp ecx, dword ptr [rbx + VIS_PB + RC_B]
        jge 9f
        lea r14, [rbx + VIS_PB]
9:      mov eax, dword ptr [rsi + ITEM_RC + RC_L]       /* tx = CLAMPI((l + r - w) / 2, ...) */
        add eax, dword ptr [rsi + ITEM_RC + RC_R]
        sub eax, edi
        mov edx, eax
        shr edx, 31
        add eax, edx
        sar eax, 1
        mov ecx, dword ptr [rsp + PT_M + RC_L]
        mov edx, dword ptr [rsp + PT_M + RC_R]
        sub edx, edi
        CLAMP eax, ecx, edx, r8d
        mov ecx, dword ptr [r14 + RC_B]         /* below = {tx, bar.b + S(6), tx + w, bar.b + S(6) + h} */
        add ecx, dword ptr [rip + ovp_st + ST_S6]
        mov dword ptr [rsp + PT_BELOW + RC_L], eax
        mov dword ptr [rsp + PT_BELOW + RC_T], ecx
        lea edx, [rax + rdi]
        mov dword ptr [rsp + PT_BELOW + RC_R], edx
        lea edx, [rcx + r15]
        mov dword ptr [rsp + PT_BELOW + RC_B], edx
        mov ecx, dword ptr [r14 + RC_T]         /* above = {tx, bar.t - S(6) - h, tx + w, bar.t - S(6)} */
        sub ecx, dword ptr [rip + ovp_st + ST_S6]
        mov dword ptr [rsp + PT_ABOVE + RC_L], eax
        mov dword ptr [rsp + PT_ABOVE + RC_B], ecx
        sub ecx, r15d
        mov dword ptr [rsp + PT_ABOVE + RC_T], ecx
        lea edx, [rax + rdi]
        mov dword ptr [rsp + PT_ABOVE + RC_R], edx
        REQ([r14], [rbx+VIS_PB])                /* other = rect_eq(&bar, &v->pb) ? v->tb : v->pb */
        lea rdx, [rbx + VIS_PB]
        lea rax, [rbx + VIS_TB]
        cmove rdx, rax
        mov eax, dword ptr [rsp + PT_BELOW + RC_B]
        cmp eax, dword ptr [rsp + PT_M + RC_B]
        jg 12f
        mov r8, rdx
        lea rcx, [rsp + PT_TMP]
        lea rdx, [rsp + PT_BELOW]
        API IntersectRect
        test eax, eax
        jnz 12f
        RCOPY([rbx+VIS_TIP], [rsp+PT_BELOW])
        jmp .Lpt_key
12:     RCOPY([rbx+VIS_TIP], [rsp+PT_ABOVE])
.Lpt_key:
        xor esi, esi
        call prop_color_idx
        inc eax
        and eax, 15
        movsxd rax, eax
        shl rax, 6
        or rsi, rax
        movsxd rax, dword ptr Ov(OV_TOOL)
        or rsi, rax
        mov eax, dword ptr Ov(OV_HOVER)
        and eax, 0x7F
        shl rax, 10
        or rsi, rax
        xor eax, eax
        cmp dword ptr Ov(OV_DRAG), DR_BUTTON
        jne 13f
        mov eax, dword ptr Ov(OV_BTN_DOWN)
        and eax, 0x7F
        shl rax, 17
13:     or rsi, rax
        xor ecx, ecx
        mov eax, dword ptr Ov(OV_NOPS)
        test eax, eax
        setg cl
        shl rcx, 24
        or rsi, rcx
        xor ecx, ecx
        cmp eax, dword ptr Ov(OV_NOPS_ALL)
        setl cl
        shl rcx, 25
        or rsi, rcx
        mov eax, dword ptr Ov(OV_TIP)
        and eax, 0x7F
        shl rax, 26
        or rsi, rax
        test byte ptr [rbx + VIS_PB_RUNS], PB_ORDER     /* bits 33, 34: the pick can go to the front, to the back */
        jz 14f
        cmp byte ptr Ov(OV_TE_ON), 0
        jne 14f
        cmp dword ptr Ov(OV_DRAG), DR_DRAW
        je 14f
        mov ecx, dword ptr Ov(OV_PICK)
        test ecx, ecx
        js 14f
        mov eax, dword ptr Ov(OV_NANN)
        dec eax
        cmp ecx, eax
        jge 15f
        bts rsi, 33
15:     test ecx, ecx
        jle 14f
        bts rsi, 34
14:     movsxd rax, r12d
        shl rax, 35
        or rsi, rax
        call ov_style_key
        or rsi, rax
        mov qword ptr [rbx + VIS_TB_KEY], rsi
        add rsp, PT_ITEMS + BAR_ITEMS_BYTES
        pop r15
        pop r14
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* bool edit_picker_on(const Visual *v): idle inside the selection with no tool -> color picker */
SFUNC edit_picker_on
        PUSHREG rbx
        ALLOC 32
        ENDPROLOG
        mov rbx, rcx
        cmp byte ptr Ov(OV_PIXELS), 0
        je .Lepo_no
        cmp dword ptr Ov(OV_TOOL), T_NONE
        jne .Lepo_no
        cmp dword ptr Ov(OV_DRAG), DR_NONE
        jne .Lepo_no
        cmp byte ptr Ov(OV_TE_ON), 0
        jne .Lepo_no
        cmp dword ptr Ov(OV_PICK), 0
        jge .Lepo_no
        mov edx, dword ptr Ov(OV_CUR + PT_X)
        mov ecx, dword ptr Ov(OV_CUR + PT_Y)
        lea r8, Ov(OV_SEL)
        INSIDE r8, .Lepo_no
        lea r8, [rbx + VIS_TB]
        INSIDE r8, 1f
        jmp .Lepo_no
1:      lea r8, [rbx + VIS_PB]
        INSIDE r8, 2f
        jmp .Lepo_no
2:      call ov_more_visible
        test al, al
        jnz .Lepo_no
        call ov_style_popup_visible
        test al, al
        jnz .Lepo_no
        mov rcx, qword ptr Ov(OV_CUR)
        call hit_edges
        test eax, eax
        jnz .Lepo_no
        mov rcx, qword ptr Ov(OV_CUR)
        call anno_at
        test eax, eax
        jns .Lepo_no
        call ov_live_text_suppress_picker
        test al, al
        jnz .Lepo_no
        mov eax, 1
        jmp .Lepo_ret
.Lepo_no:
        xor eax, eax
.Lepo_ret:
        add rsp, 32
        pop rbx
        ret
ENDF

/* void compute_visual(Visual *v): what the overlay shows for the current state */
#define CV_A 64
#define CV_T 80
#define CV_PB 96
#define CV_CL 112
FUNC compute_visual
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ALLOC 128                               /* [rsp + 32..56): text_box's stack arguments */
        ENDPROLOG
        mov rbx, rcx
        ST_ENSURE
        xorps xmm0, xmm0                        /* memset(v, 0, sizeof *v) */
        xor eax, eax
1:      movups xmmword ptr [rbx + rax], xmm0
        add eax, 16
        cmp eax, VIS_BYTES - 8
        jb 1b
        mov qword ptr [rbx + VIS_BYTES - 8], 0
        mov eax, dword ptr Ov(OV_S)
        mov dword ptr [rbx + VIS_S], eax
        mov qword ptr [rsp + CV_CL], 0          /* client rect */
        mov eax, dword ptr Ov(OV_SHOT + SHOT_VW)
        mov dword ptr [rsp + CV_CL + RC_R], eax
        mov eax, dword ptr Ov(OV_SHOT + SHOT_VH)
        mov dword ptr [rsp + CV_CL + RC_B], eax
        cmp dword ptr Ov(OV_PHASE), PH_SELECT
        jne .Lcv_edit
        cmp byte ptr Ov(OV_RULER), 0
        jne .Lcv_ruler
        cmp byte ptr Ov(OV_PICKER), 0
        jne .Lcv_picker
        cmp byte ptr Ov(OV_RUBBER), 0
        je 2f
        mov eax, dword ptr Ov(OV_DOWN + PT_X)   /* rect_corners(O.down, O.cur) */
        mov ecx, dword ptr Ov(OV_CUR + PT_X)
        mov edx, eax
        cmp edx, ecx
        cmovg edx, ecx
        cmp eax, ecx
        cmovl eax, ecx
        inc eax
        mov dword ptr [rsp + CV_T + RC_L], edx
        mov dword ptr [rsp + CV_T + RC_R], eax
        mov eax, dword ptr Ov(OV_DOWN + PT_Y)
        mov ecx, dword ptr Ov(OV_CUR + PT_Y)
        mov edx, eax
        cmp edx, ecx
        cmovg edx, ecx
        cmp eax, ecx
        cmovl eax, ecx
        inc eax
        mov dword ptr [rsp + CV_T + RC_T], edx
        mov dword ptr [rsp + CV_T + RC_B], eax
        lea rcx, [rbx + VIS_BRIGHT]
        lea rdx, [rsp + CV_T]
        lea r8, [rsp + CV_CL]
        call ovp_isect
        jmp 3f
2:      RCOPY([rbx+VIS_BRIGHT], Ov(OV_HL))
3:      mov rcx, rbx
        call place_label
        cmp byte ptr Ov(OV_PIXELS), 0           /* it shows pixels: not before they are in memory */
        je .Lcv_ret
        mov rcx, rbx
        call place_magnifier
        jmp .Lcv_ret
.Lcv_picker:                            /* the whole screen stays bright: the color is the subject */
        RCOPY([rbx+VIS_BRIGHT], [rsp+CV_CL])
        cmp byte ptr Ov(OV_PIXELS), 0
        je .Lcv_ret
        mov rcx, rbx
        call place_magnifier
        jmp .Lcv_ret
.Lcv_ruler:                             /* the whole screen stays bright: the line is the subject */
        RCOPY([rbx+VIS_BRIGHT], [rsp+CV_CL])
        cmp byte ptr Ov(OV_PIXELS), 0
        je .Lcv_ret
        mov rcx, rbx
        call place_ruler_label
        mov rcx, rbx
        call place_magnifier
        mov rcx, rbx
        call ruler_bounds
        jmp .Lcv_ret
.Lcv_edit:
        RCOPY([rbx+VIS_BRIGHT], Ov(OV_SEL))
        cmp byte ptr [rip + ov_picture], 0
        sete byte ptr [rbx + VIS_HANDLES]       /* a given picture is not resized */
        mov rcx, rbx
        call place_label
        mov rcx, rbx
        call place_toolbar
        cmp byte ptr Ov(OV_STYLE_PICK), 0
        jne .Lcv_edit_mag
        mov rcx, rbx
        call edit_picker_on
        test eax, eax
        jz .Lcv_not_sample
.Lcv_edit_mag:
        mov rcx, rbx
        call place_magnifier
.Lcv_not_sample:
        xorps xmm0, xmm0
        movdqu xmmword ptr [rsp + CV_A], xmm0
        movdqu xmmword ptr [rsp + CV_PB], xmm0
        cmp byte ptr Ov(OV_HAS_ACT), 0
        je 4f
        lea rcx, [rsp + CV_A]
        lea rdx, Ov(OV_ACT)
        call anno_bounds
4:      cmp byte ptr Ov(OV_TE_ON), 0
        je 5f
        lea rcx, [rsp + CV_T]
        call ov_number_te_bounds
        test al, al
        jnz 41f
        lea rcx, [rsp + CV_T]
        mov rdx, qword ptr Ov(OV_TE_BUF)
        mov r8d, dword ptr Ov(OV_TE_LEN)
        mov r9, qword ptr Ov(OV_TE_POS)
        movzx eax, byte ptr Ov(OV_TE_STYLE)
        and eax, TEXT_STYLE_MASK
        shl eax, TEXT_STYLE_SHIFT
        movzx r10d, word ptr Ov(OV_TE_FONT)
        and r10d, TEXT_FONT_MASK
        shl r10d, TEXT_FONT_SHIFT
        or eax, r10d
        mov r10d, dword ptr Ov(OV_TE_PX)
        and r10d, TEXT_PX_MASK
        or eax, r10d
        mov dword ptr [rsp + 32], eax
        mov qword ptr [rsp + 40], 0
        mov qword ptr [rsp + 48], 0
        call text_box
        lea rcx, [rsp + CV_T]
        mov rdx, rcx
        mov r8d, dword ptr [rip + ovp_st + ST_S4]
        mov eax, dword ptr Ov(OV_TE_PX)
        mov r10d, eax
        sar r10d, 31
        shr r10d, 30
        add eax, r10d
        sar eax, 2
        cmp r8d, eax
        cmovl r8d, eax
        add r8d, 2
        call ovp_inflate
41:     lea rcx, [rsp + CV_A]
        mov rdx, rcx
        lea r8, [rsp + CV_T]
        call ovp_union
5:      movsxd rdx, dword ptr Ov(OV_PICK)
        test edx, edx
        js 6f
        imul rdx, rdx, AN_BYTES
        add rdx, qword ptr Ov(OV_ANN)
        lea rcx, [rsp + CV_PB]
        call anno_bounds
        lea rcx, [rsp + CV_A]
        mov rdx, rcx
        lea r8, [rsp + CV_PB]
        call ovp_union
6:      cmp byte ptr [rip + ov_live_text_sel], 0
        je 60f
        lea rcx, [rsp + CV_T]
        call ov_live_text_bounds
        lea rcx, [rsp + CV_A]
        mov rdx, rcx
        lea r8, [rsp + CV_T]
        call ovp_union
60:     lea rcx, [rbx + VIS_ACT]                /* act = isect(a, sel) */
        lea rdx, [rsp + CV_A]
        lea r8, Ov(OV_SEL)
        call ovp_isect
        lea rcx, [rsp + CV_PB]                  /* pick_deco(): handles may stick out */
        mov rdx, rcx
        mov r8d, dword ptr [rip + ovp_st + ST_HS]
        add r8d, dword ptr [rip + ovp_st + ST_S4]
        call ovp_inflate
        lea rcx, [rsp + CV_PB]
        mov rdx, rcx
        lea r8, [rsp + CV_CL]
        call ovp_isect
        lea rcx, [rbx + VIS_ACT]
        mov rdx, rcx
        lea r8, [rsp + CV_PB]
        call ovp_union
        lea rcx, [rsp + CV_PB]
        call ov_preview_bounds
        JEMPTY(rsp + CV_PB, 61f)
        lea rcx, [rsp + CV_PB]
        mov rdx, rcx
        lea r8, [rsp + CV_CL]
        call ovp_isect
        lea rcx, [rbx + VIS_ACT]
        mov rdx, rcx
        lea r8, [rsp + CV_PB]
        call ovp_union
61:     mov eax, dword ptr Ov(OV_ACT_VER)
        mov dword ptr [rbx + VIS_ACT_VER], eax
        mov eax, dword ptr Ov(OV_CANVAS_VER)
        mov dword ptr [rbx + VIS_CANVAS_VER], eax
        cmp byte ptr Ov(OV_CANVAS_OK), 0
        je .Lcv_ret
        RCOPY([rbx+VIS_CRECT], Ov(OV_CRECT))
.Lcv_ret:
        add rsp, 128
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF
