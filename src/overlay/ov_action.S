/* ov_action.S: the capture overlay's state transitions, edge/grab hit testing and
 * cursors, constrained drawing, annotation drawing/drags, and toolbar button dispatch
 * (lifecycle and output live in ov_show.S).
 *
 * What makes it fast: S, client_rect, is_pen and friends are inlined; sel_changed
 * and cursor_for keep their exact HFUNC instruction-cache alignments. */
#include "core/asm.inc"
#include "overlay/ov_layout.inc"

/* ---- Windows values ------------------------------------------------------------------ */
#define W_VK_SHIFT 0x10
#define W_VK_MENU 0x12

#define OV(f) [rip + O + (f)]

/* the code below relies on these neighbours */
.if OV_RUBBER - OV_LDOWN - 1
        .error "ldown and rubber are no longer adjacent bytes"
.endif
.if OV_TIP - OV_HOVER - 4
        .error "hover and tip are no longer adjacent ints"
.endif
.if AN_BYTES - 48
        .error "Anno is no longer 48 bytes"
.endif
.if DR_AGRAB - DR_AMOVE - 1
        .error "DR_AGRAB no longer follows DR_AMOVE"
.endif
.if T_MARKER - T_PEN - 1
        .error "T_MARKER no longer follows T_PEN"
.endif

        .section .rdata$ov_action,"dr"
        .balign 4
.Lf3:   .long 0x40400000                /* 3.0f */
.Lf4:   .long 0x40800000                /* 4.0f */
.Lf7:   .long 0x40E00000                /* 7.0f */
.Lf2_414: .long 0x401A7EFA              /* 2.414f */

/* dst (32-bit register) = S(v) = max(1, lroundf(v * O.s)), v the label of a float.
 * Clobbers xmm0, xmm1. */
.macro SPX dst, v
        movss xmm0, dword ptr [rip + \v]
        mulss xmm0, dword ptr [rip + O + OV_S]
        LROUNDF \dst, xmm0, xmm1
        test \dst, \dst
        jg 98f
        mov \dst, 1
98:
.endm

/* Choosing is over: the session of snap.c ends, if there is one. Asked of the session,
 * not of O.detect: the setting can change while a capture is open. Clobbers the volatile
 * registers. */
.macro SNAP_END
        cmp qword ptr [rip + snap_session], 0
        je 96f
        call snap_end
96:
.endm

/* ZF = the tool in r is the mosaic or the magnifier */
.macro MOSAIC_OR_LENS r
        cmp \r, T_MOSAIC
        je 95f
        cmp \r, T_LENS
95:
.endm

/* ---- state transitions --------------------------------------------------------------- */

/* bool take_sel(const RECT *r): r & client_rect(), unless that is empty, becomes the selection: the choosing
 * ends (its press and drag, the detection, the capture-and-copy key's wish) and the canvas is let go */
SFUNC take_sel
        ALLOC 40
        ENDPROLOG
        xor eax, eax                    /* r & client_rect() */
        mov r8d, dword ptr [rcx + RC_L]
        test r8d, r8d
        cmovl r8d, eax
        mov r9d, dword ptr [rcx + RC_T]
        test r9d, r9d
        cmovl r9d, eax
        mov r10d, dword ptr [rcx + RC_R]
        mov eax, dword ptr OV(OV_SHOT + SHOT_VW)
        cmp r10d, eax
        cmovg r10d, eax
        mov r11d, dword ptr [rcx + RC_B]
        mov eax, dword ptr OV(OV_SHOT + SHOT_VH)
        cmp r11d, eax
        cmovg r11d, eax
        xor eax, eax
        cmp r10d, r8d
        jle .Lts_ret
        cmp r11d, r9d
        jle .Lts_ret
        mov dword ptr OV(OV_PHASE), PH_EDIT
        mov dword ptr OV(OV_SEL + RC_L), r8d
        mov dword ptr OV(OV_SEL + RC_T), r9d
        mov dword ptr OV(OV_SEL + RC_R), r10d
        mov dword ptr OV(OV_SEL + RC_B), r11d
        mov word ptr OV(OV_LDOWN), 0    /* rubber, ldown */
        mov dword ptr OV(OV_DRAG), DR_NONE
        mov byte ptr OV(OV_EXPANDING), 0
        mov byte ptr OV(OV_EXPAND_SKIP), 0
        mov byte ptr [rip + ov_auto_copy], 0
        cmp byte ptr OV(OV_DETECT), DETECT_ELEMENTS
        jne .Lts_snap_end
        cmp byte ptr OV(OV_RECORD), 0
        jne .Lts_snap_end
        cmp byte ptr OV(OV_PICKER), 0
        jne .Lts_snap_end
        cmp byte ptr OV(OV_RULER), 0
        jne .Lts_snap_end
        call ov_quick_mark_enabled
        test al, al
        jnz .Lts_snap_keep
.Lts_snap_end:
        SNAP_END
.Lts_snap_keep:
        call canvas_free
        mov al, 1
.Lts_ret:
        add rsp, 40
        ret
ENDF

/* bool edit_state(const RECT *r): editing with r as the selection, nothing painted yet */
FUNC edit_state
        ALLOC 40
        ENDPROLOG
        call take_sel
        test al, al
        jz .Les_ret
        cmp byte ptr OV(OV_RECORD), 0
        jne .Les_true
        call update_scale
        cmp byte ptr OV(OV_PICKER), 0
        jne .Les_true
        cmp byte ptr OV(OV_RULER), 0
        jne .Les_true
        call ov_style_restore_last_tool
        test eax, eax
        jz .Les_true
        mov dword ptr OV(OV_TOOL), eax
        mov ecx, eax
        call ov_style_on_tool_change
.Les_true:
        mov al, 1
.Les_ret:
        add rsp, 40
        ret
ENDF

/* void enter_edit(const RECT *r): editing begins with r as the selection */
FUNC enter_edit
        ALLOC 40
        ENDPROLOG
        call edit_state
        test al, al
        jz .Lee_ret
        cmp byte ptr OV(OV_RECORD), 0
        jne .Lee_record
        call ov_assist_on_state_change
        add rsp, 40
        jmp refresh
.Lee_record:
        add rsp, 40
        mov ecx, ACT_RECORD
        jmp finish
.Lee_ret:
        add rsp, 40
        ret
ENDF

/* void enter_copy(const RECT *r): r as the selection is copied at once, without editing (the
 * capture-and-copy hotkey, when the mouse lets go of the selection) */
FUNC enter_copy
        ALLOC 40
        ENDPROLOG
        call take_sel
        test al, al
        jz .Lec_ret
        mov ecx, ACT_COPY
        add rsp, 40
        jmp finish
.Lec_ret:
        add rsp, 40
        ret
ENDF

/* void back_to_select(void); a given picture has nothing to choose again: leaves */
FUNC back_to_select
        ALLOC 40
        ENDPROLOG
        cmp byte ptr [rip + ov_picture], 0
        je 1f
        add rsp, 40
        jmp ov_leave
1:
        call ov_popup_hide_all
        call ov_preview_hide
        call ov_quick_mark_cancel
        call ov_assist_reset
        mov byte ptr [rip + ov_esc_down], 0
        xor ecx, ecx
        call text_end
        call annos_reset
        call canvas_free
        mov dword ptr OV(OV_PHASE), PH_SELECT
        mov dword ptr OV(OV_TOOL), T_NONE
        mov dword ptr OV(OV_DRAG), DR_NONE
        mov byte ptr OV(OV_EXPANDING), 0
        mov byte ptr OV(OV_EXPAND_SKIP), 0
        mov qword ptr OV(OV_HOVER), 0   /* hover, tip */
        mov rcx, qword ptr OV(OV_HWND)
        mov edx, TIMER_TIP
        API KillTimer
        call update_scale
        cmp byte ptr OV(OV_DETECT), DETECT_ELEMENTS
        jne 1f
        call snap_begin
1:      call update_chain
        add rsp, 40
        jmp refresh
ENDF

/* void sel_changed(void): the selection moved or changed size. Annotations stay
 * where they are on the screen and the canvas already covers them; but a dim layer
 * reaches as far as the selection, and a mosaic or a magnifier drawn live (picked, or
 * above the pick) reads from the canvas, which must cover its part that is now visible. */
HFUNC sel_changed, 16
        PUSHREG rbx
        PUSHREG rsi
        ALLOC 56
        ENDPROLOG
        cmp dword ptr OV(OV_NANN), 0
        jne 1f
        cmp byte ptr OV(OV_CANVAS_OK), 0
        je 1f
        cmp byte ptr OV(OV_HAS_ACT), 0
        jne 1f
        call canvas_free                /* only the mosaic tool's copy of the old selection */
1:      call spot_top
        test eax, eax
        js 2f
        mov ecx, 2                      /* a dim layer: the canvas reaches past the selection */
        call canvas_cover_sel
2:      mov ebx, dword ptr OV(OV_PICK)
        test ebx, ebx
        jns .Lsc_loop
        mov ebx, dword ptr OV(OV_NANN)
.Lsc_loop:
        cmp ebx, dword ptr OV(OV_NANN)
        jge .Lsc_done
        movsxd rsi, ebx
        imul rsi, rsi, AN_BYTES
        add rsi, qword ptr OV(OV_ANN)
        mov eax, dword ptr [rsi + AN_TOOL]
        MOSAIC_OR_LENS eax
        jne .Lsc_next
        cmp byte ptr OV(OV_CANVAS_OK), 0
        je .Lsc_build
        lea rcx, [rsp + 32]
        mov rdx, rsi
        call anno_bounds
        /* v = bounds & sel & client_rect(); empty counts as covered */
        mov eax, dword ptr [rsp + 32 + RC_L]
        mov ecx, dword ptr OV(OV_SEL + RC_L)
        cmp eax, ecx
        cmovl eax, ecx
        xor ecx, ecx
        cmp eax, ecx
        cmovl eax, ecx
        mov edx, dword ptr [rsp + 32 + RC_T]
        mov ecx, dword ptr OV(OV_SEL + RC_T)
        cmp edx, ecx
        cmovl edx, ecx
        xor ecx, ecx
        cmp edx, ecx
        cmovl edx, ecx
        mov r8d, dword ptr [rsp + 32 + RC_R]
        mov ecx, dword ptr OV(OV_SEL + RC_R)
        cmp r8d, ecx
        cmovg r8d, ecx
        mov ecx, dword ptr OV(OV_SHOT + SHOT_VW)
        cmp r8d, ecx
        cmovg r8d, ecx
        mov r9d, dword ptr [rsp + 32 + RC_B]
        mov ecx, dword ptr OV(OV_SEL + RC_B)
        cmp r9d, ecx
        cmovg r9d, ecx
        mov ecx, dword ptr OV(OV_SHOT + SHOT_VH)
        cmp r9d, ecx
        cmovg r9d, ecx
        cmp r8d, eax
        jle .Lsc_next
        cmp r9d, edx
        jle .Lsc_next
        cmp eax, dword ptr OV(OV_CRECT + RC_L)
        jl .Lsc_build
        cmp edx, dword ptr OV(OV_CRECT + RC_T)
        jl .Lsc_build
        cmp r8d, dword ptr OV(OV_CRECT + RC_R)
        jg .Lsc_build
        cmp r9d, dword ptr OV(OV_CRECT + RC_B)
        jle .Lsc_next
.Lsc_build:
        mov ecx, 1
        call canvas_build
        jmp .Lsc_done
.Lsc_next:
        inc ebx
        jmp .Lsc_loop
.Lsc_done:
        call ov_assist_on_sel_changed
        add rsp, 56
        pop rsi
        pop rbx
        jmp update_scale
ENDF

/* void set_tool(int tool): the same tool again switches it off */
FUNC set_tool
        PUSHREG rbx
        ALLOC 32
        ENDPROLOG
        mov ebx, ecx
        call ov_popup_hide_all
        call ov_preview_hide
        call ov_quick_mark_cancel
        mov byte ptr [rip + ov_esc_down], 0
        mov ecx, 1
        call text_end
        call pick_clear
        xor eax, eax
        cmp dword ptr OV(OV_TOOL), ebx
        cmovne eax, ebx
        mov dword ptr OV(OV_TOOL), eax
        mov ebx, eax
        test eax, eax
        jz 1f
        mov ecx, eax
        call ov_style_set_last_tool
1:      mov ecx, ebx
        call ov_style_on_tool_change
        call ov_assist_on_tool_change
        add rsp, 32
        pop rbx
        ret
ENDF

/* void size_dialog(void): the selection's position and size typed in or picked (main.c, size_ask). Confirmed,
 * it is taken as Ctrl+A takes a monitor: while choosing, editing begins with it; else it is O.sel, which the
 * rest follows (sel_changed), as when a handle is dragged. */
FUNC size_dialog
        ALLOC 56                        /* RECT at 32 */
        ENDPROLOG
        cmp byte ptr [rip + ov_picture], 0
        jne 2f
        call release_capture
        lea rcx, [rsp + 32]
        call size_ask
        test al, al
        jz 2f
        cmp dword ptr OV(OV_PHASE), PH_SELECT
        jne 1f
        lea rcx, [rsp + 32]
        call enter_edit
        jmp 2f
1:      movups xmm0, xmmword ptr [rsp + 32]
        movups xmmword ptr OV(OV_SEL), xmm0
        call sel_changed
        add rsp, 56
        jmp refresh
2:      add rsp, 56
        ret
ENDF

/* int hit_edges(POINT p): the selection's handles, then (without a tool) its edges.
 * A given picture is not resized: none. */
FUNC hit_edges
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ENDPROLOG
        xor eax, eax
        cmp byte ptr [rip + ov_picture], 0
        jne .Lhe_ret
        mov r8, rcx
        shr r8, 32                      /* p.y */
        SPX r9d, .Lf7
        or r9d, 1                       /* handle_sz() */
        shr r9d, 1
        SPX eax, .Lf3
        add r9d, eax                    /* tol = hs / 2 + S(3) */
        /* bit i of esi: |p.x - xs[i]| <= tol, xs = {l, (l + r) / 2, r}; edi: the same in y */
        mov r10d, dword ptr OV(OV_SEL + RC_L)
        mov r11d, dword ptr OV(OV_SEL + RC_R)
        xor esi, esi
        mov eax, ecx
        sub eax, r10d
        mov edx, eax
        neg edx
        cmovs edx, eax
        cmp edx, r9d
        jg 1f
        or esi, 1
1:
        lea eax, [r10 + r11]
        mov edx, eax
        shr edx, 31
        add eax, edx
        sar eax, 1
        neg eax
        add eax, ecx
        mov edx, eax
        neg edx
        cmovs edx, eax
        cmp edx, r9d
        jg 2f
        or esi, 2
2:
        mov eax, ecx
        sub eax, r11d
        mov edx, eax
        neg edx
        cmovs edx, eax
        cmp edx, r9d
        jg 3f
        or esi, 4
3:
        mov r10d, dword ptr OV(OV_SEL + RC_T)
        mov r11d, dword ptr OV(OV_SEL + RC_B)
        xor edi, edi
        mov eax, r8d
        sub eax, r10d
        mov edx, eax
        neg edx
        cmovs edx, eax
        cmp edx, r9d
        jg 4f
        or edi, 1
4:
        lea eax, [r10 + r11]
        mov edx, eax
        shr edx, 31
        add eax, edx
        sar eax, 1
        neg eax
        add eax, r8d
        mov edx, eax
        neg edx
        cmovs edx, eax
        cmp edx, r9d
        jg 5f
        or edi, 2
5:
        mov eax, r8d
        sub eax, r11d
        mov edx, eax
        neg edx
        cmovs edx, eax
        cmp edx, r9d
        jg 6f
        or edi, 4
6:
        /* the first (j, i) in row order, the center excluded: ex = {L, 0, R}, ey = {T, 0, B} */
        test edi, 1
        jz 7f
        mov ebx, EDGE_T
        mov edx, esi
        test edx, edx
        jnz .Lhe_handle
7:
        test edi, 2
        jz 8f
        xor ebx, ebx
        mov edx, esi
        and edx, 5                      /* not the center */
        jnz .Lhe_handle
8:
        test edi, 4
        jz .Lhe_edges
        mov ebx, EDGE_B
        mov edx, esi
        test edx, edx
        jnz .Lhe_handle
        jmp .Lhe_edges
.Lhe_handle:
        mov eax, edx                    /* lowest bit i: 1 -> L, 2 -> 0, 4 -> R */
        neg eax
        and eax, edx
        and eax, 5
        or eax, ebx
        jmp .Lhe_ret
.Lhe_edges:
        xor eax, eax
        cmp dword ptr OV(OV_TOOL), T_NONE
        jne .Lhe_ret
        SPX r9d, .Lf4                   /* t */
        xor eax, eax                    /* e */
        /* iny: top - t <= p.y < bottom + t */
        xor esi, esi
        mov edx, dword ptr OV(OV_SEL + RC_T)
        sub edx, r9d
        cmp r8d, edx
        jl 1f
        mov edx, dword ptr OV(OV_SEL + RC_B)
        add edx, r9d
        cmp r8d, edx
        jge 1f
        mov esi, 1
1:
        xor edi, edi                    /* inx */
        mov edx, dword ptr OV(OV_SEL + RC_L)
        sub edx, r9d
        cmp ecx, edx
        jl 2f
        mov edx, dword ptr OV(OV_SEL + RC_R)
        add edx, r9d
        cmp ecx, edx
        jge 2f
        mov edi, 1
2:
        test esi, esi
        jz 4f
        mov edx, ecx
        sub edx, dword ptr OV(OV_SEL + RC_L)
        mov r10d, edx
        neg r10d
        cmovs r10d, edx
        cmp r10d, r9d
        jg 3f
        or eax, EDGE_L
        jmp 4f
3:
        mov edx, ecx
        sub edx, dword ptr OV(OV_SEL + RC_R)
        mov r10d, edx
        neg r10d
        cmovs r10d, edx
        cmp r10d, r9d
        jg 4f
        or eax, EDGE_R
4:
        test edi, edi
        jz .Lhe_ret
        mov edx, r8d
        sub edx, dword ptr OV(OV_SEL + RC_T)
        mov r10d, edx
        neg r10d
        cmovs r10d, edx
        cmp r10d, r9d
        jg 5f
        or eax, EDGE_T
        jmp .Lhe_ret
5:
        mov edx, r8d
        sub edx, dword ptr OV(OV_SEL + RC_B)
        mov r10d, edx
        neg r10d
        cmovs r10d, edx
        cmp r10d, r9d
        jg .Lhe_ret
        or eax, EDGE_B
.Lhe_ret:
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* int expand_edges(POINT p): EDGE_* bitmask of the selection edges p lies outside,
 * 0 when p is inside O.sel. Leaf. */
FUNC expand_edges
        ENDPROLOG
        xor eax, eax
        cmp ecx, dword ptr OV(OV_SEL + RC_L)
        jge 1f
        or eax, EDGE_L
        jmp 2f
1:      cmp ecx, dword ptr OV(OV_SEL + RC_R)
        jl 2f
        or eax, EDGE_R
2:      shr rcx, 32
        cmp ecx, dword ptr OV(OV_SEL + RC_T)
        jge 3f
        or eax, EDGE_T
        ret
3:      cmp ecx, dword ptr OV(OV_SEL + RC_B)
        jl 4f
        or eax, EDGE_B
4:      ret
ENDF

/* HCURSOR edge_cursor(int e) */
FUNC edge_cursor
        ENDPROLOG
        cmp ecx, GRAB_RADIUS
        je .Lec_horizontal
        test ecx, END_A | END_B | CTRL_A | CTRL_B
        jnz .Lec_move
        mov eax, ecx
        and eax, EDGE_L | EDGE_T
        cmp eax, EDGE_L | EDGE_T
        je .Lec_nwse
        mov eax, ecx
        and eax, EDGE_R | EDGE_B
        cmp eax, EDGE_R | EDGE_B
        je .Lec_nwse
        mov eax, ecx
        and eax, EDGE_R | EDGE_T
        cmp eax, EDGE_R | EDGE_T
        je .Lec_nesw
        mov eax, ecx
        and eax, EDGE_L | EDGE_B
        cmp eax, EDGE_L | EDGE_B
        je .Lec_nesw
        mov rax, qword ptr OV(OV_C_NS)
        test ecx, EDGE_L | EDGE_R
        cmovnz rax, qword ptr OV(OV_C_WE)
        ret
.Lec_horizontal:
        mov rax, qword ptr OV(OV_C_WE)
        ret
.Lec_move:
        mov rax, qword ptr OV(OV_C_MOVE)
        ret
.Lec_nwse:
        mov rax, qword ptr OV(OV_C_NWSE)
        ret
.Lec_nesw:
        mov rax, qword ptr OV(OV_C_NESW)
        ret
ENDF

/* bool grab_hit_outline(const Anno *a, POINT p): hit-test a with a drawing tool active.
 * Solid shapes, non-brush mosaics, magnifiers and highlights are grabbed by their frame
 * outline only (leaving their interior open for drawing); spotlights use anno_hit (border only). */
#define GHO_A 32                        /* Anno copy (48 bytes) */
SFUNC grab_hit_outline
        ALLOC 88
        ENDPROLOG
        mov eax, dword ptr [rcx + AN_TOOL]
        lea r8d, [rax - T_RECT]
        cmp r8d, T_ELLIPSE - T_RECT
        ja .Lgho_solid
        cmp dword ptr [rcx + AN_FILL], SHAPE_SOLID
        jne .Lgho_hit
        movups xmm0, xmmword ptr [rcx]
        movups xmm1, xmmword ptr [rcx + 16]
        movups xmm2, xmmword ptr [rcx + 32]
        lea rcx, [rsp + GHO_A]
        movups xmmword ptr [rcx], xmm0
        movups xmmword ptr [rcx + 16], xmm1
        movups xmmword ptr [rcx + 32], xmm2
        mov dword ptr [rcx + AN_FILL], 0
        jmp .Lgho_hit
.Lgho_solid:
        cmp eax, T_MOSAIC
        jne 1f
        cmp dword ptr [rcx + AN_FILL], MOSAIC_BRUSH
        je .Lgho_hit
        jmp .Lgho_frame
1:      cmp eax, T_MARKER
        jne 2f
        cmp dword ptr [rcx + AN_FILL], MARKER_AREA
        je .Lgho_frame
        jmp .Lgho_hit
2:      cmp eax, T_HIGHLIGHT
        je .Lgho_frame
        cmp eax, T_LENS
        jne .Lgho_hit
.Lgho_frame:
        movups xmm0, xmmword ptr [rcx]          /* frame only: like a rectangle of width 0 */
        movups xmm1, xmmword ptr [rcx + 16]
        movups xmm2, xmmword ptr [rcx + 32]
        lea rcx, [rsp + GHO_A]
        movups xmmword ptr [rcx], xmm0
        movups xmmword ptr [rcx + 16], xmm1
        movups xmmword ptr [rcx + 32], xmm2
        mov dword ptr [rcx + AN_TOOL], T_RECT
        mov dword ptr [rcx + AN_SIZE], 0
        mov dword ptr [rcx + AN_FILL], 0
.Lgho_hit:
        call anno_hit
        add rsp, 88
        ret
ENDF

/* int grab_target(POINT p): which annotation a press at p grabs. With no tool the one
 * under p. Under OV_REEDIT_ON with a non-freehand tool (and Alt not held), any editable
 * non-freehand annotation can be grabbed directly by its outline; freehand tools or
 * OV_REEDIT_OFF / TEXT_ONLY only interact with OV_PICK. */
FUNC grab_target
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ALLOC 32
        ENDPROLOG
        mov rbx, rcx
        call ov_reedit_mode
        cmp eax, OV_REEDIT_NEVER
        je .Lgt_none
        cmp eax, OV_REEDIT_ON
        je .Lgt_on
        cmp dword ptr OV(OV_TOOL), T_NONE
        jne .Lgt_pick_only
        cmp eax, OV_REEDIT_TEXT_ONLY
        jne .Lgt_off_notool
        mov rcx, rbx
        call anno_at
        test eax, eax
        js .Lgt_off_notool
        movsxd rdx, eax
        imul rdx, rdx, AN_BYTES
        add rdx, qword ptr OV(OV_ANN)
        cmp dword ptr [rdx + AN_TOOL], T_TEXT
        je .Lgt_ret
.Lgt_off_notool:
        movsxd rcx, dword ptr OV(OV_PICK)
        test ecx, ecx
        js .Lgt_none
        cmp ebx, dword ptr OV(OV_SEL + RC_L)
        jl .Lgt_none
        cmp ebx, dword ptr OV(OV_SEL + RC_R)
        jge .Lgt_none
        mov rdx, rbx
        shr rdx, 32
        cmp edx, dword ptr OV(OV_SEL + RC_T)
        jl .Lgt_none
        cmp edx, dword ptr OV(OV_SEL + RC_B)
        jge .Lgt_none
        imul rcx, rcx, AN_BYTES
        add rcx, qword ptr OV(OV_ANN)
        mov rdx, rbx
        call anno_hit
        test al, al
        jnz .Lgt_pick
        mov rcx, rbx
        call pick_body_has
        jmp .Lgt_pick
.Lgt_none:
        mov eax, -1
        jmp .Lgt_ret
.Lgt_on:
        cmp dword ptr OV(OV_TOOL), T_NONE
        jne .Lgt_on_tool
        mov rcx, rbx
        call anno_at
        test eax, eax
        jns .Lgt_ret
        mov rcx, rbx
        call pick_body_has
        jmp .Lgt_pick
.Lgt_on_tool:
        cmp ebx, dword ptr OV(OV_SEL + RC_L)    /* only the part in the selection shows */
        jl .Lgt_none
        cmp ebx, dword ptr OV(OV_SEL + RC_R)
        jge .Lgt_none
        mov rdx, rbx
        shr rdx, 32
        cmp edx, dword ptr OV(OV_SEL + RC_T)
        jl .Lgt_none
        cmp edx, dword ptr OV(OV_SEL + RC_B)
        jge .Lgt_none
        call ov_tool_is_freehand
        test al, al
        jnz .Lgt_pick_only
        mov ecx, W_VK_MENU                      /* Alt forces creating a new annotation */
        API GetKeyState
        test ax, ax
        js .Lgt_none
        movsxd rsi, dword ptr OV(OV_NANN)
        dec rsi
        js .Lgt_none
        imul rdi, rsi, AN_BYTES
        add rdi, qword ptr OV(OV_ANN)
.Lgt_scan:
        lea eax, [rsi + 1]
        cmp eax, dword ptr OV(OV_TE_EDIT1)
        je .Lgt_scan_next
        mov eax, dword ptr [rdi + AN_TOOL]
        cmp eax, T_PEN
        je .Lgt_scan_next
        cmp eax, T_MARKER
        jne 2f
        mov eax, dword ptr [rdi + AN_FILL]
        cmp eax, MARKER_SMART
        je .Lgt_scan_next
        cmp eax, MARKER_TEXT
        je .Lgt_scan_next
        jmp 1f
2:      cmp eax, T_MOSAIC
        jne 1f
        cmp dword ptr [rdi + AN_FILL], MOSAIC_BRUSH
        je .Lgt_scan_next
1:      mov rcx, rdi
        mov rdx, rbx
        call grab_hit_outline
        test al, al
        jnz .Lgt_scan_hit
.Lgt_scan_next:
        sub rdi, AN_BYTES
        dec rsi
        jns .Lgt_scan
        jmp .Lgt_none
.Lgt_scan_hit:
        mov eax, esi
        jmp .Lgt_ret
.Lgt_pick_only:
        mov eax, -1
        movsxd rcx, dword ptr OV(OV_PICK)
        test ecx, ecx
        js .Lgt_ret
        cmp ebx, dword ptr OV(OV_SEL + RC_L)    /* only the part in the selection shows */
        jl .Lgt_none
        cmp ebx, dword ptr OV(OV_SEL + RC_R)
        jge .Lgt_none
        mov rdx, rbx
        shr rdx, 32
        cmp edx, dword ptr OV(OV_SEL + RC_T)
        jl .Lgt_none
        cmp edx, dword ptr OV(OV_SEL + RC_B)
        jge .Lgt_none
        imul rcx, rcx, AN_BYTES
        add rcx, qword ptr OV(OV_ANN)
        mov rdx, rbx
        call grab_hit_outline
.Lgt_pick:                              /* al: p grabs the pick */
        mov ecx, eax
        mov eax, -1
        test cl, cl
        cmovnz eax, dword ptr OV(OV_PICK)
.Lgt_ret:
        add rsp, 32
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* HCURSOR cursor_for(POINT p) */
HFUNC cursor_for, 48
        PUSHREG rbx
        ALLOC 32
        ENDPROLOG
        mov rbx, rcx
        cmp byte ptr OV(OV_STYLE_PICK), 0
        jne .Lcf_cross
        cmp byte ptr OV(OV_PICKER), 0
        jne .Lcf_cross
        cmp dword ptr OV(OV_PHASE), PH_EDIT
        jne .Lcf_cross
        mov eax, dword ptr OV(OV_DRAG)
        cmp eax, DR_MOVE
        je .Lcf_move
        cmp eax, DR_AMOVE
        je .Lcf_move
        cmp eax, DR_RESIZE
        je .Lcf_resize
        cmp eax, DR_AGRAB
        je .Lcf_agrab
        cmp eax, DR_LTEXT
        je .Lcf_ibeam_raw
        cmp eax, DR_DRAW
        je .Lcf_draw_cur
        cmp eax, DR_BUTTON
        je .Lcf_arrow
        call tb_hit                     /* rcx = p */
        test eax, eax
        jnz .Lcf_arrow
        mov rcx, rbx
        call pick_grab_at
        test eax, eax
        jnz .Lcf_edge
        mov rcx, rbx
        call hit_edges
        test eax, eax
        jnz .Lcf_edge
        cmp byte ptr OV(OV_TE_ON), 0
        je 1f
        mov rcx, rbx
        call ov_number_te_hit
        test al, al
        jnz .Lcf_ibeam
1:      mov eax, dword ptr OV(OV_TOOL)
        cmp eax, T_TEXT
        je .Lcf_text
        test eax, eax
        jnz .Lcf_tool
        mov rcx, rbx                    /* no tool: follow grab_target (respecting reedit mode) */
        call grab_target
        test eax, eax
        jns .Lcf_move
        mov rcx, rbx
        call expand_edges
        test eax, eax
        jnz .Lcf_outside
        cmp byte ptr OV(OV_TE_ON), 0    /* inside the selection, idle: color picker cursor */
        jne .Lcf_move
        cmp dword ptr OV(OV_PICK), 0
        jge .Lcf_move
        call ov_more_visible
        test al, al
        jnz .Lcf_move
        call ov_style_popup_visible
        test al, al
        jnz .Lcf_move
        mov rcx, rbx
        call ov_live_text_hit
        test al, al
        jnz .Lcf_ibeam_raw
        jmp .Lcf_cross
.Lcf_outside:
        cmp byte ptr [rip + ov_picture], 0
        jne .Lcf_arrow
        cmp byte ptr OV(OV_TE_ON), 0    /* typing text or an annotation is picked: click won't expand */
        jne .Lcf_arrow
        cmp dword ptr OV(OV_PICK), 0
        jge .Lcf_arrow
        /* clickable size label above the selection: arrow, not resize */
        mov edx, dword ptr OV(OV_VIS + VIS_LABEL + RC_T)
        cmp edx, dword ptr OV(OV_SEL + RC_T)
        jge .Lcf_edge
        cmp ebx, dword ptr OV(OV_VIS + VIS_LABEL + RC_L)
        jl .Lcf_edge
        cmp ebx, dword ptr OV(OV_VIS + VIS_LABEL + RC_R)
        jge .Lcf_edge
        mov rcx, rbx
        shr rcx, 32
        cmp ecx, edx
        jl .Lcf_edge
        cmp ecx, dword ptr OV(OV_VIS + VIS_LABEL + RC_B)
        jl .Lcf_arrow
        jmp .Lcf_edge
.Lcf_text:                              /* the text tool: a text (or any editable mark in REEDIT_ON) can be dragged */
        mov ecx, W_VK_MENU
        API GetKeyState
        test ax, ax
        js .Lcf_ibeam
        call ov_reedit_mode
        cmp eax, OV_REEDIT_OFF
        je .Lcf_ibeam
        cmp eax, OV_REEDIT_NEVER
        je .Lcf_ibeam
        cmp eax, OV_REEDIT_ON
        je .Lcf_text_on
        mov rcx, rbx
        call anno_at
        test eax, eax
        js .Lcf_ibeam
        lea ecx, [rax + 1]
        cmp ecx, dword ptr OV(OV_TE_EDIT1)
        je .Lcf_ibeam
        imul eax, eax, AN_BYTES
        add rax, qword ptr OV(OV_ANN)
        cmp dword ptr [rax + AN_TOOL], T_TEXT
        je .Lcf_move
        jmp .Lcf_ibeam
.Lcf_text_on:
        mov rcx, rbx
        call grab_target
        test eax, eax
        jns .Lcf_move
.Lcf_ibeam:
        mov rax, qword ptr OV(OV_C_IBEAM)
.Lcf_in:                                /* rax if p is in the selection, else the arrow */
        mov ecx, ebx
        shr rbx, 32
        cmp ecx, dword ptr OV(OV_SEL + RC_L)
        jl .Lcf_arrow
        cmp ecx, dword ptr OV(OV_SEL + RC_R)
        jge .Lcf_arrow
        cmp ebx, dword ptr OV(OV_SEL + RC_T)
        jl .Lcf_arrow
        cmp ebx, dword ptr OV(OV_SEL + RC_B)
        jge .Lcf_arrow
        jmp .Lcf_ret
.Lcf_tool:                              /* with a tool: grab_target handles Scheme A and freehand rules */
        cmp byte ptr OV(OV_TE_ON), 0
        jne .Lcf_cross
        cmp dword ptr OV(OV_TOOL), T_NUMBER
        jne 2f
        mov ecx, W_VK_MENU
        API GetKeyState
        test ax, ax
        js .Lcf_cross
        mov rcx, rbx
        call ov_number_at
        test eax, eax
        jns .Lcf_move
2:      mov rcx, rbx
        call grab_target
        test eax, eax
        js .Lcf_pen_check
.Lcf_move:
        mov rax, qword ptr OV(OV_C_MOVE)
        jmp .Lcf_ret
.Lcf_draw_cur:
        cmp dword ptr OV(OV_ACT + AN_TOOL), T_MARKER
        jne .Lcf_pen_check
        cmp dword ptr OV(OV_ACT + AN_FILL), MARKER_TEXT
        je .Lcf_ibeam_raw
        jmp .Lcf_cross
.Lcf_pen_check:
        cmp dword ptr OV(OV_TOOL), T_MARKER
        je .Lcf_marker_cur
        cmp dword ptr OV(OV_TOOL), T_PEN
        jne .Lcf_cross
        mov ecx, ebx
        mov rax, rbx
        shr rax, 32
        cmp ecx, dword ptr OV(OV_SEL + RC_L)
        jl .Lcf_cross
        cmp ecx, dword ptr OV(OV_SEL + RC_R)
        jge .Lcf_cross
        cmp eax, dword ptr OV(OV_SEL + RC_T)
        jl .Lcf_cross
        cmp eax, dword ptr OV(OV_SEL + RC_B)
        jge .Lcf_cross
        call ov_style_pen_cursor
        test rax, rax
        jnz .Lcf_ret
        jmp .Lcf_cross
.Lcf_marker_cur:
        mov rcx, rbx
        call ov_marker_hover_text
        test al, al
        jnz .Lcf_ibeam_raw
.Lcf_cross:
        mov rax, qword ptr OV(OV_C_CROSS)
        jmp .Lcf_ret
.Lcf_ibeam_raw:
        mov rax, qword ptr OV(OV_C_IBEAM)
        jmp .Lcf_ret
.Lcf_arrow:
        mov rax, qword ptr OV(OV_C_ARROW)
.Lcf_ret:
        add rsp, 32
        pop rbx
        ret
.Lcf_resize:
        mov ecx, dword ptr OV(OV_EDGES)
        jmp .Lcf_ec
.Lcf_agrab:
        mov ecx, dword ptr OV(OV_GRAB)
        jmp .Lcf_ec
.Lcf_edge:
        mov ecx, eax
.Lcf_ec:
        add rsp, 32
        pop rbx
        jmp edge_cursor
ENDF

/* POINT constrain(POINT a, POINT b, int tool): with Shift, lines and arrows snap
 * to 45 degrees, other shapes become squares and circles */
FUNC constrain
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ALLOC 32
        ENDPROLOG
        mov rbx, rcx
        mov rsi, rdx
        mov edi, r8d
        mov ecx, W_VK_SHIFT
        API GetKeyState
        mov rdx, rsi
        test ax, ax
        jns .Lco_b
        mov ecx, esi
        sub ecx, ebx                    /* dx */
        shr rdx, 32
        mov rax, rbx
        shr rax, 32
        sub edx, eax                    /* dy */
        mov r9d, ecx
        neg r9d
        cmovs r9d, ecx                  /* ax */
        mov r10d, edx
        neg r10d
        cmovs r10d, edx                 /* ay */
        cmp edi, T_LINE
        je 1f
        cmp edi, T_MARKER
        je 1f
        cmp edi, T_ARROW
        jne .Lco_square
1:
        xorps xmm0, xmm0
        cvtsi2ss xmm0, r9d
        xorps xmm1, xmm1
        cvtsi2ss xmm1, r10d
        movss xmm2, dword ptr [rip + .Lf2_414]
        mulss xmm2, xmm1
        ucomiss xmm0, xmm2              /* ax > ay * 2.414f */
        ja .Lco_flat
        movss xmm2, dword ptr [rip + .Lf2_414]
        mulss xmm2, xmm0
        ucomiss xmm1, xmm2              /* ay > ax * 2.414f */
        ja .Lco_upright
.Lco_square:
        mov eax, r9d                    /* m = MAXI(ax, ay), with the signs of dx, dy */
        cmp eax, r10d
        cmovl eax, r10d
        mov r8d, eax
        neg r8d
        test ecx, ecx
        mov ecx, eax
        cmovs ecx, r8d
        test edx, edx
        mov edx, eax
        cmovs edx, r8d
        jmp .Lco_out
.Lco_flat:
        xor edx, edx
        jmp .Lco_out
.Lco_upright:
        xor ecx, ecx
.Lco_out:
        add ecx, ebx
        shr rbx, 32
        add edx, ebx
        shl rdx, 32
        or rdx, rcx
.Lco_b:
        mov rax, rdx
        add rsp, 32
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* ---- drawing and annotation drags ------------------------------------------------------ */

/* void begin_draw(POINT p) */
FUNC begin_draw
        PUSHREG rbx
        PUSHREG rsi
        ALLOC 40
        ENDPROLOG
        mov rbx, rcx
        mov eax, dword ptr OV(OV_TOOL)
        cmp eax, T_MARKER
        jne 5f
        add rsp, 40
        pop rsi
        pop rbx
        jmp ov_marker_begin_draw
5:      cmp eax, T_SPOT
        jne 0f
        cmp byte ptr OV(OV_HIGHLIGHT), 0
        jne 1f
        call spot_top                   /* a dim layer in the canvas: rebuilt below; */
        mov esi, eax                    /* none: the canvas, painted again, must cover */
        test eax, eax                   /* the selection */
        jns 1f
        jmp 2f
0:      MOSAIC_OR_LENS eax
        jne 1f
2:      mov ecx, 1                      /* the mosaic and the magnifier read the pixels under */
        call canvas_cover_sel           /* them from the canvas */
1:
        lea rcx, OV(OV_ACT)
        call anno_free
        mov ecx, dword ptr OV(OV_TOOL)
        mov dword ptr OV(OV_ACT + AN_TOOL), ecx
        call ov_style_active_color
        mov dword ptr OV(OV_ACT + AN_COLOR), eax
        mov ecx, dword ptr OV(OV_TOOL)
        call ov_style_tool_px
        mov dword ptr OV(OV_ACT + AN_SIZE), eax
        lea rcx, OV(OV_ACT)
        call ov_style_begin
        lea rcx, OV(OV_ACT)
        mov rdx, rbx
        call anno_push
        mov eax, dword ptr OV(OV_TOOL)
        cmp eax, T_NUMBER
        je 2f
        cmp eax, T_MOSAIC
        jne 1f
        cmp dword ptr OV(OV_ACT + AN_FILL), MOSAIC_BRUSH
        je 2f
1:      sub eax, T_PEN
        cmp eax, T_MARKER - T_PEN
        jbe 2f
        lea rcx, OV(OV_ACT)
        mov rdx, rbx
        call anno_push
2:
        mov byte ptr OV(OV_HAS_ACT), 1
        mov dword ptr OV(OV_DRAG), DR_DRAW
        inc dword ptr OV(OV_ACT_VER)
        cmp dword ptr OV(OV_ACT + AN_TOOL), T_SPOT
        jne 3f
        test esi, esi
        js 4f
        mov ecx, 1                      /* the dim layer is drawn with this one now, not in the canvas */
        call canvas_build
        jmp 3f
4:      inc dword ptr OV(OV_CANVAS_VER)
3:      add rsp, 40
        pop rsi
        pop rbx
        ret
ENDF

/* void end_draw(void): keep the drawn annotation unless it is too small */
FUNC end_draw
        PUSHREG rbx
        PUSHREG rsi
        ALLOC 40
        ENDPROLOG
        mov dword ptr OV(OV_DRAG), DR_NONE
        cmp byte ptr OV(OV_HAS_ACT), 0
        je .Led_ret
        cmp dword ptr OV(OV_ACT + AN_TOOL), T_NUMBER
        jne 0f
        xor ecx, ecx
        call ov_number_end_draw
        jmp .Led_ret
0:      cmp dword ptr OV(OV_ACT + AN_TOOL), T_MARKER
        jne 2f
        call ov_marker_end_draw
        jmp .Led_ret
2:      mov rbx, qword ptr OV(OV_ACT + AN_PT)   /* &pt[0] */
        movsxd rsi, dword ptr OV(OV_ACT + AN_NPT)
        lea rsi, [rbx + rsi*8 - 8]              /* &pt[npt - 1] */
        mov ecx, dword ptr [rbx + PT_X]         /* p0 */
        mov edx, dword ptr [rbx + PT_Y]
        mov r8d, dword ptr [rsi + PT_X]         /* p1 */
        mov r9d, dword ptr [rsi + PT_Y]
        mov byte ptr OV(OV_HAS_ACT), 0
        inc dword ptr OV(OV_ACT_VER)
        mov eax, dword ptr OV(OV_ACT + AN_TOOL)
        cmp eax, T_RECT
        je .Led_box
        cmp eax, T_ELLIPSE
        je .Led_box
        cmp eax, T_MOSAIC
        jne 1f
        cmp dword ptr OV(OV_ACT + AN_FILL), MOSAIC_BRUSH
        jne .Led_box
        xor edx, edx
        jmp .Led_commit
1:
        cmp eax, T_SPOT                 /* and the magnifier */
        jae .Led_box
        cmp eax, T_LINE
        je .Led_seg
        cmp eax, T_ARROW
        je .Led_seg
        xor edx, edx                    /* pens, text, numbers: kept, not picked */
        jmp .Led_commit
.Led_seg:                               /* |dx| + |dy| >= 3 */
        mov eax, r8d
        sub eax, ecx
        mov r10d, eax
        neg r10d
        cmovs r10d, eax
        mov eax, r9d
        sub eax, edx
        mov r11d, eax
        neg r11d
        cmovs r11d, eax
        add r10d, r11d
        cmp r10d, 3
        jl .Led_drop
        mov edx, 1
        jmp .Led_commit
.Led_box:                               /* |dx| >= 2 && |dy| >= 2 */
        mov eax, r8d
        sub eax, ecx
        mov r10d, eax
        neg r10d
        cmovs r10d, eax
        cmp r10d, 2
        jl .Led_drop
        mov eax, r9d
        sub eax, edx
        mov r11d, eax
        neg r11d
        cmovs r11d, eax
        cmp r11d, 2
        jl .Led_drop
        /* stored as top-left / bottom-right (rect_corners) for the handles */
        mov eax, ecx
        cmp eax, r8d
        cmovg eax, r8d                  /* left */
        mov r11d, ecx
        cmp r11d, r8d
        cmovl r11d, r8d                 /* right - 1 */
        mov r10d, edx
        cmp r10d, r9d
        cmovg r10d, r9d                 /* top */
        cmp r9d, edx
        cmovl r9d, edx                  /* bottom - 1 */
        mov dword ptr [rbx + PT_X], eax
        mov dword ptr [rbx + PT_Y], r10d
        mov dword ptr [rsi + PT_X], r11d
        mov dword ptr [rsi + PT_Y], r9d
        mov edx, 1
.Led_commit:
        mov ebx, edx
        test ebx, ebx
        jz .Led_do_commit
        call ov_reedit_mode
        cmp eax, OV_REEDIT_NEVER
        jne .Led_do_commit
        xor ebx, ebx
.Led_do_commit:
        mov edx, ebx
        lea rcx, OV(OV_ACT)
        add rsp, 40
        pop rsi
        pop rbx
        jmp commit_anno
.Led_drop:
        add rsp, 40
        pop rsi
        pop rbx
        jmp act_drop
.Led_ret:
        add rsp, 40
        pop rsi
        pop rbx
        ret
ENDF

/* void quick_mark_commit(const RECT *rc): commit a snapped 2-point area annotation */
#define QMC_R 32
FUNC quick_mark_commit
        PUSHREG rbx
        PUSHREG rsi
        ALLOC 56
        ENDPROLOG
        test rcx, rcx
        jz .Lqmc_ret
        mov eax, dword ptr [rcx + RC_L]
        mov edx, dword ptr [rcx + RC_T]
        mov r8d, dword ptr [rcx + RC_R]
        mov r9d, dword ptr [rcx + RC_B]
        mov r10d, r8d
        sub r10d, eax
        cmp r10d, 2
        jl .Lqmc_ret
        mov r10d, r9d
        sub r10d, edx
        cmp r10d, 2
        jl .Lqmc_ret
        dec r8d
        dec r9d
        mov dword ptr [rsp + QMC_R + RC_L], eax
        mov dword ptr [rsp + QMC_R + RC_T], edx
        mov dword ptr [rsp + QMC_R + RC_R], r8d
        mov dword ptr [rsp + QMC_R + RC_B], r9d
        mov ebx, dword ptr OV(OV_TOOL)
        mov esi, -1                             /* prior spot_top if spotlight */
        cmp ebx, T_SPOT
        jne .Lqmc_not_spot
        cmp byte ptr OV(OV_HIGHLIGHT), 0
        jne .Lqmc_build
        call spot_top
        mov esi, eax
        test eax, eax
        jns .Lqmc_build
        mov ecx, 1
        call canvas_cover_sel
        jmp .Lqmc_build
.Lqmc_not_spot:
        MOSAIC_OR_LENS ebx
        jne .Lqmc_build
        mov ecx, 1
        call canvas_cover_sel
.Lqmc_build:
        lea rcx, OV(OV_ACT)
        call anno_free
        mov dword ptr OV(OV_ACT + AN_TOOL), ebx
        call ov_style_active_color
        mov dword ptr OV(OV_ACT + AN_COLOR), eax
        mov ecx, ebx
        call ov_style_tool_px
        mov dword ptr OV(OV_ACT + AN_SIZE), eax
        lea rcx, OV(OV_ACT)
        call ov_style_begin
        mov edx, dword ptr [rsp + QMC_R + RC_L]
        mov eax, dword ptr [rsp + QMC_R + RC_T]
        shl rax, 32
        or rdx, rax
        lea rcx, OV(OV_ACT)
        call anno_push
        mov edx, dword ptr [rsp + QMC_R + RC_R]
        mov eax, dword ptr [rsp + QMC_R + RC_B]
        shl rax, 32
        or rdx, rax
        lea rcx, OV(OV_ACT)
        call anno_push
        cmp dword ptr OV(OV_ACT + AN_NPT), 2
        jl .Lqmc_drop
        inc dword ptr OV(OV_ACT_VER)
        call ov_reedit_mode
        xor edx, edx
        cmp eax, OV_REEDIT_NEVER
        setne dl
        lea rcx, OV(OV_ACT)
        call commit_anno
        cmp ebx, T_SPOT
        jne .Lqmc_ret
        cmp byte ptr OV(OV_HIGHLIGHT), 0
        jne .Lqmc_ret
        test esi, esi
        js .Lqmc_ret
        mov ecx, 1
        call canvas_build
        jmp .Lqmc_ret
.Lqmc_drop:
        call act_drop
.Lqmc_ret:
        add rsp, 56
        pop rsi
        pop rbx
        ret
ENDF

/* void act_drop(void): the annotation being drawn is given up. A spotlight drew the
 * dim layer live (begin_draw): the layer of the others goes back into the canvas, or
 * the canvas is painted again without one. */
FUNC act_drop
        PUSHREG rbx
        ALLOC 32
        ENDPROLOG
        mov ebx, dword ptr OV(OV_ACT + AN_TOOL)
        cmp ebx, T_MARKER
        jne 0f
        call ov_marker_cancel_draw
0:      lea rcx, OV(OV_ACT)
        call anno_free
        mov byte ptr OV(OV_HAS_ACT), 0
        cmp ebx, T_SPOT
        jne 1f
        call spot_top
        test eax, eax
        js 2f
        add rsp, 32
        pop rbx
        jmp canvas_rebuild
2:      inc dword ptr OV(OV_CANVAS_VER)
1:      add rsp, 32
        pop rbx
        ret
ENDF

/* void begin_grab(int code, POINT p): start moving the picked annotation (code 0)
 * or dragging one of its handles */
FUNC begin_grab
        PUSHREG rbx
        PUSHREG rsi
        ALLOC 40
        ENDPROLOG
        mov ebx, ecx
        mov rsi, rdx
        lea rcx, OV(OV_ORIG)
        call anno_free
        movsxd rax, dword ptr OV(OV_PICK)
        test eax, eax
        js .Lbr_ret
        imul rdx, rax, AN_BYTES
        add rdx, qword ptr OV(OV_ANN)
        lea rcx, OV(OV_ORIG)
        call anno_copy
        test al, al
        jz .Lbr_ret
        movsxd rax, dword ptr OV(OV_PICK)
        imul rax, rax, AN_BYTES
        add rax, qword ptr OV(OV_ANN)
        mov eax, dword ptr [rax + AN_TOOL]
        MOSAIC_OR_LENS eax
        jne 1f
        mov ecx, 1
        call canvas_cover_sel
1:
        xor eax, eax
        test ebx, ebx
        setnz al
        add eax, DR_AMOVE               /* code ? DR_AGRAB : DR_AMOVE */
        mov dword ptr OV(OV_DRAG), eax
        mov dword ptr OV(OV_GRAB), ebx
        mov qword ptr OV(OV_DRAG0), rsi
        mov byte ptr OV(OV_NUDGING), 0
.Lbr_ret:
        add rsp, 40
        pop rsi
        pop rbx
        ret
ENDF

/* void grab_update(POINT p): the picked annotation follows the drag */
FUNC grab_update
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ALLOC 48
        ENDPROLOG
        movsxd rbx, dword ptr OV(OV_PICK)
        imul rbx, rbx, AN_BYTES
        add rbx, qword ptr OV(OV_ANN)   /* a */
        cmp byte ptr OV(OV_LDOWN), 0    /* a text pressed with the text tool: a click until it moved S(3) */
        jne .Lgu_click
.Lgu_follow:
        mov eax, ecx
        sub eax, dword ptr OV(OV_DRAG0 + PT_X)  /* dx */
        shr rcx, 32
        sub ecx, dword ptr OV(OV_DRAG0 + PT_Y)  /* dy */
        cmp dword ptr OV(OV_DRAG), DR_AMOVE
        jne .Lgu_handle
        mov edx, eax                    /* clamp (dx, dy) against O.sel when clip_selection is on */
        mov r8d, ecx
        shl r8, 32
        or rdx, r8
        lea rcx, OV(OV_ORIG)
        call ov_clamp_sel_delta
        mov ecx, eax
        shr rax, 32
        movd xmm1, ecx                  /* a->pt[k] = o->pt[k] + (dx, dy), two at a time */
        movd xmm2, eax
        punpckldq xmm1, xmm2
        punpcklqdq xmm1, xmm1
        mov r8, qword ptr [rbx + AN_PT]
        mov r9, qword ptr OV(OV_ORIG + AN_PT)
        movsxd r10, dword ptr [rbx + AN_NPT]
        xor r11d, r11d
.Lgu_pair:
        lea rax, [r11 + 2]
        cmp rax, r10
        jg .Lgu_last
        movdqu xmm0, xmmword ptr [r9 + r11*8]
        paddd xmm0, xmm1
        movdqu xmmword ptr [r8 + r11*8], xmm0
        mov r11, rax
        jmp .Lgu_pair
.Lgu_last:
        cmp r11, r10
        jge .Lgu_done
        movq xmm0, qword ptr [r9 + r11*8]
        paddd xmm0, xmm1
        movq qword ptr [r8 + r11*8], xmm0
        jmp .Lgu_done
.Lgu_handle:
        mov edx, dword ptr OV(OV_GRAB)
        cmp dword ptr [rbx + AN_TOOL], T_NUMBER
        jne 8f
        mov r9d, eax
        shl rcx, 32
        or r9, rcx
        mov r8d, edx
        lea rdx, OV(OV_ORIG)
        mov rcx, rbx
        call ov_number_grab
        jmp .Lgu_done
8:      cmp edx, GRAB_RADIUS
        jne 9f
        mov edx, eax
        mov rcx, rbx
        call ov_radius_drag
        jmp .Lgu_done
9:      test edx, CTRL_A | CTRL_B
        jz 3f
        mov r9d, eax
        shl rcx, 32
        or r9, rcx                      /* delta from begin_grab */
        mov r8d, edx
        lea rdx, OV(OV_ORIG)
        mov rcx, rbx
        call ov_arrow_bend
        jmp .Lgu_done
3:      test edx, END_A | END_B
        jz .Lgu_box
        /* a line end: k follows the drag, constrained against the other end */
        mov r8d, dword ptr [rbx + AN_NPT]
        dec r8d
        xor esi, esi                    /* k */
        xor edi, edi                    /* other */
        cmp edx, END_A
        jne 1f
        mov edi, r8d
        jmp 2f
1:
        mov esi, r8d
2:
        mov r9, qword ptr OV(OV_ORIG + AN_PT)
        movsxd rsi, esi
        mov r11d, dword ptr [r9 + rsi*8 + PT_X]
        add r11d, eax
        mov edx, dword ptr [r9 + rsi*8 + PT_Y]
        add edx, ecx
        shl rdx, 32
        or rdx, r11                     /* q */
        mov rcx, rdx
        call ov_clamp_sel_pt
        mov rdx, rax
        mov r9, qword ptr [rbx + AN_PT]
        movsxd rdi, edi
        mov rcx, qword ptr [r9 + rdi*8] /* a->pt[other] */
        mov r8d, dword ptr [rbx + AN_TOOL]
        call constrain
        mov r9, qword ptr [rbx + AN_PT]
        mov rcx, qword ptr [r9 + rdi*8] /* a->pt[other] */
        mov rdx, rax
        mov r8d, dword ptr [rbx + AN_TOOL]
        call ov_clamp_sel_constrain
        mov r9, qword ptr [rbx + AN_PT]
        mov qword ptr [r9 + rsi*8], rax
        jmp .Lgu_done
.Lgu_box:                               /* a box edge or corner */
        mov r9, qword ptr OV(OV_ORIG + AN_PT)
        movsxd r10, dword ptr OV(OV_ORIG + AN_NPT)
        lea r10, [r9 + r10*8 - 8]
        mov r8d, dword ptr [r9 + PT_X]  /* o->pt[0] */
        mov r9d, dword ptr [r9 + PT_Y]
        mov r11d, dword ptr [r10 + PT_Y]        /* o->pt[npt - 1] */
        mov r10d, dword ptr [r10 + PT_X]
        mov esi, r8d                    /* r = rect_corners(...) */
        cmp esi, r10d
        cmovg esi, r10d                 /* left */
        mov edi, r8d
        cmp edi, r10d
        cmovl edi, r10d
        inc edi                         /* right */
        mov r8d, r9d
        cmp r8d, r11d
        cmovg r8d, r11d                 /* top */
        mov r10d, r9d
        cmp r10d, r11d
        cmovl r10d, r11d
        inc r10d                        /* bottom */
        test edx, EDGE_L
        jz 3f
        add esi, eax
3:
        test edx, EDGE_R
        jz 4f
        add edi, eax
4:
        test edx, EDGE_T
        jz 5f
        add r8d, ecx
5:
        test edx, EDGE_B
        jz 6f
        add r10d, ecx
6:
        mov eax, esi                    /* n: normalized, at least 2 x 2 */
        cmp eax, edi
        cmovg eax, edi
        cmp edi, esi
        cmovl edi, esi
        mov ecx, r8d
        cmp ecx, r10d
        cmovg ecx, r10d
        cmp r10d, r8d
        cmovl r10d, r8d
        mov edx, edi
        sub edx, eax
        cmp edx, 2
        jge 7f
        lea edi, [rax + 2]
7:
        mov edx, r10d
        sub edx, ecx
        cmp edx, 2
        jge 8f
        lea r10d, [rcx + 2]
8:
        mov dword ptr [rsp + 32 + RC_L], eax
        mov dword ptr [rsp + 32 + RC_T], ecx
        mov dword ptr [rsp + 32 + RC_R], edi
        mov dword ptr [rsp + 32 + RC_B], r10d
        lea rcx, [rsp + 32]
        call ov_clamp_sel_box
        mov eax, dword ptr [rsp + 32 + RC_L]
        mov ecx, dword ptr [rsp + 32 + RC_T]
        mov edi, dword ptr [rsp + 32 + RC_R]
        mov r10d, dword ptr [rsp + 32 + RC_B]
        mov r9, qword ptr [rbx + AN_PT]
        mov dword ptr [r9 + PT_X], eax
        mov dword ptr [r9 + PT_Y], ecx
        movsxd r11, dword ptr [rbx + AN_NPT]
        lea r11, [r9 + r11*8 - 8]
        dec edi
        mov dword ptr [r11 + PT_X], edi
        dec r10d
        mov dword ptr [r11 + PT_Y], r10d
.Lgu_done:
        inc dword ptr OV(OV_ACT_VER)
        cmp dword ptr [rbx + AN_TOOL], T_MOSAIC
        jne .Lgu_ret
        cmp dword ptr [rbx + AN_FILL], MOSAIC_BLUR
        jne .Lgu_ret
        call canvas_cover_pick
.Lgu_ret:
        add rsp, 48
        pop rdi
        pop rsi
        pop rbx
        ret
.Lgu_click:                             /* as a rubber band while choosing (on_mouse_move) */
        SPX eax, .Lf3
        mov edx, ecx
        sub edx, dword ptr OV(OV_DOWN + PT_X)
        mov r8d, edx
        neg r8d
        cmovl r8d, edx
        cmp r8d, eax
        jg .Lgu_moved
        mov rdx, rcx
        shr rdx, 32
        sub edx, dword ptr OV(OV_DOWN + PT_Y)
        mov r8d, edx
        neg r8d
        cmovl r8d, edx
        cmp r8d, eax
        jle .Lgu_ret
.Lgu_moved:
        mov byte ptr OV(OV_LDOWN), 0
        jmp .Lgu_follow
ENDF

/* void end_grab(void): finish a move or handle drag, one undo step if anything changed */
FUNC end_grab
        ALLOC 40
        ENDPROLOG
        mov eax, dword ptr OV(OV_DRAG)
        sub eax, DR_AMOVE
        cmp eax, DR_AGRAB - DR_AMOVE
        ja .Leg_ret
        mov dword ptr OV(OV_DRAG), DR_NONE
        movsxd rax, dword ptr OV(OV_PICK)
        test eax, eax
        js .Leg_free
        imul rcx, rax, AN_BYTES
        add rcx, qword ptr OV(OV_ANN)
        lea rdx, OV(OV_ORIG)
        call anno_same
        test al, al
        jnz .Leg_free
        mov ecx, OP_EDIT
        mov edx, dword ptr OV(OV_PICK)
        lea r8, OV(OV_ORIG)
        call op_push
        call canvas_cover_pick
        jmp .Leg_ver
.Leg_free:
        lea rcx, OV(OV_ORIG)
        call anno_free
.Leg_ver:
        inc dword ptr OV(OV_ACT_VER)
.Leg_ret:
        add rsp, 40
        ret
ENDF

/* void cancel_grab(void): right-click or capture loss mid-drag puts the annotation back */
FUNC cancel_grab
        PUSHREG rbx
        ALLOC 32
        ENDPROLOG
        mov eax, dword ptr OV(OV_DRAG)
        sub eax, DR_AMOVE
        cmp eax, DR_AGRAB - DR_AMOVE
        ja .Lcg_ret
        mov dword ptr OV(OV_DRAG), DR_NONE
        movsxd rbx, dword ptr OV(OV_PICK)
        test ebx, ebx
        js .Lcg_free
        imul rbx, rbx, AN_BYTES
        add rbx, qword ptr OV(OV_ANN)
        mov rcx, rbx
        call anno_free
        movups xmm0, xmmword ptr OV(OV_ORIG)    /* O.ann[O.pick] = O.orig, then O.orig is empty */
        movups xmm1, xmmword ptr OV(OV_ORIG + 16)
        movups xmm2, xmmword ptr OV(OV_ORIG + 32)
        movups xmmword ptr [rbx], xmm0
        movups xmmword ptr [rbx + 16], xmm1
        movups xmmword ptr [rbx + 32], xmm2
        xorps xmm0, xmm0
        movups xmmword ptr OV(OV_ORIG), xmm0
        movups xmmword ptr OV(OV_ORIG + 16), xmm0
        movups xmmword ptr OV(OV_ORIG + 32), xmm0
        jmp .Lcg_ver
.Lcg_free:
        lea rcx, OV(OV_ORIG)
        call anno_free
.Lcg_ver:
        inc dword ptr OV(OV_ACT_VER)
.Lcg_ret:
        add rsp, 32
        pop rbx
        ret
ENDF

/* void on_button(int id): a toolbar button was clicked */
FUNC on_button
        PUSHREG rbx
        ALLOC 32
        ENDPROLOG
        mov ebx, ecx
        cmp dword ptr [rip + g_log_enabled], 0
        je .Lob_nolog
        mov ecx, ebx
        mov edx, dword ptr OV(OV_PHASE)
        call log_ov_btn
.Lob_nolog:
        call ov_preview_hide
        mov ecx, ebx
        call ov_popup_hide_except
0:      mov ecx, ebx
        call ov_style_command
        test al, al
        jnz .Lob_refresh
        mov ecx, 1
        call text_end
        lea eax, [rbx - T_RECT]
        cmp eax, T_LAST - T_RECT
        ja 3f
        mov ecx, ebx
        call set_tool
        jmp .Lob_refresh
3:
        cmp ebx, B_UNDO
        jne 4f
        call undo
        jmp .Lob_refresh
4:
        cmp ebx, B_REDO
        jne 5f
        call redo
        jmp .Lob_refresh
5:
        lea eax, [rbx - B_FRONT]
        cmp eax, B_BACK - B_FRONT
        ja 6f
        mov ecx, eax                    /* B_BACK: to the back */
        call pick_order
        jmp .Lob_refresh
6:
        cmp ebx, B_OCR
        jne 7f
        call ov_assist_cancel_pending
        call ocr_panel                  /* the text panel beside the selection (ocr_ui.c) */
        jmp .Lob_refresh
7:
        cmp ebx, B_TRANSLATE
        jne 8f
        call ov_assist_cancel_pending
        call ocr_translate              /* translated in place, a card beside it (ocr_ui.c) */
        jmp .Lob_refresh
8:
        cmp ebx, B_PRIVACY
        jne 9f
        call ov_assist_cancel_pending
        call ocr_privacy                /* privacy masks on the current selection (ocr_ui.c) */
        jmp .Lob_refresh
9:
        mov ecx, ACT_OCR
        cmp ebx, B_OCRCOPY
        je .Lob_finish
        mov ecx, ACT_GIF
        cmp ebx, B_GIF
        je .Lob_finish
        mov ecx, ACT_RECORD
        cmp ebx, B_REC
        je .Lob_finish
        mov ecx, ACT_LONG
        cmp ebx, B_LONG
        je .Lob_finish
        mov ecx, ACT_PIN
        cmp ebx, B_PIN
        je .Lob_finish
        mov ecx, ACT_SAVE
        cmp ebx, B_SAVE
        je .Lob_finish
        movzx ecx, byte ptr [rip + ov_picture]  /* ACT_COPY, or ACT_PIN for a given picture */
        cmp ebx, B_OK
        je .Lob_finish
        cmp ebx, B_CLOSE
        jne .Lob_refresh
        add rsp, 32
        pop rbx
        jmp ov_leave                    /* the user leaves, which may ask first (main.c) */
.Lob_finish:
        add rsp, 32
        pop rbx
        jmp finish
.Lob_refresh:
        add rsp, 32
        pop rbx
        jmp refresh
ENDF
