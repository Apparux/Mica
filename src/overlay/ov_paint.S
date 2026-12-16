/* ov_paint.S: capture overlay refresh, DirectComposition part synchronization,
 * and band-by-band WM_PAINT dispatch (refresh, ovp_sync, paint_band, on_paint).
 * Scale table / layout / hit-testing live in ov_paint_layout.S; pixel row kernels,
 * band composition and widget/HUD painters live in ov_paint_widgets.S.
 *
 * In composition mode nothing is repainted or uploaded that only moved: present.S
 * stacks parts that move by their offsets alone, so dragging the selection uploads
 * nothing but the size label. Bottom to top:
 *   - the UI layer: the canvas (all of it, the selection clips it) and, inside the
 *     selection, the live annotations, the text being typed and its caret;
 *   - the frame (four rectangles) and the eight handles (one surface);
 *   - the top layer: the picked annotation's handles;
 *   - the panels, a surface each: the size label and the magnifier (drawn over the
 *     GDI picture of what lies beneath, as they may be translucent), the tool bar,
 *     the property bar and the tooltip.
 * refresh invalidates only what the layers hold and keeps the parts in step
 * (ovp_sync); on_paint paints the layers, and the panels beneath which something
 * changed. */
#include "core/asm.inc"
#include "overlay/ov_layout.inc"
#include "overlay/ov_paint_internal.inc"

/* Windows values used here */
#define W_SIMPLEREGION 2
#define W_COMPLEXREGION 3
#define W_SRCCOPY 0x00CC0020
#define W_DIB_RGB_COLORS 0
#define W_BIH_SIZE 0                    /* BITMAPINFOHEADER */
#define W_BIH_WIDTH 4
#define W_BIH_HEIGHT 8
#define W_BIH_PLANES 12
#define W_BIH_BITCOUNT 14
#define W_SIZEOF_BIH 40
#define PS_RCPAINT 12                   /* PAINTSTRUCT.rcPaint */
#define PS_BYTES 72
#define RGN_NCOUNT 8                    /* RGNDATAHEADER.nCount */
#define RGN_BUFFER 32                   /* RGNDATA.Buffer */
#define RGN_MAXRECTS 128                /* more: paint the bounding box */
#define RGN_BUFBYTES (RGN_BUFFER + RGN_MAXRECTS * 16)
/* present.h parts */
#define PR_TOP 0
#define PR_LABEL 1
#define PR_HANDLE 6

/* what each pass draws */
#define D_ANNOS 1                       /* the live annotations and the text editor */
#define D_FRAME 2
#define D_PICK 4
#define D_LABEL 8
#define D_PANEL 16                      /* the magnifier (selecting) or the bars (editing) */
#define D_HANDLE 32
#define D_FIX_UI 64                     /* opaque: the canvas and the live annotations */
#define D_FIX_ALL 128                   /* opaque: the whole band */
#define D_GDI (D_ANNOS | D_FRAME | D_PICK | D_LABEL | D_PANEL)

/* the parts shown, as ovp_sync left them (.Lsh) */
#define SH_GEN 0                        /* the pr_gen they belong to */
#define SH_PIX 4                        /* O.pixels when the panels were drawn */
#define SH_HN 5                         /* handles shown: 0 or 8 */
#define SH_CLIPOK 6                     /* SH_CLIP is the UI layer's clip */
#define SH_L1CLEAN 7                    /* the UI layer holds nothing at all */
#define SH_PHASE 8
#define SH_HS 12                        /* the size the handle surface was drawn at, 0: none */
#define SH_FRAME 16                     /* RECT[4] */
#define SH_HPOS 80                      /* POINT[8] */
#define SH_CLIP 144
#define SH_PEND 160                     /* where the top layer must still be cleared */
#define SH_A 176                        /* the live area (unclipped) at the last refresh */
#define SH_PD 192                       /* the picked annotation's handles' area, likewise */
#define SH_OK 208                       /* byte[5] by panel: its surface holds its picture */
#define SH_DIRTY 213                    /* byte[5]: what lies beneath it changed */
#define SH_ON 218                       /* byte[5]: shown */
#define SH_NANN 224                     /* O.nann and O.nops at the last refresh */
#define SH_NOPS 228
#define SH_VIS 232                      /* the Visual they show */
#define SH_BYTES (SH_VIS + VIS_BYTES)

/* ---- constant data ------------------------------------------------------------------ */

        .section .rdata$ov_paint,"dr"
        .balign 4
.Lf_1_75:       .long 0x3FE00000                /* 1.75f */
.Lf_6:          .long 0x40C00000                /* 6.0f */
/* by pass: what it draws */
.Lpass_bits:
        .byte D_ANNOS | D_FIX_UI                                        /* PASS_UI */
        .byte D_PICK                                                    /* PASS_TOP */
        .byte D_LABEL                                                   /* PASS_LABEL */
        .byte D_PANEL                                                   /* PASS_MAG */
        .byte D_PANEL                                                   /* PASS_BAR */
        .byte D_PANEL                                                   /* PASS_TIP */
        .byte D_HANDLE                                                  /* PASS_HANDLE */
/* by panel (label, magnifier, tool bar, property bar, tooltip): its rect in a Visual,
 * its pass */
        .balign 2
.Lpanel_off: .short VIS_LABEL, VIS_MAG, VIS_TB, VIS_PB, VIS_TIP
.Lpanel_pass: .byte PASS_LABEL, PASS_MAG, PASS_BAR, PASS_BAR, PASS_TIP

/* ---- state of this part -------------------------------------------------------------- */

        .section .bss$ov_paint,"bw"
        .balign 16
.Lclipped:      .space 1                /* band_clip ran since the band DC's clip was last reset */
        .globl ovp_pass
ovp_pass:
.Lpass:         .space 1                /* composition mode: PASS_* of the band being painted */
.Lsent:         .space 1                /* refresh changed what is shown: a commit is due */
        .balign 16
.Lsh:           .space (SH_BYTES + 15) & ~15    /* sh_check clears it 16 bytes at a time */

/* InvalidateRect(O.hwnd, rcx, FALSE) unless the rect is empty (inv() of ov_base) */
SFUNC inv_rect
        ALLOC 40
        ENDPROLOG
        mov eax, dword ptr [rcx + RC_R]
        cmp eax, dword ptr [rcx + RC_L]
        jle 1f
        mov eax, dword ptr [rcx + RC_B]
        cmp eax, dword ptr [rcx + RC_T]
        jle 1f
        mov rdx, rcx
        mov rcx, qword ptr Ov(OV_HWND)
        xor r8d, r8d
        API InvalidateRect
1:      add rsp, 40
        ret
ENDF

/* ---- refresh ------------------------------------------------------------------------------ */

/* rcx = 4 RECTs: the ring of width 2d around the edges of [rdx] (inv_ring's rects), all
 * zero when [rdx] is empty. r8d = d. Leaf; clobbers rax, rdx, r9-r11. */
SFUNC ring4
        ENDPROLOG
        mov eax, dword ptr [rdx + RC_L]
        mov r9d, dword ptr [rdx + RC_T]
        mov r10d, dword ptr [rdx + RC_R]
        mov r11d, dword ptr [rdx + RC_B]
        cmp r10d, eax
        jle 1f
        cmp r11d, r9d
        jle 1f
        mov edx, eax
        sub edx, r8d                            /* l - d */
        mov dword ptr [rcx + 0 + RC_L], edx
        mov dword ptr [rcx + 16 + RC_L], edx
        mov dword ptr [rcx + 32 + RC_L], edx
        lea edx, [rax + r8]                     /* l + d */
        mov dword ptr [rcx + 32 + RC_R], edx
        mov edx, r9d
        sub edx, r8d                            /* t - d */
        mov dword ptr [rcx + 0 + RC_T], edx
        mov dword ptr [rcx + 32 + RC_T], edx
        mov dword ptr [rcx + 48 + RC_T], edx
        lea edx, [r9 + r8]                      /* t + d */
        mov dword ptr [rcx + 0 + RC_B], edx
        mov edx, r10d
        sub edx, r8d                            /* r - d */
        mov dword ptr [rcx + 48 + RC_L], edx
        lea edx, [r10 + r8]                     /* r + d */
        mov dword ptr [rcx + 0 + RC_R], edx
        mov dword ptr [rcx + 16 + RC_R], edx
        mov dword ptr [rcx + 48 + RC_R], edx
        mov edx, r11d
        sub edx, r8d                            /* b - d */
        mov dword ptr [rcx + 16 + RC_T], edx
        lea edx, [r11 + r8]                     /* b + d */
        mov dword ptr [rcx + 16 + RC_B], edx
        mov dword ptr [rcx + 32 + RC_B], edx
        mov dword ptr [rcx + 48 + RC_B], edx
        ret
1:      xorps xmm0, xmm0
        movdqu xmmword ptr [rcx], xmm0
        movdqu xmmword ptr [rcx + 16], xmm0
        movdqu xmmword ptr [rcx + 32], xmm0
        movdqu xmmword ptr [rcx + 48], xmm0
        ret
ENDF

/* [rdx] minus [r8] as up to 4 disjoint RECTs written at rcx; rax = past the last.
 * Nothing when [rdx] is empty. Clobbers rcx, rdx, r8-r11. */
SFUNC rect_sub
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        ENDPROLOG
        mov rax, rcx
        mov ebx, dword ptr [rdx + RC_L]
        mov esi, dword ptr [rdx + RC_T]
        mov edi, dword ptr [rdx + RC_R]
        mov r12d, dword ptr [rdx + RC_B]
        cmp edi, ebx
        jle 9f
        cmp r12d, esi
        jle 9f
        mov r9d, dword ptr [r8 + RC_L]          /* the intersection */
        cmp r9d, ebx
        cmovl r9d, ebx
        mov r10d, dword ptr [r8 + RC_T]
        cmp r10d, esi
        cmovl r10d, esi
        mov r11d, dword ptr [r8 + RC_R]
        cmp r11d, edi
        cmovg r11d, edi
        mov ecx, dword ptr [r8 + RC_B]
        cmp ecx, r12d
        cmovg ecx, r12d
        cmp r11d, r9d
        jle 8f
        cmp ecx, r10d
        jle 8f
        cmp r10d, esi                           /* above it */
        jle 1f
        mov dword ptr [rax + RC_L], ebx
        mov dword ptr [rax + RC_T], esi
        mov dword ptr [rax + RC_R], edi
        mov dword ptr [rax + RC_B], r10d
        add rax, 16
1:      cmp ecx, r12d                           /* below */
        jge 2f
        mov dword ptr [rax + RC_L], ebx
        mov dword ptr [rax + RC_T], ecx
        mov dword ptr [rax + RC_R], edi
        mov dword ptr [rax + RC_B], r12d
        add rax, 16
2:      cmp r9d, ebx                            /* left */
        jle 3f
        mov dword ptr [rax + RC_L], ebx
        mov dword ptr [rax + RC_T], r10d
        mov dword ptr [rax + RC_R], r9d
        mov dword ptr [rax + RC_B], ecx
        add rax, 16
3:      cmp r11d, edi                           /* right */
        jge 9f
        mov dword ptr [rax + RC_L], r11d
        mov dword ptr [rax + RC_T], r10d
        mov dword ptr [rax + RC_R], edi
        mov dword ptr [rax + RC_B], ecx
        add rax, 16
        jmp 9f
8:      mov dword ptr [rax + RC_L], ebx         /* disjoint: all of it */
        mov dword ptr [rax + RC_T], esi
        mov dword ptr [rax + RC_R], edi
        mov dword ptr [rax + RC_B], r12d
        add rax, 16
9:      pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* eax = 1 if [rdx] lies inside one of the 8 RECTs at rcx. Leaf; clobbers rcx, r8-r11. */
SFUNC covered
        ENDPROLOG
        mov r8d, dword ptr [rdx + RC_L]
        mov r9d, dword ptr [rdx + RC_T]
        mov r10d, dword ptr [rdx + RC_R]
        mov r11d, dword ptr [rdx + RC_B]
        mov eax, 8
1:      cmp r8d, dword ptr [rcx + RC_L]
        jl 2f
        cmp r9d, dword ptr [rcx + RC_T]
        jl 2f
        cmp r10d, dword ptr [rcx + RC_R]
        jg 2f
        cmp r11d, dword ptr [rcx + RC_B]
        jg 2f
        mov eax, 1
        ret
2:      add rcx, 16
        dec eax
        jnz 1b
        xor eax, eax
        ret
ENDF

/* rax = what toolbar item ecx looks like under tb_key rdx (equal values: equal pixels,
 * for the same bars). Leaf; clobbers r8-r11. */
        .if B_UNDO + 4 != 24 || B_REDO + 4 != 25 || B_FRONT + 4 != 33 || B_BACK + 4 != 34
        .error "the key bits of undo, redo, front and back are their ids + 4"
        .endif
SFUNC item_look
        ENDPROLOG
        cmp ecx, B_SAMPLE
        jae .Lil_style
        xor r8d, r8d                            /* active */
        mov eax, edx
        and eax, 15                             /* O.tool */
        lea r9d, [rcx - T_RECT]
        cmp r9d, T_LAST - T_RECT
        ja 2f
        cmp ecx, eax
        jne 2f
        mov r8d, 1
2:      xor r9d, r9d                            /* disabled: undo, redo, front, back without their bit, id + 4 */
        lea eax, [rcx - B_UNDO]
        cmp eax, B_BACK - B_UNDO
        ja 10f
        mov r10d, 1 << (B_UNDO - B_UNDO) | 1 << (B_REDO - B_UNDO) | 1 << (B_FRONT - B_UNDO) | 1 << (B_BACK - B_UNDO)
        bt r10d, eax
        jnc 10f
        lea eax, [rcx + 4]
        bt rdx, rax
        setnc r9b
10:     xor r10d, r10d                          /* background: none, active, hover, pressed */
        test r8d, r8d
        jz 5f
        mov r10d, 1
        jmp 6f
5:      test r9d, r9d
        jnz 6f
        mov rax, rdx
        shr rax, 10
        and eax, 0x7F
        cmp ecx, eax
        jne 6f
        mov r10d, 2
        mov rax, rdx
        shr rax, 17
        and eax, 0x7F
        cmp ecx, eax
        jne 6f
#if OVP_BREAK != 2 /* broken: a pressed button looks like a hovered one */
        mov r10d, 3
#endif
6:      lea eax, [r10 + r9*4]
        lea eax, [rax + r8*8]
        lea r11d, [rcx - B_SIZE]
        cmp r11d, 2
        jbe .Lil_style
        ret
.Lil_style:                              /* styles and swatches depend on the high key bits */
        mov rax, rdx
        ret
ENDF

/* void refresh(void): diff the new visual state against the painted one and
 * invalidate what changed (composition mode: refresh_dc) */
#define RF_N 32
#define RF_RING 288
#define RF_PIECE 416
#define RF_CU 544
#define RF_TMP 560
#define RF_SCH 576
#define RF_ITEMS 592
#define RF_MASK (RF_ITEMS + BAR_ITEMS_BYTES)
HFUNC refresh, 32
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        ALLOC RF_MASK + 128
        ENDPROLOG
        cmp byte ptr Ov(OV_ACTIVE), 0
        je .Lrf_ret
        cmp dword ptr Ov(OV_BLUR_STACK), 0
        je 8f
        mov eax, dword ptr Ov(OV_ACT_VER)
        cmp eax, dword ptr Ov(OV_BLUR_STACK_VER)
        je 8f
        call canvas_rebuild
8:      cmp byte ptr [rip + ocr_panel_on], 0    /* the text panel shows: it follows the selection */
        je .Lrf_nopanel
        call ocr_follow
.Lrf_nopanel:
        cmp byte ptr Ov(OV_DC), 0
        je 0f
        call refresh_dc
        jmp .Lrf_ret
0:      ST_ENSURE
        lea rcx, [rsp + RF_N]
        call compute_visual
        lea rbx, Ov(OV_VIS)                     /* o: what is painted */
        movss xmm0, dword ptr [rsp + RF_N + VIS_S]
        ucomiss xmm0, dword ptr [rbx + VIS_S]
        setne al
        setp cl
        or al, cl
        mov byte ptr [rsp + RF_SCH], al         /* the scale changed */
        test al, al
        jz 1f
        mov rcx, qword ptr Ov(OV_HWND)          /* all of it */
        xor edx, edx
        xor r8d, r8d
        API InvalidateRect
        jmp .Lrf_store
1:      mov r12d, dword ptr [rip + ovp_st + ST_RING]      /* the old ring was drawn at the old scale */
        cmp byte ptr [rsp + RF_SCH], 0
        je 2f
        lea r12d, [r12 + r12 + 8]
2:      REQ([rsp+RF_N+VIS_BRIGHT], [rbx+VIS_BRIGHT])
        jne 3f
        mov al, byte ptr [rsp + RF_N + VIS_HANDLES]
        cmp al, byte ptr [rbx + VIS_HANDLES]
        jne 3f
        cmp byte ptr [rsp + RF_SCH], 0
        je .Lrf_label
3:      lea rcx, [rsp + RF_RING]                /* the frame rings, old and new */
        lea rdx, [rbx + VIS_BRIGHT]
        mov r8d, r12d
        call ring4
        lea rcx, [rsp + RF_RING + 64]
        lea rdx, [rsp + RF_N + VIS_BRIGHT]
        mov r8d, r12d
        call ring4
        lea rcx, [rsp + RF_PIECE]               /* old XOR new, as rectangles */
        lea rdx, [rbx + VIS_BRIGHT]
        lea r8, [rsp + RF_N + VIS_BRIGHT]
        call rect_sub
        mov rcx, rax
        lea rdx, [rsp + RF_N + VIS_BRIGHT]
        lea r8, [rbx + VIS_BRIGHT]
        call rect_sub
        mov r13, rax
        /* all of the change, clipped to the screen */
        mov qword ptr [rsp + RF_MASK], 0
        mov eax, dword ptr Ov(OV_SHOT + SHOT_VW)
        mov dword ptr [rsp + RF_MASK + RC_R], eax
        mov eax, dword ptr Ov(OV_SHOT + SHOT_VH)
        mov dword ptr [rsp + RF_MASK + RC_B], eax
        mov r15d, 16                            /* masks * 16 */
        lea r14, [rsp + RF_PIECE]
6:      cmp r14, r13
        jae 9f
        xor esi, esi
7:      lea rcx, [rsp + RF_TMP]
        mov rdx, r14
        lea r8, [rsp + RF_MASK + rsi]
        call ovp_isect
        JEMPTY(rsp + RF_TMP, 71f)
        lea rcx, [rsp + RF_RING]                /* inside a ring part: repainted anyway */
        lea rdx, [rsp + RF_TMP]
        call covered
        test eax, eax
        jnz 71f
        lea rcx, [rsp + RF_TMP]
        call inv_rect
71:     add esi, 16
        cmp esi, r15d
        jb 7b
        add r14, 16
        jmp 6b
9:      xor r14d, r14d                          /* each side: old and new merged when they overlap */
10:     lea rsi, [rsp + RF_RING + r14]
        lea rdi, [rsp + RF_RING + 64 + r14]
        JEMPTY(rsi, 11f)
        JEMPTY(rdi, 11f)
        mov eax, dword ptr [rsi + RC_L]
        mov ecx, dword ptr [rdi + RC_L]
        cmp eax, ecx
        cmovl eax, ecx
        mov ecx, dword ptr [rsi + RC_R]
        mov edx, dword ptr [rdi + RC_R]
        cmp ecx, edx
        cmovg ecx, edx
        cmp ecx, eax
        jle 11f
        mov eax, dword ptr [rsi + RC_T]
        mov ecx, dword ptr [rdi + RC_T]
        cmp eax, ecx
        cmovl eax, ecx
        mov ecx, dword ptr [rsi + RC_B]
        mov edx, dword ptr [rdi + RC_B]
        cmp ecx, edx
        cmovg ecx, edx
        cmp ecx, eax
        jle 11f
        lea rcx, [rsp + RF_TMP]
        mov rdx, rsi
        mov r8, rdi
        call ovp_union
        lea rcx, [rsp + RF_TMP]
        call inv_rect
        jmp 12f
11:     mov rcx, rsi
        call inv_rect
        mov rcx, rdi
        call inv_rect
12:     add r14d, 16
        cmp r14d, 64
        jb 10b
.Lrf_label:
        REQ([rsp+RF_N+VIS_LABEL], [rbx+VIS_LABEL])
        jne 2f
        lea rsi, [rsp + RF_N + VIS_LABEL_TEXT]
        lea rdi, [rbx + VIS_LABEL_TEXT]
        mov ecx, 40
1:      movzx eax, word ptr [rsi]
        cmp ax, word ptr [rdi]
        jne 2f
        test eax, eax
        jz .Lrf_mag
        add rsi, 2
        add rdi, 2
        dec ecx
        jnz 1b
        jmp .Lrf_mag
2:      lea rcx, [rbx + VIS_LABEL]
        call inv_rect
        lea rcx, [rsp + RF_N + VIS_LABEL]
        call inv_rect
.Lrf_mag:
        REQ([rsp+RF_N+VIS_MAG], [rbx+VIS_MAG])
        jne 1f
        mov rax, qword ptr [rsp + RF_N + VIS_MAG_PT]
        cmp rax, qword ptr [rbx + VIS_MAG_PT]
        jne 1f
        mov al, byte ptr [rsp + RF_N + VIS_MAG_HEX]
        cmp al, byte ptr [rbx + VIS_MAG_HEX]
        jne 1f
        mov al, byte ptr [rsp + RF_N + VIS_MAG_HINT]
        cmp al, byte ptr [rbx + VIS_MAG_HINT]
        je .Lrf_tb
1:      lea rcx, [rbx + VIS_MAG]
        call inv_rect
        lea rcx, [rsp + RF_N + VIS_MAG]
        call inv_rect
.Lrf_tb:
        cmp byte ptr [rsp + RF_SCH], 0
        jne .Lrf_tb_all
        REQ([rsp+RF_N+VIS_TB], [rbx+VIS_TB])
        jne .Lrf_tb_all
        REQ([rsp+RF_N+VIS_PB], [rbx+VIS_PB])
        jne .Lrf_tb_all
        /* the bars stay: the tooltip, and the buttons whose look changed */
        REQ([rsp+RF_N+VIS_TIP], [rbx+VIS_TIP])
        jne 1f
        mov rax, qword ptr [rsp + RF_N + VIS_TB_KEY]
        xor rax, qword ptr [rbx + VIS_TB_KEY]
        shr rax, 26
        test eax, 0x7F
        jz 2f
1:      lea rcx, [rbx + VIS_TIP]
        call inv_rect
        lea rcx, [rsp + RF_N + VIS_TIP]
        call inv_rect
2:      mov rax, qword ptr [rsp + RF_N + VIS_TB_KEY]
        cmp rax, qword ptr [rbx + VIS_TB_KEY]
        je .Lrf_act
        lea rcx, [rsp + RF_N]
        lea rdx, [rsp + RF_ITEMS]
        call tb_items
        mov r13d, eax
        lea r14, [rsp + RF_ITEMS]
3:      test r13d, r13d
        jle .Lrf_act
        mov ecx, dword ptr [r14 + ITEM_ID]
        mov rdx, qword ptr [rbx + VIS_TB_KEY]
        call item_look
        mov rsi, rax
        mov ecx, dword ptr [r14 + ITEM_ID]
        mov rdx, qword ptr [rsp + RF_N + VIS_TB_KEY]
        call item_look
        cmp rax, rsi
        je 4f
        lea rcx, [r14 + ITEM_RC]
        call inv_rect
4:      add r14, ITEM_BYTES
        dec r13d
        jmp 3b
.Lrf_tb_all:
        lea rcx, [rbx + VIS_TB]
        call inv_rect
        lea rcx, [rsp + RF_N + VIS_TB]
        call inv_rect
        lea rcx, [rbx + VIS_PB]
        call inv_rect
        lea rcx, [rsp + RF_N + VIS_PB]
        call inv_rect
        lea rcx, [rbx + VIS_TIP]
        call inv_rect
        lea rcx, [rsp + RF_N + VIS_TIP]
        call inv_rect
.Lrf_act:
        REQ([rsp+RF_N+VIS_ACT], [rbx+VIS_ACT])
        jne 1f
        mov eax, dword ptr [rsp + RF_N + VIS_ACT_VER]
        cmp eax, dword ptr [rbx + VIS_ACT_VER]
        je 2f
1:      lea rcx, [rbx + VIS_ACT]
        call inv_rect
        lea rcx, [rsp + RF_N + VIS_ACT]
        call inv_rect
2:      mov eax, dword ptr [rsp + RF_N + VIS_CANVAS_VER]
        cmp eax, dword ptr [rbx + VIS_CANVAS_VER]
        je .Lrf_store
        lea rcx, [rsp + RF_N + VIS_BRIGHT]
        call inv_rect
.Lrf_store:
        xor eax, eax                            /* O.vis = n */
1:      movdqu xmm0, xmmword ptr [rsp + RF_N + rax]
        movdqu xmmword ptr [rbx + rax], xmm0
        add eax, 16
        cmp eax, VIS_BYTES - 8
        jb 1b
        mov rax, qword ptr [rsp + RF_N + VIS_BYTES - 8]
        mov qword ptr [rbx + VIS_BYTES - 8], rax
.Lrf_ret:
        add rsp, RF_MASK + 128
        pop r15
        pop r14
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* ---- composition mode: the parts ------------------------------------------------------- */

/* eax = 1 if the r8d bytes (a multiple of 16) at rcx and rdx are equal. Leaf; clobbers
 * rcx, rdx, r8, xmm0, xmm1. */
SFUNC same16
        ENDPROLOG
1:      movdqu xmm0, xmmword ptr [rcx]
        movdqu xmm1, xmmword ptr [rdx]
        pcmpeqb xmm0, xmm1
        pmovmskb eax, xmm0
        cmp eax, 0xFFFF
        jne 2f
        add rcx, 16
        add rdx, 16
        sub r8d, 16
        jg 1b
        mov eax, 1
        ret
2:      xor eax, eax
        ret
ENDF

/* A new capture (pr_begin changed pr_gen): none of the parts shows anything, the
 * UI layer is empty. Leaf; clobbers rax, rcx, rdx, xmm0. */
SFUNC sh_check
        ENDPROLOG
        mov eax, dword ptr [rip + pr_gen]
        cmp eax, dword ptr [rip + .Lsh + SH_GEN]
        je 9f
        lea rdx, [rip + .Lsh]
        xorps xmm0, xmm0
        xor ecx, ecx
1:      movaps xmmword ptr [rdx + rcx], xmm0
        add ecx, 16
        cmp ecx, SH_BYTES
        jb 1b
        mov dword ptr [rdx + SH_GEN], eax
        mov byte ptr [rdx + SH_L1CLEAN], 1
9:      ret
ENDF

/* live_area(RECT *a, RECT *pd): editing, a = the live annotations' and the text
 * editor's area on the screen, not clipped to the selection, and the picked
 * annotation's handles (compute_visual's act before the selection clips it); pd = the
 * handles' area alone (the top layer's). Both empty while selecting. */
#define LA_T 64
#define LA_PB 80
#define LA_CL 96
SFUNC live_area
        PUSHREG rbx
        PUSHREG rsi
        ALLOC 120                               /* [rsp + 32..56): text_box's stack arguments */
        ENDPROLOG
        mov rbx, rcx
        mov rsi, rdx
        xorps xmm0, xmm0
        movdqu xmmword ptr [rbx], xmm0
        movdqu xmmword ptr [rsi], xmm0
        cmp dword ptr Ov(OV_PHASE), PH_EDIT
        jne 9f
        ST_ENSURE
        xorps xmm0, xmm0
        movdqu xmmword ptr [rsp + LA_PB], xmm0
        mov qword ptr [rsp + LA_CL], 0          /* client rect */
        mov eax, dword ptr Ov(OV_SHOT + SHOT_VW)
        mov dword ptr [rsp + LA_CL + RC_R], eax
        mov eax, dword ptr Ov(OV_SHOT + SHOT_VH)
        mov dword ptr [rsp + LA_CL + RC_B], eax
        cmp byte ptr Ov(OV_HAS_ACT), 0
        je 1f
        mov rcx, rbx
        lea rdx, Ov(OV_ACT)
        call anno_bounds
1:      cmp byte ptr Ov(OV_TE_ON), 0
        je 2f
        lea rcx, [rsp + LA_T]
        call ov_number_te_bounds
        test al, al
        jnz 11f
        lea rcx, [rsp + LA_T]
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
        lea rcx, [rsp + LA_T]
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
11:     mov rcx, rbx
        mov rdx, rbx
        lea r8, [rsp + LA_T]
        call ovp_union
2:      movsxd rdx, dword ptr Ov(OV_PICK)
        test edx, edx
        js 3f
        imul rdx, rdx, AN_BYTES
        add rdx, qword ptr Ov(OV_ANN)
        lea rcx, [rsp + LA_PB]
        call anno_bounds
        mov rcx, rbx
        mov rdx, rbx
        lea r8, [rsp + LA_PB]
        call ovp_union
        mov rcx, rsi                            /* pick_deco(): handles may stick out */
        lea rdx, [rsp + LA_PB]
        mov r8d, dword ptr [rip + ovp_st + ST_HS]
        add r8d, dword ptr [rip + ovp_st + ST_S4]
        call ovp_inflate
        mov rcx, rsi
        mov rdx, rsi
        lea r8, [rsp + LA_CL]
        call ovp_isect
3:      lea rcx, [rsp + LA_PB]
        call ov_preview_bounds
        JEMPTY(rsp + LA_PB, 4f)
        lea rcx, [rsp + LA_PB]
        mov rdx, rcx
        lea r8, [rsp + LA_CL]
        call ovp_isect
        mov rcx, rsi
        mov rdx, rsi
        lea r8, [rsp + LA_PB]
        call ovp_union
4:      cmp byte ptr [rip + ov_live_text_sel], 0
        je 40f
        lea rcx, [rsp + LA_PB]
        call ov_live_text_bounds
        mov rcx, rbx
        mov rdx, rbx
        lea r8, [rsp + LA_PB]
        call ovp_union
40:     mov rcx, rbx
        mov rdx, rbx
        lea r8, [rsp + LA_CL]
        call ovp_isect
        mov rcx, rbx
        mov rdx, rbx
        mov r8, rsi
        call ovp_union
9:      add rsp, 120
        pop rsi
        pop rbx
        ret
ENDF

/* live_x(RECT *x, const RECT *a): a and the annotations above the pick (also drawn
 * live, inside the selection), and all of the canvas while the dim layer is drawn
 * live, on the screen: where the UI layer changes when the selection does */
SFUNC live_x
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ALLOC 64                                /* [rsp + 32]: bounds, [rsp + 48]: client */
        ENDPROLOG
        mov rbx, rcx
        RCOPY([rbx], [rdx])
        mov esi, dword ptr Ov(OV_PICK)
        mov edi, esi
        test edi, edi
        cmovs edi, dword ptr Ov(OV_NANN)        /* the canvas holds those below edi */
        call spot_top
        cmp eax, edi
        jl 0f
        mov rcx, rbx
        mov rdx, rbx
        lea r8, Ov(OV_CRECT)
        call ovp_union
0:      test esi, esi
        js 9f
        inc esi
1:      cmp esi, dword ptr Ov(OV_NANN)
        jge 2f
        movsxd rdx, esi
        imul rdx, rdx, AN_BYTES
        add rdx, qword ptr Ov(OV_ANN)
        lea rcx, [rsp + 32]
        call anno_bounds
        mov rcx, rbx
        mov rdx, rbx
        lea r8, [rsp + 32]
        call ovp_union
        inc esi
        jmp 1b
2:      mov qword ptr [rsp + 48], 0
        mov eax, dword ptr Ov(OV_SHOT + SHOT_VW)
        mov dword ptr [rsp + 48 + RC_R], eax
        mov eax, dword ptr Ov(OV_SHOT + SHOT_VH)
        mov dword ptr [rsp + 48 + RC_B], eax
        mov rcx, rbx
        mov rdx, rbx
        lea r8, [rsp + 48]
        call ovp_isect
9:      add rsp, 64
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* frame_rects(RECT out[4]): O.vis's frame as draw_frame's d_frame draws it, the four
 * sides of a ring border_t() wide around the bright area, clipped to the screen; one
 * rectangle when that is too thin for a hole; all empty when nothing is bright */
SFUNC frame_rects
        PUSHREG rbx
        ALLOC 48                                /* [rsp + 32]: client */
        ENDPROLOG
        mov rbx, rcx
        xorps xmm0, xmm0
        movdqu xmmword ptr [rbx], xmm0
        movdqu xmmword ptr [rbx + 16], xmm0
        movdqu xmmword ptr [rbx + 32], xmm0
        movdqu xmmword ptr [rbx + 48], xmm0
        lea rdx, Ov(OV_VIS + VIS_BRIGHT)
        JEMPTY(rdx, 9f)
        ST_ENSURE
        mov rcx, rbx
        lea rdx, Ov(OV_VIS + VIS_BRIGHT)
        mov r8d, dword ptr [rip + ovp_st + ST_BORDER]
        call ovp_inflate
        mov qword ptr [rsp + 32], 0
        mov eax, dword ptr Ov(OV_SHOT + SHOT_VW)
        mov dword ptr [rsp + 32 + RC_R], eax
        mov eax, dword ptr Ov(OV_SHOT + SHOT_VH)
        mov dword ptr [rsp + 32 + RC_B], eax
        mov rcx, rbx
        mov rdx, rbx
        lea r8, [rsp + 32]
        call ovp_isect
        JEMPTY(rbx, 9f)
        mov ecx, dword ptr [rip + ovp_st + ST_BORDER]     /* t */
        lea edx, [rcx + rcx]
        mov eax, dword ptr [rbx + RC_R]
        sub eax, dword ptr [rbx + RC_L]
        cmp edx, eax
        jge 9f                                  /* too thick for a hole: one fill */
        mov eax, dword ptr [rbx + RC_B]
        sub eax, dword ptr [rbx + RC_T]
        cmp edx, eax
        jge 9f
        mov eax, dword ptr [rbx + RC_L]
        mov r9d, dword ptr [rbx + RC_T]
        mov r10d, dword ptr [rbx + RC_R]
        mov r11d, dword ptr [rbx + RC_B]
        lea edx, [r9 + rcx]                     /* top: l, t, r, t + t */
        mov dword ptr [rbx + RC_B], edx
        mov dword ptr [rbx + 16 + RC_L], eax    /* bottom: l, b - t, r, b */
        mov edx, r11d
        sub edx, ecx
        mov dword ptr [rbx + 16 + RC_T], edx
        mov dword ptr [rbx + 16 + RC_R], r10d
        mov dword ptr [rbx + 16 + RC_B], r11d
        mov dword ptr [rbx + 32 + RC_L], eax    /* left: l, t + t, l + t, b - t */
        lea r8d, [r9 + rcx]
        mov dword ptr [rbx + 32 + RC_T], r8d
        lea r8d, [rax + rcx]
        mov dword ptr [rbx + 32 + RC_R], r8d
        mov dword ptr [rbx + 32 + RC_B], edx
        mov r8d, r10d                           /* right: r - t, t + t, r, b - t */
        sub r8d, ecx
        mov dword ptr [rbx + 48 + RC_L], r8d
        lea r8d, [r9 + rcx]
        mov dword ptr [rbx + 48 + RC_T], r8d
        mov dword ptr [rbx + 48 + RC_R], r10d
        mov dword ptr [rbx + 48 + RC_B], edx
9:      add rsp, 48
        pop rbx
        ret
ENDF

/* handle_pos(POINT out[8]): the handles' top-left corners, as draw_frame places them */
SFUNC handle_pos
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        ALLOC 72                                /* [rsp + 32]: xs[3], [rsp + 48]: ys[3] */
        ENDPROLOG
        mov rbx, rcx
        ST_ENSURE
        mov eax, dword ptr Ov(OV_VIS + VIS_BRIGHT + RC_L)       /* xs = {l, (l + r) / 2, r} */
        mov ecx, dword ptr Ov(OV_VIS + VIS_BRIGHT + RC_R)
        mov dword ptr [rsp + 32], eax
        mov dword ptr [rsp + 40], ecx
        add eax, ecx
        mov edx, eax
        shr edx, 31
        add eax, edx
        sar eax, 1
        mov dword ptr [rsp + 36], eax
        mov eax, dword ptr Ov(OV_VIS + VIS_BRIGHT + RC_T)       /* ys */
        mov ecx, dword ptr Ov(OV_VIS + VIS_BRIGHT + RC_B)
        mov dword ptr [rsp + 48], eax
        mov dword ptr [rsp + 56], ecx
        add eax, ecx
        mov edx, eax
        shr edx, 31
        add eax, edx
        sar eax, 1
        mov dword ptr [rsp + 52], eax
        mov r8d, dword ptr [rip + ovp_st + ST_HS]         /* hs */
        mov r9d, r8d
        shr r9d, 1                              /* hs / 2 */
        mov r10d, dword ptr Ov(OV_SHOT + SHOT_VW)
        sub r10d, r8d                           /* vw - hs */
        mov r11d, dword ptr Ov(OV_SHOT + SHOT_VH)
        sub r11d, r8d
        xor r12d, r12d                          /* 0 */
        xor esi, esi                            /* j */
1:      xor edi, edi                            /* i */
2:      cmp esi, 1
        jne 3f
        cmp edi, 1
        je 4f
3:      mov eax, dword ptr [rsp + rdi*4 + 32]   /* x = CLAMPI(xs[i] - hs / 2, 0, vw - hs) */
        sub eax, r9d
        CLAMP eax, r12d, r10d, ecx
        mov dword ptr [rbx + PT_X], eax
        mov eax, dword ptr [rsp + rsi*4 + 48]   /* y */
        sub eax, r9d
        CLAMP eax, r12d, r11d, ecx
        mov dword ptr [rbx + PT_Y], eax
        add rbx, 8
4:      inc edi
        cmp edi, 3
        jb 2b
        inc esi
        cmp esi, 3
        jb 1b
        add rsp, 72
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* eax = paint_part(int k, const RECT *r, const RECT *sub, int pass): part k of
 * present.h drawn in sub (all of r for a new surface) by pass, in bands */
SFUNC paint_part
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ALLOC 48                                /* [rsp + 32]: the band */
        ENDPROLOG
        mov esi, r9d
        mov rdi, r8
        mov byte ptr [rip + .Lsent], 1
        call pr_part_begin
        test al, al
        jz 9f
        mov byte ptr [rip + .Lpass], sil
        mov ebx, dword ptr [rdi + RC_T]
1:      cmp ebx, dword ptr [rdi + RC_B]
        jge 2f
        mov eax, dword ptr [rdi + RC_L]
        mov dword ptr [rsp + 32 + RC_L], eax
        mov dword ptr [rsp + 32 + RC_T], ebx
        mov eax, dword ptr [rdi + RC_R]
        mov dword ptr [rsp + 32 + RC_R], eax
        lea eax, [rbx + BAND_H]
        cmp eax, dword ptr [rdi + RC_B]
        cmovg eax, dword ptr [rdi + RC_B]
        mov dword ptr [rsp + 32 + RC_B], eax
        xor ecx, ecx
        lea rdx, [rsp + 32]
        call paint_band
        add ebx, BAND_H
        jmp 1b
2:      mov byte ptr [rip + .Lpass], PASS_UI
        call pr_ui_end
        mov eax, 1
        jmp 8f
9:      xor eax, eax
8:      add rsp, 48
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* ovp_sync(void): composition mode, the parts in step with O.vis: the frame, the
 * handles, the UI layer's clip, and the panels, drawn again when their picture or
 * what lies beneath them changed, else only moved */
#define SY_FR 32                                /* RECT[4] */
#define SY_HP 96                                /* POINT[8] */
#define SY_R 160
#define SY_LOOK 176
#define SY_ITEMS 192                            /* storage for both bars */
#define SY_LD (SY_ITEMS + BAR_ITEMS_BYTES)                               /* byte: the label was drawn */
#define SY_FULL (SY_LD + 1)                             /* byte: the panel is drawn whole */
SFUNC ovp_sync
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        ALLOC SY_LD + 16
        ENDPROLOG
        ST_ENSURE
        call sh_check
        lea rbx, Ov(OV_VIS)
        lea r12, [rip + .Lsh]
        /* the frame */
        lea rcx, [rsp + SY_FR]
        call frame_rects
        lea rcx, [rsp + SY_FR]
        lea rdx, [r12 + SH_FRAME]
        mov r8d, 64
        call same16
        test eax, eax
        jnz 1f
        mov byte ptr [rip + .Lsent], 1
        lea rcx, [rsp + SY_FR]
        call pr_frame
        xor eax, eax
2:      movdqu xmm0, xmmword ptr [rsp + rax + SY_FR]
        movdqu xmmword ptr [r12 + rax + SH_FRAME], xmm0
        add eax, 16
        cmp eax, 64
        jb 2b
1:      /* the handles: their surface, once per size, then their places */
        cmp byte ptr [rbx + VIS_HANDLES], 0
        je .Lsy_noh
        lea rdx, [rbx + VIS_BRIGHT]
        JEMPTY(rdx, .Lsy_noh)
        mov eax, dword ptr [rip + ovp_st + ST_HS]
        cmp eax, dword ptr [r12 + SH_HS]
        je 3f
        mov qword ptr [rsp + SY_R], 0
        mov dword ptr [rsp + SY_R + RC_R], eax
        mov dword ptr [rsp + SY_R + RC_B], eax
        mov ecx, PR_HANDLE
        lea rdx, [rsp + SY_R]
        lea r8, [rsp + SY_R]
        mov r9d, PASS_HANDLE
        call paint_part
        mov byte ptr [r12 + SH_HN], 0           /* placed and shown again below */
        mov dword ptr [r12 + SH_HS], 0
        test eax, eax
        jnz 12f
        xor ecx, ecx                            /* no picture: none shown */
        xor edx, edx
        call pr_handles
        jmp .Lsy_clip
12:     mov eax, dword ptr [rip + ovp_st + ST_HS]
        mov dword ptr [r12 + SH_HS], eax
3:      lea rcx, [rsp + SY_HP]
        call handle_pos
        cmp byte ptr [r12 + SH_HN], 8
        jne 4f
        lea rcx, [rsp + SY_HP]
        lea rdx, [r12 + SH_HPOS]
        mov r8d, 64
        call same16
        test eax, eax
        jnz .Lsy_clip
4:      mov byte ptr [rip + .Lsent], 1
        lea rcx, [rsp + SY_HP]
        mov edx, 8
        call pr_handles
        xor eax, eax
5:      movdqu xmm0, xmmword ptr [rsp + rax + SY_HP]
        movdqu xmmword ptr [r12 + rax + SH_HPOS], xmm0
        add eax, 16
        cmp eax, 64
        jb 5b
        mov byte ptr [r12 + SH_HN], 8
        jmp .Lsy_clip
.Lsy_noh:
        cmp byte ptr [r12 + SH_HN], 0
        je .Lsy_clip
        mov byte ptr [rip + .Lsent], 1
        xor ecx, ecx
        xor edx, edx
        call pr_handles
        mov byte ptr [r12 + SH_HN], 0
.Lsy_clip:
        /* the UI layer shows the selection only (selecting, it holds nothing) */
        cmp dword ptr Ov(OV_PHASE), PH_EDIT
        jne .Lsy_panels
        cmp byte ptr [r12 + SH_CLIPOK], 0
        je 6f
        REQ([r12+SH_CLIP], Ov(OV_SEL))
        je .Lsy_panels
6:      RCOPY([r12+SH_CLIP], Ov(OV_SEL))
        mov byte ptr [rip + .Lsent], 1
        lea rcx, [r12 + SH_CLIP]
        call pr_clip
        mov byte ptr [r12 + SH_CLIPOK], 1
.Lsy_panels:
        mov byte ptr [rsp + SY_LD], 0
        xor r13d, r13d                          /* k: label, magnifier, tool bar, property bar, tooltip */
.Lsy_panel:
        lea rax, [rip + .Lpanel_off]
        movzx r14d, word ptr [rax + r13*2]
        lea r15, [rbx + r14]                    /* where O.vis has it */
        lea rsi, [r12 + r14 + SH_VIS]           /* where it is shown */
        JEMPTY(r15, .Lsy_hide)
        mov byte ptr [rsp + SY_FULL], 1
        cmp byte ptr [r12 + r13 + SH_OK], 0
        je .Lsy_draw
        cmp byte ptr [r12 + r13 + SH_DIRTY], 0
        jne .Lsy_draw
        mov eax, dword ptr [r15 + RC_R]         /* the same size at the same scale */
        sub eax, dword ptr [r15 + RC_L]
        mov ecx, dword ptr [rsi + RC_R]
        sub ecx, dword ptr [rsi + RC_L]
        cmp eax, ecx
        jne .Lsy_draw
        mov eax, dword ptr [r15 + RC_B]
        sub eax, dword ptr [r15 + RC_T]
        mov ecx, dword ptr [rsi + RC_B]
        sub ecx, dword ptr [rsi + RC_T]
        cmp eax, ecx
        jne .Lsy_draw
        mov eax, dword ptr [rbx + VIS_S]
        cmp eax, dword ptr [r12 + SH_VIS + VIS_S]
        jne .Lsy_draw
        cmp r13d, 2
        jae .Lsy_opaque
        test r13d, r13d                         /* the label is premultiplied: moving it needs no redraw */
        jz .Lsy_label
        /* the magnifier shows what lies beneath: anywhere else it differs */
        REQ([r15], [rsi])
        jne .Lsy_draw
        REQ([rbx+VIS_BRIGHT], [r12+SH_VIS+VIS_BRIGHT])
        jne .Lsy_draw
        mov al, byte ptr [rbx + VIS_HANDLES]
        cmp al, byte ptr [r12 + SH_VIS + VIS_HANDLES]
        jne .Lsy_draw
        mov al, byte ptr Ov(OV_PIXELS)
        cmp al, byte ptr [r12 + SH_PIX]
        jne .Lsy_draw
        mov eax, dword ptr Ov(OV_PHASE)
        cmp eax, dword ptr [r12 + SH_PHASE]
        jne .Lsy_draw
        jmp 7f
.Lsy_label:
        lea rcx, [rbx + VIS_LABEL_TEXT]         /* the label's text */
        lea rdx, [r12 + SH_VIS + VIS_LABEL_TEXT]
        mov r8d, 80
        call same16
        test eax, eax
        jz .Lsy_draw
        jmp .Lsy_place
7:      cmp byte ptr [rsp + SY_LD], 0           /* the magnifier: over the label (where it is or */
        je 13f                                  /* was), its pixels */
        lea r8, [rbx + VIS_LABEL]
        OVERLAP r15, r8, 14f
        jmp .Lsy_draw
14:     lea r8, [r12 + SH_VIS + VIS_LABEL]
        OVERLAP r15, r8, 13f
        jmp .Lsy_draw
13:     mov rax, qword ptr [rbx + VIS_MAG_PT]
        cmp rax, qword ptr [r12 + SH_VIS + VIS_MAG_PT]
        jne .Lsy_draw
        mov al, byte ptr [rbx + VIS_MAG_HEX]
        cmp al, byte ptr [r12 + SH_VIS + VIS_MAG_HEX]
        jne .Lsy_draw
        mov al, byte ptr [rbx + VIS_MAG_HINT]
        cmp al, byte ptr [r12 + SH_VIS + VIS_MAG_HINT]
        jne .Lsy_draw
        jmp .Lsy_place
.Lsy_opaque:                                    /* the bars and the tooltip: their look only */
        mov rax, qword ptr [rbx + VIS_TB_KEY]
        xor rax, qword ptr [r12 + SH_VIS + VIS_TB_KEY]
        mov rcx, rax
        shr rcx, 26
        and ecx, 0x7F                           /* the tooltip's id */
        cmp r13d, 4
        je 8f
        shl rcx, 26                             /* a bar: anything else, button by button */
        xor rax, rcx
        jz .Lsy_place
        mov byte ptr [rsp + SY_FULL], 0
        jmp .Lsy_draw
8:      test ecx, ecx
        jz .Lsy_place
.Lsy_draw:
        cmp byte ptr [rsp + SY_FULL], 0
        je .Lsy_items
        lea ecx, [r13 + 1]
        mov rdx, r15
        mov r8, r15
        lea rax, [rip + .Lpanel_pass]
        movzx r9d, byte ptr [rax + r13]
        call paint_part
        mov byte ptr [r12 + r13 + SH_OK], al
        mov byte ptr [r12 + r13 + SH_DIRTY], 0
        test al, al
        jz .Lsy_hide
        test r13d, r13d
        jnz .Lsy_show
        mov byte ptr [rsp + SY_LD], 1
        jmp .Lsy_show
.Lsy_items:                                     /* the buttons of this bar whose look changed */
        mov rcx, rbx
        lea rdx, [rsp + SY_ITEMS]
        call tb_items
        mov edi, eax
        lea r14, [rsp + SY_ITEMS]
9:      test edi, edi
        jle .Lsy_place
        mov eax, dword ptr [r14 + ITEM_RC + RC_L]
        cmp eax, dword ptr [r15 + RC_L]
        jl 10f
        cmp eax, dword ptr [r15 + RC_R]
        jge 10f
        mov eax, dword ptr [r14 + ITEM_RC + RC_T]
        cmp eax, dword ptr [r15 + RC_T]
        jl 10f
        cmp eax, dword ptr [r15 + RC_B]
        jge 10f
        mov ecx, dword ptr [r14 + ITEM_ID]
        mov rdx, qword ptr [r12 + SH_VIS + VIS_TB_KEY]
        call item_look
        mov qword ptr [rsp + SY_LOOK], rax
        mov ecx, dword ptr [r14 + ITEM_ID]
        mov rdx, qword ptr [rbx + VIS_TB_KEY]
        call item_look
        cmp rax, qword ptr [rsp + SY_LOOK]
        je 10f
        lea ecx, [r13 + 1]
        mov rdx, r15
        lea r8, [r14 + ITEM_RC]
        mov r9d, PASS_BAR
        call paint_part
        test eax, eax
        jnz 10f
        mov byte ptr [r12 + r13 + SH_OK], 0     /* a button is missing: all of it next time */
10:     add r14, ITEM_BYTES
        dec edi
        jmp 9b
.Lsy_place:
        cmp byte ptr [r12 + r13 + SH_ON], 0
        je .Lsy_show
        REQ([r15], [rsi])
        je .Lsy_next
.Lsy_show:
        mov byte ptr [rip + .Lsent], 1
        lea ecx, [r13 + 1]
        mov rdx, r15
        call pr_part_at
        mov byte ptr [r12 + r13 + SH_ON], 1
        jmp .Lsy_next
.Lsy_hide:
        mov byte ptr [r12 + r13 + SH_OK], 0     /* drawn again when it reappears */
        mov byte ptr [r12 + r13 + SH_DIRTY], 0
        cmp byte ptr [r12 + r13 + SH_ON], 0
        je .Lsy_next
        xorps xmm0, xmm0
        movdqu xmmword ptr [rsp + SY_R], xmm0
        mov byte ptr [rip + .Lsent], 1
        lea ecx, [r13 + 1]
        lea rdx, [rsp + SY_R]
        call pr_part_at
        mov byte ptr [r12 + r13 + SH_ON], 0
.Lsy_next:
        inc r13d
        cmp r13d, 5
        jb .Lsy_panel
        xor eax, eax                            /* what is shown now */
11:     movdqu xmm0, xmmword ptr [rbx + rax]
        movdqu xmmword ptr [r12 + rax + SH_VIS], xmm0
        add eax, 16
        cmp eax, VIS_BYTES - 8
        jb 11b
        mov rax, qword ptr [rbx + VIS_BYTES - 8]
        mov qword ptr [r12 + SH_VIS + VIS_BYTES - 8], rax
        mov al, byte ptr Ov(OV_PIXELS)
        mov byte ptr [r12 + SH_PIX], al
        mov eax, dword ptr Ov(OV_PHASE)
        mov dword ptr [r12 + SH_PHASE], eax
        add rsp, SY_LD + 16
        pop r15
        pop r14
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* refresh_dc(void): refresh in composition mode. The layers are invalidated only where
 * their pixels change: the UI layer where the live annotations, the text editor or the
 * canvas changed, and where the selection moved over the live parts (the canvas is
 * there in full, the clip follows the selection); the top layer where the pick's
 * handles were and are. Everything else is moved or drawn by ovp_sync. Commits
 * unless a paint is due (on_paint commits then, everything at once). */
#define RD_N 64                                 /* Visual n */
#define RD_A 312
#define RD_PD 328
#define RD_X 344
#define RD_TMP 360
#define RD_PIECE 376                            /* RECT[8] */
#define RD_SCH 504
SFUNC refresh_dc
        PUSHREG rbx
        PUSHREG r13
        PUSHREG r14
        ALLOC 512                               /* [rsp + 32..64): call arguments */
        ENDPROLOG
        ST_ENSURE
        call sh_check
        lea rcx, [rsp + RD_N]
        call compute_visual
        lea rbx, Ov(OV_VIS)                     /* o: what is shown */
        movss xmm0, dword ptr [rsp + RD_N + VIS_S]
        ucomiss xmm0, dword ptr [rbx + VIS_S]
        setne al
        setp cl
        or al, cl
        mov byte ptr [rsp + RD_SCH], al         /* the scale changed */
        lea rcx, [rsp + RD_A]
        lea rdx, [rsp + RD_PD]
        call live_area
        /* the bright area: the dimming; editing, the live parts it now covers or uncovers */
        REQ([rsp+RD_N+VIS_BRIGHT], [rbx+VIS_BRIGHT])
        jne 1f
        mov al, byte ptr [rsp + RD_N + VIS_HANDLES]
        cmp al, byte ptr [rbx + VIS_HANDLES]
        jne 1f
        cmp byte ptr [rsp + RD_SCH], 0
        je .Lrd_live
1:      RCOPY([rsp+RD_TMP], [rsp+RD_N+VIS_BRIGHT])
        mov byte ptr [rip + .Lsent], 1
        lea rcx, [rsp + RD_TMP]
        call pr_dim
#if OVP_BREAK != 4 /* broken: the live parts are not repainted when the selection moves */
        cmp dword ptr Ov(OV_PHASE), PH_EDIT
        jne .Lrd_live
        lea rcx, [rsp + RD_X]
        lea rdx, [rsp + RD_A]
        call live_x
        JEMPTY(rsp + RD_X, .Lrd_live)
        lea rcx, [rsp + RD_PIECE]               /* old XOR new, as rectangles */
        lea rdx, [rbx + VIS_BRIGHT]
        lea r8, [rsp + RD_N + VIS_BRIGHT]
        call rect_sub
        mov rcx, rax
        lea rdx, [rsp + RD_N + VIS_BRIGHT]
        lea r8, [rbx + VIS_BRIGHT]
        call rect_sub
        mov r13, rax
        lea r14, [rsp + RD_PIECE]
2:      cmp r14, r13
        jae .Lrd_live
        lea rcx, [rsp + RD_TMP]
        mov rdx, r14
        lea r8, [rsp + RD_X]
        call ovp_isect
        lea rcx, [rsp + RD_TMP]
        call inv_rect
        add r14, 16
        jmp 2b
#endif
.Lrd_live:
        /* the live annotations and the text editor, unclipped */
        REQ([rsp+RD_A], [rip+.Lsh+SH_A])
        jne 3f
        mov eax, dword ptr [rsp + RD_N + VIS_ACT_VER]
        cmp eax, dword ptr [rbx + VIS_ACT_VER]
        jne 3f
        cmp byte ptr [rsp + RD_SCH], 0
        je .Lrd_pick
3:      lea rcx, [rip + .Lsh + SH_A]
        call inv_rect
        lea rcx, [rsp + RD_A]
        call inv_rect
.Lrd_pick:
        /* the pick's handles (the top layer): the old ones are cleared */
        REQ([rsp+RD_PD], [rip+.Lsh+SH_PD])
        jne 4f
        mov eax, dword ptr [rsp + RD_N + VIS_ACT_VER]
        cmp eax, dword ptr [rbx + VIS_ACT_VER]
        jne 4f
        cmp byte ptr [rsp + RD_SCH], 0
        je .Lrd_canvas
4:      lea rcx, [rip + .Lsh + SH_PD]
        call inv_rect
        lea rcx, [rsp + RD_PD]
        call inv_rect
        lea rcx, [rip + .Lsh + SH_PEND]
        mov rdx, rcx
        lea r8, [rip + .Lsh + SH_PD]
        call ovp_union
.Lrd_canvas:
        /* the canvas, all of it */
        mov eax, dword ptr [rsp + RD_N + VIS_CANVAS_VER]
        cmp eax, dword ptr [rbx + VIS_CANVAS_VER]
        jne 5f
        REQ([rsp+RD_N+VIS_CRECT], [rbx+VIS_CRECT])
        je .Lrd_store
5:      lea rcx, [rbx + VIS_CRECT]
        call inv_rect
        lea rcx, [rsp + RD_N + VIS_CRECT]
        call inv_rect
.Lrd_store:
        /* annotations drawn into the canvas as they came (canvas_add_top: the top one,
         * repainted only inside the selection by its caller): all of each */
        mov r13d, dword ptr Ov(OV_NANN)
        mov eax, dword ptr Ov(OV_NOPS)
#if OVP_BREAK == 5 /* broken: what canvas_add_top drew outside the selection is never painted */
        jmp 10f
#endif
        cmp r13d, dword ptr [rip + .Lsh + SH_NANN]
        jne 8f
        cmp eax, dword ptr [rip + .Lsh + SH_NOPS]
        je 10f
8:      mov dword ptr [rip + .Lsh + SH_NOPS], eax
        mov r14d, dword ptr [rip + .Lsh + SH_NANN]      /* from min(old count, top) on */
        mov dword ptr [rip + .Lsh + SH_NANN], r13d
        lea eax, [r13 - 1]
        cmp r14d, eax
        cmovg r14d, eax
        xor eax, eax
        test r14d, r14d
        cmovs r14d, eax
9:      cmp r14d, r13d
        jge 10f
        movsxd rdx, r14d
        imul rdx, rdx, AN_BYTES
        add rdx, qword ptr Ov(OV_ANN)
        lea rcx, [rsp + RD_TMP]
        call anno_bounds
        lea rcx, [rsp + RD_TMP]
        call inv_rect
        inc r14d
        jmp 9b
10:
        RCOPY([rip+.Lsh+SH_A], [rsp+RD_A])
        RCOPY([rip+.Lsh+SH_PD], [rsp+RD_PD])
        xor eax, eax                            /* O.vis = n */
6:      movdqu xmm0, xmmword ptr [rsp + RD_N + rax]
        movdqu xmmword ptr [rbx + rax], xmm0
        add eax, 16
        cmp eax, VIS_BYTES - 8
        jb 6b
        mov rax, qword ptr [rsp + RD_N + VIS_BYTES - 8]
        mov qword ptr [rbx + VIS_BYTES - 8], rax
        call ovp_sync
        cmp byte ptr [rip + .Lsent], 0          /* nothing new: nothing to commit */
        je 7f
        mov rcx, qword ptr Ov(OV_HWND)
        xor edx, edx
        xor r8d, r8d
        API GetUpdateRect
        test eax, eax
        jnz 7f
        mov byte ptr [rip + .Lsent], 0
        call pr_commit
7:      add rsp, 512
        pop r14
        pop r13
        pop rbx
        ret
ENDF

/* ---- painting ------------------------------------------------------------------------------ */

/* void band_clip(RECT r): the band DC draws inside r only */
FUNC band_clip
        PUSHREG rbx
        ALLOC 48
        ENDPROLOG
        mov rbx, rcx
        mov byte ptr [rip + .Lclipped], 1       /* GDI draws into this band: paint_band flushes and resets */
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        xor edx, edx
        API SelectClipRgn
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        mov edx, dword ptr [rbx + RC_L]
        mov r8d, dword ptr [rbx + RC_T]
        mov r9d, dword ptr [rbx + RC_R]
        mov eax, dword ptr [rbx + RC_B]
        mov dword ptr [rsp + 32], eax
        API IntersectClipRect
        add rsp, 48
        pop rbx
        ret
ENDF

/* compose_base(s, B) for paint_rect: with GDI, not under the bars, which are opaque and
 * drawn over all of their rects afterwards (whenever paint_rect draws the tool bar) */
#define CU_P 32                                 /* B minus the tool bar: up to 4 RECTs */
#define CU_Q 96                                 /* one of them minus the property bar */
SFUNC compose_under
        ENDPROLOG
        jmp compose_base
ENDF

/* void paint_band(HDC hdc, RECT B): paint B (at most BAND_H rows) through the band
 * buffer: blitted to hdc, or uploaded to the composition layer */
HFUNC paint_band, 32
        ENDPROLOG
        mov r8d, dword ptr Ov(OV_BAND + IMG_W)
        jmp paint_rect
ENDF

/* paint_rect(hdc, &B, stride): paint_band with the band buffer used at a given row
 * stride: the band's width (BAND_H rows at most; blitted from the band DC), or the
 * rect's own (more rows for a narrow rect that draws no GDI text, see on_paint;
 * sent with SetDIBitsToDevice). */
#define PB_B 96
#define PB_S 112
#define PB_SC 160
#define PB_SRC 208
#define PB_TMP 256
#define PB_TMP2 272
#define PB_C 288
#define PB_LH 296
#define PB_CS 304
#define PB_BMI 320
SFUNC paint_rect
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        ALLOC 368                               /* [rsp + 32..96): up to 12 call arguments */
        ENDPROLOG
        mov r12, rcx                            /* hdc */
        mov r13d, r8d                           /* stride */
        RCOPY([rsp+PB_B], [rdx])
        ST_ENSURE
        mov rax, qword ptr Ov(OV_BAND + IMG_PX) /* s = {band.px, stride, B.left, B.top, B} */
        mov qword ptr [rsp + PB_S + SURF_PX], rax
        mov dword ptr [rsp + PB_S + SURF_STRIDE], r13d
        mov eax, dword ptr [rsp + PB_B + RC_L]
        mov dword ptr [rsp + PB_S + SURF_OX], eax
        mov eax, dword ptr [rsp + PB_B + RC_T]
        mov dword ptr [rsp + PB_S + SURF_OY], eax
        RCOPY([rsp+PB_S+SURF_CL], [rsp+PB_B])
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        mov edx, dword ptr [rsp + PB_B + RC_L]
        neg edx
        mov r8d, dword ptr [rsp + PB_B + RC_T]
        neg r8d
        xor r9d, r9d
        API SetViewportOrgEx
        mov r14d, D_GDI                         /* what this band draws */
        cmp byte ptr Ov(OV_DC), 0
        je 1f
        movzx eax, byte ptr [rip + .Lpass]
        lea rcx, [rip + .Lpass_bits]
        movzx r14d, byte ptr [rcx + rax]
1:      lea rcx, [rsp + PB_S]
        lea rdx, [rsp + PB_B]
        call compose_under
        cmp dword ptr Ov(OV_PHASE), PH_EDIT
        jne .Lpb_deco
        test r14d, D_ANNOS
        jz .Lpb_deco
        lea rcx, [rsp + PB_CS]
        lea rdx, [rsp + PB_B]
        lea r8, Ov(OV_SEL)
        call ovp_isect
        JEMPTY(rsp + PB_CS, .Lpb_deco)
        cmp byte ptr Ov(OV_HAS_ACT), 0
        jne 1f
        cmp byte ptr Ov(OV_TE_ON), 0
        jne 1f
        cmp dword ptr Ov(OV_PICK), 0
        jge 1f
        cmp byte ptr [rip + ov_live_text_sel], 0
        je .Lpb_deco
1:      RCOPY([rsp+PB_SC], [rsp+PB_S])          /* sc = s, clipped to the selection */
        RCOPY([rsp+PB_SC+16], [rsp+PB_S+16])
        mov rax, qword ptr [rsp + PB_S + 32]
        mov qword ptr [rsp + PB_SC + 32], rax
        RCOPY([rsp+PB_SC+SURF_CL], [rsp+PB_CS])
        cmp byte ptr [rip + ov_live_text_sel], 0
        je .Lpb_after_lt
        lea rcx, [rsp + PB_SC]
        call ov_live_text_draw
.Lpb_after_lt:
        cmp byte ptr Ov(OV_HAS_ACT), 0
        jne .Lpb_clip
        cmp byte ptr Ov(OV_TE_ON), 0
        jne .Lpb_clip
        cmp dword ptr Ov(OV_PICK), 0
        jl .Lpb_deco
.Lpb_clip:
        lea rcx, [rsp + PB_CS]
        call band_clip
        xorps xmm0, xmm0                        /* src: what a mosaic pixelates */
        movdqu xmmword ptr [rsp + PB_SRC], xmm0
        movdqu xmmword ptr [rsp + PB_SRC + 16], xmm0
        mov qword ptr [rsp + PB_SRC + 32], 0
        cmp byte ptr Ov(OV_CANVAS_OK), 0
        je 2f
        lea rcx, [rsp + PB_SRC]
        call canvas_surf
2:      cmp dword ptr Ov(OV_BLUR_STACK), 0
        jne 5f                                  /* these layers are already composited */
        mov esi, dword ptr Ov(OV_PICK)          /* the pick and everything above it */
        test esi, esi
        jns 3f
        mov esi, dword ptr Ov(OV_NANN)
3:      cmp esi, dword ptr Ov(OV_NANN)
        jge 5f
        cmp esi, dword ptr Ov(OV_PICK)
        jne 4f
        lea eax, [rsi + 1]
        cmp eax, dword ptr Ov(OV_TE_EDIT1)      /* the editor shows the text being edited */
        je 6f
4:      movsxd rdi, esi
        imul rdi, rdi, AN_BYTES
        add rdi, qword ptr Ov(OV_ANN)
        cmp dword ptr [rdi + AN_TOOL], T_SPOT   /* the dim layer reaches past its bounds */
        je 8f
        lea rcx, [rsp + PB_TMP]
        mov rdx, rdi
        call anno_bounds
        lea rcx, [rsp + PB_SC]
        lea rdx, [rsp + PB_TMP]
        call touches
        test eax, eax
        jz 6f
8:      mov rcx, rdi
        lea rdx, [rsp + PB_SC]
        mov r8, qword ptr Ov(OV_BAND + IMG_DC)
        lea r9, [rsp + PB_SRC]
        call anno_render
6:      inc esi
        jmp 3b
5:      cmp byte ptr Ov(OV_HAS_ACT), 0
        je 7f
        lea rcx, Ov(OV_ACT)
        lea rdx, [rsp + PB_SC]
        mov r8, qword ptr Ov(OV_BAND + IMG_DC)
        lea r9, [rsp + PB_SRC]
        call anno_render
7:      cmp byte ptr Ov(OV_TE_ON), 0
        je .Lpb_deco
        lea rcx, [rsp + PB_SC]
        mov rdx, qword ptr Ov(OV_BAND + IMG_DC)
        call ov_number_te_draw_chrome
        call ov_te_text_color
        mov dword ptr [rsp + 40], eax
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
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        mov rdx, qword ptr Ov(OV_TE_BUF)
        mov r8d, dword ptr Ov(OV_TE_LEN)
        mov r9, qword ptr Ov(OV_TE_POS)
        call text_draw
        API GdiFlush
        movzx eax, word ptr Ov(OV_TE_CARET)
        cmp ax, word ptr Ov(OV_TE_ANCHOR)
        je 8f
        lea rcx, [rsp + PB_SC]                  /* the selected characters highlighted */
        mov rdx, qword ptr Ov(OV_BAND + IMG_DC)
        call text_sel_paint
8:      lea rcx, [rsp + PB_TMP]
        call ov_number_te_box
        test al, al
        jz 81f
        lea rcx, [rsp + PB_TMP]
        mov rdx, rcx
        mov r8d, dword ptr [rip + ovp_st + ST_S2]
        call ovp_inflate
        jmp 82f
81:     lea rcx, [rsp + PB_TMP]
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
        lea rax, [rsp + PB_C]
        mov qword ptr [rsp + 40], rax
        lea rax, [rsp + PB_LH]
        mov qword ptr [rsp + 48], rax
        call text_box
        lea rcx, [rsp + PB_TMP]
        mov rdx, rcx
        mov r8d, dword ptr [rip + ovp_st + ST_S4]
        call ovp_inflate
82:     lea rcx, [rsp + PB_SC]
        lea rdx, [rsp + PB_TMP]
        xor r8d, r8d
        mov r9d, 0xFFFFFF
        mov eax, dword ptr [rip + ovp_st + ST_S3]
        mov dword ptr [rsp + 32], eax
        call d_dash_frame
        cmp byte ptr Ov(OV_DC), 0               /* the system caret is not composed: draw it */
        je .Lpb_deco
        cmp byte ptr Ov(OV_TE_CARET_OFF), 0
        jne .Lpb_deco
        lea rcx, [rsp + PB_TMP2]
        call caret_rect
        lea rcx, [rsp + PB_SC]
        lea rdx, [rsp + PB_TMP2]
        mov r8d, dword ptr Ov(OV_TE_COLOR)
        call d_fill
.Lpb_deco:
        test r14d, D_FRAME
        jz 1f
        lea rcx, [rsp + PB_S]
        lea rdx, Ov(OV_VIS)
        call draw_frame
1:      test r14d, D_PICK
        jz 2f
        cmp dword ptr Ov(OV_PHASE), PH_EDIT
        jne 2f
        call ov_clip_selection
        test al, al
        jz .Lpb_pick_unclipped
        lea rcx, [rsp + PB_CS]
        lea rdx, [rsp + PB_B]
        lea r8, Ov(OV_SEL)
        call ovp_isect
        JEMPTY(rsp + PB_CS, .Lpb_pick_preview)
        RCOPY([rsp+PB_SC], [rsp+PB_S])
        RCOPY([rsp+PB_SC+16], [rsp+PB_S+16])
        mov rax, qword ptr [rsp + PB_S + 32]
        mov qword ptr [rsp + PB_SC + 32], rax
        RCOPY([rsp+PB_SC+SURF_CL], [rsp+PB_CS])
        lea rcx, [rsp + PB_SC]
        jmp .Lpb_pick_go
.Lpb_pick_unclipped:
        lea rcx, [rsp + PB_S]
.Lpb_pick_go:
        call draw_pick
.Lpb_pick_preview:
        lea rcx, [rsp + PB_S]
        call ov_preview_draw
2:      cmp byte ptr Ov(OV_RULER_ON), 0
        je .Lpb_noruler
        cmp byte ptr Ov(OV_RULER), 0
        je .Lpb_noruler
        cmp byte ptr Ov(OV_DC), 0              /* the ruler is always the GDI surface */
        jne .Lpb_noruler
        cmp dword ptr Ov(OV_PHASE), PH_SELECT
        jne .Lpb_noruler
        lea rcx, [rsp + PB_S]
        lea rdx, Ov(OV_RULER_AX)
        movss xmm2, dword ptr Ov(OV_S)
        call ruler_draw
.Lpb_noruler:
        test r14d, D_LABEL
        jz 3f
        lea rcx, [rsp + PB_S]
        lea rdx, [rsp + PB_B]
        lea r8, Ov(OV_VIS)
        call draw_label
3:      test r14d, D_PANEL
        jz 5f
        lea rcx, [rsp + PB_S]
        lea rdx, [rsp + PB_B]
        lea r8, Ov(OV_VIS)
        cmp byte ptr Ov(OV_DC), 0
        je 4f
        cmp byte ptr [rip + .Lpass], PASS_MAG
        je .Lpb_mag
        call draw_toolbar
        jmp 5f
4:      cmp dword ptr Ov(OV_PHASE), PH_SELECT
        je .Lpb_mag
        call draw_toolbar
        lea r8, Ov(OV_VIS)
        JEMPTY(r8 + VIS_MAG, 5f)
        lea rcx, [rsp + PB_S]
        lea rdx, [rsp + PB_B]
.Lpb_mag:
        call draw_magnifier
5:      test r14d, D_HANDLE                     /* the selection handle, as draw_frame draws it */
        jz 6f
        RCOPY([rsp+PB_TMP], [rsp+PB_B])
        movss xmm0, dword ptr Ov(OV_S)
        movss xmm2, dword ptr [rip + .Lf_6]
        mulss xmm2, xmm0
        movss xmm3, dword ptr [rip + .Lf_1_75]
        mulss xmm3, xmm0
        mov dword ptr [rsp + 32], 0xFFFFFF
        mov dword ptr [rsp + 40], ACCENT
        mov dword ptr [rsp + 48], 1
        lea rcx, [rsp + PB_S]
        lea rdx, [rsp + PB_TMP]
        call ui_handle_draw
        /* GDI drew here only after band_clip (texts, text and number annotations): only
         * then is there anything to flush, and a clip to reset afterwards */
6:      cmp byte ptr [rip + .Lclipped], 0
        je 8f
        API GdiFlush
8:      test r14d, D_FIX_UI                     /* opaque by construction: the canvas, the live parts */
        jz 9f
        cmp byte ptr Ov(OV_CANVAS_OK), 0
        je 10f
        RCOPY([rsp+PB_TMP], Ov(OV_CRECT))
        lea rcx, [rsp + PB_S]
        lea rdx, [rsp + PB_TMP]
        call alpha_fix
10:     lea rcx, [rsp + PB_TMP]
        lea rdx, Ov(OV_VIS + VIS_ACT)
        lea r8, Ov(OV_SEL)
        call ovp_isect
        lea rcx, [rsp + PB_S]
        lea rdx, [rsp + PB_TMP]
        call alpha_fix
9:      test r14d, D_FIX_ALL                    /* the label, the magnifier, the bars */
        jz 4f
        RCOPY([rsp+PB_TMP], [rsp+PB_B])
        lea rcx, [rsp + PB_S]
        lea rdx, [rsp + PB_TMP]
        call alpha_fix
4:      mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        xor edx, edx
        xor r8d, r8d
        xor r9d, r9d
        API SetViewportOrgEx
        cmp byte ptr [rip + .Lclipped], 0
        je 9f
        mov byte ptr [rip + .Lclipped], 0
        mov rcx, qword ptr Ov(OV_BAND + IMG_DC)
        xor edx, edx
        API SelectClipRgn
9:      cmp byte ptr Ov(OV_DC), 0
        je 6f
        RCOPY([rsp+PB_TMP], [rsp+PB_B])
        lea rcx, [rsp + PB_TMP]
        mov rdx, qword ptr Ov(OV_BAND + IMG_PX)
        mov r8d, r13d
        call pr_ui_rows
        jmp 7f
6:      cmp r13d, dword ptr Ov(OV_BAND + IMG_W)
        je 10f
        xorps xmm0, xmm0                        /* a top-down 32bpp DIB, stride = width */
        movdqu xmmword ptr [rsp + PB_BMI], xmm0
        movdqu xmmword ptr [rsp + PB_BMI + 16], xmm0
        movdqu xmmword ptr [rsp + PB_BMI + 28], xmm0
        mov dword ptr [rsp + PB_BMI + W_BIH_SIZE], W_SIZEOF_BIH
        mov dword ptr [rsp + PB_BMI + W_BIH_WIDTH], r13d
        mov eax, dword ptr [rsp + PB_B + RC_B]
        sub eax, dword ptr [rsp + PB_B + RC_T]
        mov dword ptr [rsp + 32], eax           /* h */
        mov dword ptr [rsp + 64], eax           /* lines */
        neg eax
        mov dword ptr [rsp + PB_BMI + W_BIH_HEIGHT], eax
        mov word ptr [rsp + PB_BMI + W_BIH_PLANES], 1
        mov word ptr [rsp + PB_BMI + W_BIH_BITCOUNT], 32
        mov rcx, r12
        mov edx, dword ptr [rsp + PB_B + RC_L]
        mov r8d, dword ptr [rsp + PB_B + RC_T]
        mov r9d, r13d
        mov qword ptr [rsp + 40], 0             /* xSrc, ySrc, first line */
        mov qword ptr [rsp + 48], 0
        mov qword ptr [rsp + 56], 0
        mov rax, qword ptr Ov(OV_BAND + IMG_PX)
        mov qword ptr [rsp + 72], rax
        lea rax, [rsp + PB_BMI]
        mov qword ptr [rsp + 80], rax
        mov qword ptr [rsp + 88], W_DIB_RGB_COLORS
        API SetDIBitsToDevice
        jmp 7f
10:     mov rcx, r12
        mov edx, dword ptr [rsp + PB_B + RC_L]
        mov r8d, dword ptr [rsp + PB_B + RC_T]
        mov r9d, dword ptr [rsp + PB_B + RC_R]
        sub r9d, edx
        mov eax, dword ptr [rsp + PB_B + RC_B]
        sub eax, r8d
        mov dword ptr [rsp + 32], eax
        mov rax, qword ptr Ov(OV_BAND + IMG_DC)
        mov qword ptr [rsp + 40], rax
        mov qword ptr [rsp + 48], 0
        mov qword ptr [rsp + 56], 0
        mov dword ptr [rsp + 64], W_SRCCOPY
        API BitBlt
7:      add rsp, 368
        pop r15
        pop r14
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* eax = rows per band for painting [rcx] at stride = its width, or 0 to paint it in
 * BAND_H bands: only for a rect taller than that, narrow enough to get more rows
 * from the band buffer, and where nothing draws with GDI (texts: the label, the
 * magnifier, the tooltip; the live annotations, which may be text, inside the
 * selection), since GDI draws into the band DC at the band's own stride. Leaf. */
SFUNC tall_rows
        ENDPROLOG
        mov eax, dword ptr [rcx + RC_B]
        sub eax, dword ptr [rcx + RC_T]
        cmp eax, BAND_H
        jle 9f
        mov r8d, dword ptr [rcx + RC_R]
        sub r8d, dword ptr [rcx + RC_L]
        jle 9f
        mov eax, dword ptr Ov(OV_BAND + IMG_W)
        imul eax, dword ptr Ov(OV_BAND + IMG_H)
        xor edx, edx
        div r8d
        cmp eax, BAND_H
        jle 9f
        mov r9d, eax                            /* rows */
        lea r10, Ov(OV_VIS)
        cmp dword ptr Ov(OV_PHASE), PH_EDIT
        jne 2f
        cmp byte ptr Ov(OV_HAS_ACT), 0
        jne 1f
        cmp byte ptr Ov(OV_TE_ON), 0
        jne 1f
        cmp dword ptr Ov(OV_PICK), 0
        jge 1f
        cmp byte ptr [rip + ov_live_text_sel], 0
        je 2f
1:      lea r11, Ov(OV_SEL)
        OVERLAP rcx, r11, 2f
        jmp 9f
2:      lea r11, [r10 + VIS_LABEL]
        OVERLAP rcx, r11, 3f
        jmp 9f
3:      cmp dword ptr Ov(OV_PHASE), PH_EDIT
        jne .Lrows_mag
        lea r11, [r10 + VIS_PB]                 /* size readout text in property bar */
        OVERLAP rcx, r11, 31f
        jmp 9f
31:     lea r11, [r10 + VIS_TIP]                /* draw_toolbar's text */
        OVERLAP rcx, r11, 32f
        jmp 9f
32:
.Lrows_mag:
        lea r11, [r10 + VIS_MAG]                /* draw_magnifier's */
4:      OVERLAP rcx, r11, 5f
        jmp 9f
5:      mov eax, r9d
        ret
9:      xor eax, eax
        ret
ENDF

/* on_paint, composition mode, after the UI layer's rect at rcx: the top layer there,
 * where it holds or held handles (rdx: that area), and the panels over it drawn again */
SFUNC op_extra
        PUSHREG rbx
        PUSHREG rsi
        ALLOC 56                                /* [rsp + 32]: RECT */
        ENDPROLOG
        mov rbx, rcx
        mov rsi, rdx
        lea rcx, [rsp + 32]
        mov rdx, rbx
        lea r8, Ov(OV_VIS + VIS_MAG)
        call ovp_isect
        JEMPTY(rsp + 32, 2f)
        mov byte ptr [rip + .Lsh + SH_DIRTY + 1], 1
2:      lea rcx, [rsp + 32]
        mov rdx, rbx
        mov r8, rsi
        call ovp_isect
        JEMPTY(rsp + 32, 9f)
        mov ecx, PR_TOP
        lea rdx, [rsp + 32]
        lea r8, [rsp + 32]
        mov r9d, PASS_TOP
        call paint_part
9:      add rsp, 56
        pop rsi
        pop rbx
        ret
ENDF

/* void on_paint(HWND hwnd): WM_PAINT, each rectangle of the update region in bands */
#define OP_ONE 32
#define OP_CL 48
#define OP_R 64
#define OP_BAND 80
#define OP_TMP 96
#define OP_PS 112
#define OP_RGN 192
#define OP_L2 2272                              /* the top layer's area to paint */
#define OP_A 2288
HFUNC on_paint, 16
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        ALLOC 2304                              /* [rsp + OP_RGN]: RGNDATA for 128 rects */
        ENDPROLOG
        mov rbx, rcx
        xor ecx, ecx
        xor edx, edx
        xor r8d, r8d
        xor r9d, r9d
        API CreateRectRgn
        mov rsi, rax                            /* rgn */
        mov rcx, rbx
        mov rdx, rsi
        xor r8d, r8d
        API GetUpdateRgn
        mov edi, eax                            /* kind */
        mov rcx, rbx
        lea rdx, [rsp + OP_PS]
        API BeginPaint
        mov r12, rax                            /* hdc */
        cmp byte ptr Ov(OV_ACTIVE), 0
        je .Lop_end
        cmp qword ptr Ov(OV_BAND + IMG_PX), 0
        je .Lop_end
        RCOPY([rsp+OP_ONE], [rsp+OP_PS+PS_RCPAINT])
        lea r13, [rsp + OP_ONE]                 /* rects */
        mov r14d, 1                             /* n */
        cmp byte ptr Ov(OV_DC), 0
        je 1f
        cmp edi, W_SIMPLEREGION
        je 2f
        cmp edi, W_COMPLEXREGION
        jne 1f
2:      mov rcx, rsi                            /* with a caret, BeginPaint reports an empty rcPaint */
        lea rdx, [rsp + OP_ONE]
        API GetRgnBox
1:      cmp edi, W_COMPLEXREGION
        jne 3f
        mov rcx, rsi                            /* more than 128 rects: the bounding box */
        mov edx, RGN_BUFBYTES
        lea r8, [rsp + OP_RGN]
        API GetRegionData
        test eax, eax
        jz 3f
        cmp eax, RGN_BUFBYTES
        ja 3f
        mov eax, dword ptr [rsp + OP_RGN + RGN_NCOUNT]
        cmp eax, RGN_MAXRECTS
        ja 3f
        lea r13, [rsp + OP_RGN + RGN_BUFFER]
        mov r14d, eax
        /* The region comes in y bands: a tall strip is cut wherever another rect
         * starts or ends beside it. Join such pieces again (same left and right, one
         * starting where the other ends): the same area in fewer, taller rects, so
         * fewer bands and fewer composition-surface updates. */
        xor ecx, ecx                            /* i */
10:     cmp ecx, r14d
        jge 3f
        mov eax, ecx
        shl rax, 4
        lea r8, [r13 + rax]                     /* rects[i] */
        lea edx, [rcx + 1]                      /* j */
11:     cmp edx, r14d
        jge 14f
        mov eax, edx
        shl rax, 4
        lea r9, [r13 + rax]                     /* rects[j] */
        mov eax, dword ptr [r9 + RC_T]
        cmp eax, dword ptr [r8 + RC_B]
        jg 14f                                  /* sorted by top: no later rect can follow on */
        jne 13f
        mov eax, dword ptr [r9 + RC_L]
        cmp eax, dword ptr [r8 + RC_L]
        jne 13f
        mov eax, dword ptr [r9 + RC_R]
        cmp eax, dword ptr [r8 + RC_R]
        jne 13f
        mov eax, dword ptr [r9 + RC_B]          /* rects[i] grows down over rects[j] */
        mov dword ptr [r8 + RC_B], eax
        dec r14d                                /* rects[j] goes: the rest moves up */
        mov r10d, edx
12:     cmp r10d, r14d
        jge 11b
        movdqu xmm0, xmmword ptr [r9 + 16]
        movdqu xmmword ptr [r9], xmm0
        add r9, 16
        inc r10d
        jmp 12b
13:     inc edx
        jmp 11b
14:     inc ecx
        jmp 10b
3:      mov qword ptr [rsp + OP_CL], 0          /* client rect */
        mov eax, dword ptr Ov(OV_SHOT + SHOT_VW)
        mov dword ptr [rsp + OP_CL + RC_R], eax
        mov eax, dword ptr Ov(OV_SHOT + SHOT_VH)
        mov dword ptr [rsp + OP_CL + RC_B], eax
        cmp byte ptr Ov(OV_DC), 0
        je .Lop_rect
        call sh_check                           /* composition: the top layer where it has or had handles */
        lea rcx, [rsp + OP_A]
        lea rdx, [rsp + OP_L2]
        call live_area
        lea rcx, [rsp + OP_L2]
        mov rdx, rcx
        lea r8, [rip + .Lsh + SH_PEND]
        call ovp_union
#if OVP_BREAK != 6 /* broken: handles unpicked without a refresh stay on the top layer */
        lea rcx, [rsp + OP_L2]                  /* and where refresh last saw them: unpicked */
        mov rdx, rcx                            /* without a refresh (finish, then the save */
        lea r8, [rip + .Lsh + SH_PD]            /* dialog cancelled), they go now */
        call ovp_union
#endif
.Lop_rect:
        test r14d, r14d
        jle .Lop_commit
        lea rcx, [rsp + OP_R]
        mov rdx, r13
        lea r8, [rsp + OP_CL]
        call ovp_isect
        cmp byte ptr Ov(OV_DC), 0
        je 4f
        cmp dword ptr Ov(OV_PHASE), PH_SELECT   /* selecting, the UI layer may be known empty */
        jne 20f
        cmp byte ptr [rip + .Lsh + SH_L1CLEAN], 0
        jne .Lop_extra
        jmp 21f
20:     mov byte ptr [rip + .Lsh + SH_L1CLEAN], 0
21:     RCOPY([rsp+OP_TMP], [rsp+OP_R])
        lea rcx, [rsp + OP_TMP]
        call pr_ui_begin
        test al, al
        jz .Lop_extra
4:      lea rcx, [rsp + OP_R]                   /* tall and narrow, no GDI text: fewer, taller bands */
        call tall_rows
        test eax, eax
        jnz .Lop_tall
        mov r15d, dword ptr [rsp + OP_R + RC_T]
5:      cmp r15d, dword ptr [rsp + OP_R + RC_B]
        jge 6f
        mov eax, dword ptr [rsp + OP_R + RC_L]
        mov dword ptr [rsp + OP_BAND + RC_L], eax
        mov dword ptr [rsp + OP_BAND + RC_T], r15d
        mov eax, dword ptr [rsp + OP_R + RC_R]
        mov dword ptr [rsp + OP_BAND + RC_R], eax
        lea eax, [r15 + BAND_H]
        cmp eax, dword ptr [rsp + OP_R + RC_B]
        cmovg eax, dword ptr [rsp + OP_R + RC_B]
        mov dword ptr [rsp + OP_BAND + RC_B], eax
        mov rcx, r12
        lea rdx, [rsp + OP_BAND]
        call paint_band
        add r15d, BAND_H
        jmp 5b
6:      cmp byte ptr Ov(OV_DC), 0
        je .Lop_next
        call pr_ui_end
.Lop_extra:
        lea rcx, [rsp + OP_R]
        lea rdx, [rsp + OP_L2]
        call op_extra
        jmp .Lop_next
.Lop_tall:                                      /* eax rows per band, at stride = the rect's width */
        mov dword ptr [rsp + OP_TMP], eax
        mov r15d, dword ptr [rsp + OP_R + RC_T]
7:      cmp r15d, dword ptr [rsp + OP_R + RC_B]
        jge 6b
        mov eax, dword ptr [rsp + OP_R + RC_L]
        mov dword ptr [rsp + OP_BAND + RC_L], eax
        mov dword ptr [rsp + OP_BAND + RC_T], r15d
        mov eax, dword ptr [rsp + OP_R + RC_R]
        mov dword ptr [rsp + OP_BAND + RC_R], eax
        mov eax, r15d
        add eax, dword ptr [rsp + OP_TMP]
        cmp eax, dword ptr [rsp + OP_R + RC_B]
        cmovg eax, dword ptr [rsp + OP_R + RC_B]
        mov dword ptr [rsp + OP_BAND + RC_B], eax
        mov rcx, r12
        lea rdx, [rsp + OP_BAND]
        mov r8d, dword ptr [rsp + OP_R + RC_R]
        sub r8d, dword ptr [rsp + OP_R + RC_L]
        call paint_rect
        add r15d, dword ptr [rsp + OP_TMP]
        jmp 7b
.Lop_next:
        add r13, 16
        dec r14d
        jmp .Lop_rect
.Lop_commit:
        cmp byte ptr Ov(OV_DC), 0
        je .Lop_end
        xorps xmm0, xmm0                        /* the old handles are cleared */
        movups xmmword ptr [rip + .Lsh + SH_PEND], xmm0
        call ovp_sync
        mov byte ptr [rip + .Lsent], 0
        call pr_commit
.Lop_end:
        mov rcx, rbx
        lea rdx, [rsp + OP_PS]
        API EndPaint
        mov rcx, rsi
        API DeleteObject
        add rsp, 2304
        pop r15
        pop r14
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

#ifdef OV_PAINT_TEST
/* the file-local functions, for tracing in tests */
        .section .rdata$ov_paint_test,"dr"
        .balign 8
        .globl ovp_locals
ovp_locals:
        .quad ovp_scale_tab, ovp_cpu, ovp_isect, ovp_union, ovp_inflate, inv_rect, px_copy, px_dim, px_zero
        .quad px_alpha, pix_at, ovp_put_int, tip_text, pb_runs, tx_check, ring4, rect_sub, covered
        .quad item_look, compose_pass, paint_rect, tall_rows, zero_rect, same16, sh_check, live_area
        .quad live_x, frame_rects, handle_pos, paint_part, ovp_sync, refresh_dc, op_extra, compose_under, 0
#endif
