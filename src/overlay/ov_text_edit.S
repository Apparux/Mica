/* ov_text_edit.S: the overlay's inline text tool and IME caret management,
 * paired with ov_text.c (list/undo, hit testing and style live in ov_edit.S).
 *
 * What makes it fast:
 * - starting or re-entering text measures once instead of two or three times.
 * One internal helper is global for tracing: ove_caret_place. */
#include "core/asm.inc"
#include "overlay/ov_layout.inc"

/* Windows values used here */
#define W_CFS_POINT 0x0002
#define W_CFS_CANDIDATEPOS 0x0040
#define W_CF_UNICODETEXT 13
#define W_INFINITE 0xFFFFFFFF
#define W_CF_STYLE 0            /* COMPOSITIONFORM */
#define W_CF_POS 4
#define W_CF_AREA 12
#define W_CF_BYTES 28
#define W_CAND_INDEX 0          /* CANDIDATEFORM */
#define W_CAND_STYLE 4
#define W_CAND_POS 8
#define W_CAND_AREA 16
#define W_CAND_BYTES 32

#define OV(f) [rip + O + f]

        .section .rdata$ov_text_edit,"dr"
        .balign 4
.Lk15:          .long 0x3FC00000        /* 1.5f */
.Lk2:           .long 0x40000000        /* 2.0f */
.Lk4:           .long 0x40800000        /* 4.0f */
.Lempty:        .short 0                /* L"" */

/* ---- macros ---------------------------------------------------------------------- */

/* dst (32-bit) = S(k) = max(1, lroundf(k * O.s)); k: label of a float constant */
.macro SCALE dst, k, xa, xb
        movss \xa, dword ptr [rip + \k]
        mulss \xa, dword ptr OV(OV_S)
        LROUNDF \dst, \xa, \xb
        test \dst, \dst
        jg 98f
        mov \dst, 1
98:
.endm

/* dst = &O.ann[idx]; idx: a 64-bit register holding a valid index */
.macro ANNP dst, idx
        lea \dst, [\idx + \idx*2]
        shl \dst, 4
        add \dst, qword ptr OV(OV_ANN)
.endm

.macro ZERO48 dst
        xorps xmm0, xmm0
        movups xmmword ptr [\dst], xmm0
        movups xmmword ptr [\dst + 16], xmm0
        movups xmmword ptr [\dst + 32], xmm0
.endm

/* anno_free(r): r is a non-volatile register; needs a call frame */
.macro AFREE r
        mov rcx, qword ptr [\r + AN_PT]
        test rcx, rcx
        jz 97f
        call mem_free
97:
        mov rcx, qword ptr [\r + AN_TEXT]
        test rcx, rcx
        jz 96f
        call mem_free
96:
        ZERO48 \r
.endm

/* text_box(rcx, te.buf, r8d, te.pos, te.px | (te.style << 16) | (te.font << 19), rsp + c, rsp + lh) */
.macro TEXTBOX_N c, lh
        movzx eax, byte ptr OV(OV_TE_STYLE)
        and eax, TEXT_STYLE_MASK
        shl eax, TEXT_STYLE_SHIFT
        movzx edx, word ptr OV(OV_TE_FONT)
        and edx, TEXT_FONT_MASK
        shl edx, TEXT_FONT_SHIFT
        or eax, edx
        mov edx, dword ptr OV(OV_TE_PX)
        and edx, TEXT_PX_MASK
        or eax, edx
        mov dword ptr [rsp + 32], eax
        mov rdx, qword ptr OV(OV_TE_BUF)
        mov r9, qword ptr OV(OV_TE_POS)
        lea rax, [rsp + \c]
        mov qword ptr [rsp + 40], rax
        lea rax, [rsp + \lh]
        mov qword ptr [rsp + 48], rax
        call text_box
.endm

/* the same for the characters before the caret: [rsp + c] is the caret's point */
.macro TEXTBOX_TE c, lh
        movzx r8d, word ptr OV(OV_TE_CARET)
        TEXTBOX_N \c, \lh
.endm

/* r (64-bit, > 0) = the boundary before r in te.buf, a surrogate pair as one; clobbers t (32-bit), r11 */
.macro TPREV r, t
        mov r11, qword ptr OV(OV_TE_BUF)
        dec \r
        jz 97f
        movzx \t, word ptr [r11 + \r*2]
        and \t, 0xFC00
        cmp \t, 0xDC00                  /* IS_LOW_SURROGATE */
        jne 97f
        movzx \t, word ptr [r11 + \r*2 - 2]
        and \t, 0xFC00
        cmp \t, 0xD800                  /* IS_HIGH_SURROGATE */
        jne 97f
        dec \r
97:
.endm

/* r (64-bit, < n) = the boundary after r in te.buf, not beyond n (64-bit); clobbers t (32-bit), r11 */
.macro TNEXT r, t, n
        mov r11, qword ptr OV(OV_TE_BUF)
        movzx \t, word ptr [r11 + \r*2]
        inc \r
        and \t, 0xFC00
        cmp \t, 0xD800
        jne 96f
        cmp \r, \n
        jae 96f
        movzx \t, word ptr [r11 + \r*2]
        and \t, 0xFC00
        cmp \t, 0xDC00
        jne 96f
        inc \r
96:
.endm

/* the WCHARs in [p, q) reversed; p and q are changed; clobbers eax, edx */
.macro WREV p, q
94:     sub \q, 2
        cmp \p, \q
        jae 95f
        movzx eax, word ptr [\p]
        movzx edx, word ptr [\q]
        mov word ptr [\p], dx
        mov word ptr [\q], ax
        add \p, 2
        jmp 94b
95:
.endm

/* ---- text tool --------------------------------------------------------------------- */

/* RECT caret_rect(void) */
FUNC caret_rect
        PUSHREG rbx
        ALLOC 80
        ENDPROLOG
        mov rbx, rcx                    /* text_box's box goes to the result, then is replaced */
        TEXTBOX_TE 56, 64
        mov eax, dword ptr [rsp + 56]
        mov edx, dword ptr [rsp + 60]
        mov dword ptr [rbx + RC_L], eax
        mov dword ptr [rbx + RC_T], edx
        SCALE ecx, .Lk15, xmm0, xmm1    /* max(1, lroundf(1.5f * O.s)) */
        add ecx, eax
        mov dword ptr [rbx + RC_R], ecx
        add edx, dword ptr [rsp + 64]
        mov dword ptr [rbx + RC_B], edx
        mov rax, rbx
        add rsp, 80
        pop rbx
        ret
ENDF

/* ove_caret_place(POINT c, int lh): the caret to c, its blink restarted (composition
 * mode), the IME's composition and candidate windows to c (text_caret_update's part
 * after measuring) */
FUNC ove_caret_place
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ALLOC 64
        ENDPROLOG
        mov rbx, rcx
        mov esi, edx
        mov rdx, rcx
        sar rdx, 32
        API SetCaretPos                 /* kept with composition too: IMEs and screen readers follow it */
        cmp byte ptr OV(OV_DC), 0
        je .Lcp_imm
        mov byte ptr OV(OV_TE_CARET_OFF), 0
        API GetCaretBlinkTime
        test eax, eax
        jz .Lcp_imm
        cmp eax, W_INFINITE
        je .Lcp_imm
        mov rcx, qword ptr OV(OV_HWND)
        mov edx, TIMER_CARET
        mov r8d, eax
        xor r9d, r9d
        API SetTimer
.Lcp_imm:
        mov rcx, qword ptr OV(OV_HWND)
        API ImmGetContext
        test rax, rax
        jz .Lcp_ret
        mov rdi, rax
        xorps xmm0, xmm0
        mov dword ptr [rsp + 32 + W_CF_STYLE], W_CFS_POINT
        mov qword ptr [rsp + 32 + W_CF_POS], rbx
        movups xmmword ptr [rsp + 32 + W_CF_AREA], xmm0
        mov rcx, rdi
        lea rdx, [rsp + 32]
        API ImmSetCompositionWindow
        xorps xmm0, xmm0
        mov dword ptr [rsp + 32 + W_CAND_INDEX], 0
        mov dword ptr [rsp + 32 + W_CAND_STYLE], W_CFS_CANDIDATEPOS
        mov dword ptr [rsp + 32 + W_CAND_POS], ebx
        mov rax, rbx
        sar rax, 32
        add eax, esi
        mov dword ptr [rsp + 32 + W_CAND_POS + 4], eax
        movups xmmword ptr [rsp + 32 + W_CAND_AREA], xmm0
        mov rcx, rdi
        lea rdx, [rsp + 32]
        API ImmSetCandidateWindow
        mov rcx, qword ptr OV(OV_HWND)
        mov rdx, rdi
        API ImmReleaseContext
.Lcp_ret:
        add rsp, 64
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void text_caret_update(void) */
FUNC text_caret_update
        ALLOC 88
        ENDPROLOG
        lea rcx, [rsp + 56]
        TEXTBOX_TE 72, 80
        mov rcx, qword ptr [rsp + 72]
        mov edx, dword ptr [rsp + 80]
        add rsp, 88
        jmp ove_caret_place
ENDF

/* void text_caret_create(void): one measuring gives the line height and the caret */
FUNC text_caret_create
        PUSHREG rbx
        PUSHREG rsi
        ALLOC 88
        ENDPROLOG
        lea rcx, [rsp + 56]
        TEXTBOX_TE 72, 80
        mov rbx, qword ptr [rsp + 72]
        mov esi, dword ptr [rsp + 80]
        mov rcx, qword ptr OV(OV_HWND)
        xor edx, edx
        SCALE r8d, .Lk15, xmm0, xmm1
        mov r9d, esi
        API CreateCaret
        mov rcx, rbx
        mov edx, esi
        call ove_caret_place
        mov rcx, qword ptr OV(OV_HWND)
        add rsp, 88
        pop rsi
        pop rbx
        jmp qword ptr [rip + __imp_ShowCaret]
ENDF

/* void text_begin(POINT p): new text centered on p's line; empty, so the caret is
 * at its position and one measuring is enough */
FUNC text_begin
        PUSHREG rbx
        PUSHREG rsi
        ALLOC 88
        ENDPROLOG
        mov rbx, rcx
        mov byte ptr OV(OV_TE_ON), 1
        xor eax, eax
        mov dword ptr OV(OV_TE_EDIT1), eax
        mov dword ptr OV(OV_TE_LEN), eax
        mov dword ptr OV(OV_TE_CARET), eax      /* the caret and the anchor */
        mov ecx, T_TEXT
        call ov_style_tool_px
        mov dword ptr OV(OV_TE_PX), eax
        call ov_text_style
        and eax, TEXT_STYLE_MASK
        mov byte ptr OV(OV_TE_STYLE), al
        call ov_text_font
        and eax, AN_FONT_MASK
        mov word ptr OV(OV_TE_FONT), ax
        call ov_style_active_color
        mov dword ptr OV(OV_TE_COLOR), eax
        lea rax, [rsp + 80]             /* text_box(L"", 0, p, px_packed, NULL, &lh) */
        mov qword ptr [rsp + 48], rax
        xor eax, eax
        mov qword ptr [rsp + 40], rax
        movzx eax, byte ptr OV(OV_TE_STYLE)
        and eax, TEXT_STYLE_MASK
        shl eax, TEXT_STYLE_SHIFT
        movzx edx, word ptr OV(OV_TE_FONT)
        and edx, TEXT_FONT_MASK
        shl edx, TEXT_FONT_SHIFT
        or eax, edx
        mov edx, dword ptr OV(OV_TE_PX)
        and edx, TEXT_PX_MASK
        or eax, edx
        mov dword ptr [rsp + 32], eax
        mov r9, rbx
        xor r8d, r8d
        lea rdx, [rip + .Lempty]
        lea rcx, [rsp + 56]
        call text_box
        mov esi, dword ptr [rsp + 80]   /* lh */
        mov eax, esi
        shr eax, 31
        add eax, esi
        sar eax, 1                      /* lh / 2 */
        mov rcx, rbx
        sar rcx, 32
        sub ecx, eax
        shl rcx, 32
        mov eax, ebx
        or rcx, rax                     /* pos = (p.x, p.y - lh / 2) */
        mov edx, esi
        call ov_clamp_sel_text_pos
        mov rbx, rax
        mov qword ptr OV(OV_TE_POS), rax
        mov rcx, qword ptr OV(OV_HWND)
        mov rdx, qword ptr OV(OV_HIMC)
        API ImmAssociateContext
        mov rcx, qword ptr OV(OV_HWND)  /* text_caret_create */
        xor edx, edx
        SCALE r8d, .Lk15, xmm0, xmm1
        mov r9d, esi
        API CreateCaret
        mov rcx, rbx
        mov edx, esi
        call ove_caret_place
        mov rcx, qword ptr OV(OV_HWND)
        API ShowCaret
        inc dword ptr OV(OV_ACT_VER)
        add rsp, 88
        pop rsi
        pop rbx
        ret
ENDF

/* void text_edit(int i): type into an existing text annotation again; it is hidden
 * while the editor shows it */
FUNC text_edit
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ALLOC 32
        ENDPROLOG
        movsxd rbx, ecx
        ANNP rsi, rbx
        cmp dword ptr [rsi + AN_TOOL], T_TEXT
        jne .Lte_ret
        mov edi, dword ptr [rsi + AN_NTEXT]
        inc edi
        cmp edi, TEXT_MAX
        jg .Lte_ret
        cmp edi, dword ptr OV(OV_TE_CAP)
        jle .Lte_fits
        mov rcx, qword ptr OV(OV_TE_BUF)
        movsxd rdx, edi
        add rdx, rdx
        call mem_grow
        test rax, rax
        jz .Lte_ret
        mov qword ptr OV(OV_TE_BUF), rax
        mov dword ptr OV(OV_TE_CAP), edi
.Lte_fits:
        mov ecx, ebx
        call pick_set
        ANNP rax, rbx
        mov ecx, dword ptr [rax + AN_SIZE]
        mov dword ptr OV(OV_TE_PX), ecx
        mov ecx, dword ptr [rax + AN_STYLE]
        mov edx, ecx
        and ecx, TEXT_STYLE_MASK
        mov byte ptr OV(OV_TE_STYLE), cl
        shr edx, AN_FONT_SHIFT
        and edx, AN_FONT_MASK
        mov word ptr OV(OV_TE_FONT), dx
        mov ecx, dword ptr [rax + AN_COLOR]
        mov dword ptr OV(OV_TE_COLOR), ecx
        mov rcx, qword ptr [rax + AN_PT]
        mov rcx, qword ptr [rcx]
        call ov_clamp_sel_pt
        mov qword ptr OV(OV_TE_POS), rax
        ANNP rax, rbx
        mov byte ptr OV(OV_TE_ON), 1
        lea edx, [rbx + 1]
        mov dword ptr OV(OV_TE_EDIT1), edx
        movsxd rcx, dword ptr [rax + AN_NTEXT]
        mov dword ptr OV(OV_TE_LEN), ecx
        mov edx, ecx
        shl edx, 16
        or edx, ecx
        mov dword ptr OV(OV_TE_CARET), edx      /* the caret at the end, nothing selected */
        mov rsi, qword ptr [rax + AN_TEXT]
        mov rdi, qword ptr OV(OV_TE_BUF)
        add rcx, rcx
        rep movsb
        mov rcx, qword ptr OV(OV_HWND)
        mov rdx, qword ptr OV(OV_HIMC)
        API ImmAssociateContext
        call text_caret_create
        inc dword ptr OV(OV_ACT_VER)
.Lte_ret:
        add rsp, 32
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void text_end(bool keep) */
FUNC text_end
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        ALLOC 88
        ENDPROLOG
        cmp byte ptr OV(OV_TE_ON), 0
        je .Ltn_ret
        movzx r12d, cl                  /* keep */
        call ov_number_te_active
        test al, al
        jz 0f
        mov ecx, r12d
        call ov_number_te_end
        jmp .Ltn_ret
0:      mov byte ptr OV(OV_TE_ON), 0
        API DestroyCaret
        mov rcx, qword ptr OV(OV_HWND)
        mov edx, TIMER_CARET
        API KillTimer
        mov rcx, qword ptr OV(OV_HWND)
        xor edx, edx
        API ImmAssociateContext
        mov rcx, qword ptr OV(OV_TE_BUF) /* blank: only spaces and newlines */
        movsxd rdx, dword ptr OV(OV_TE_LEN)
        mov esi, 1
        test rdx, rdx
        jle .Ltn_scanned
        lea rdx, [rcx + rdx*2]
.Ltn_scan:
        movzx eax, word ptr [rcx]
        cmp eax, 0x20
        je .Ltn_scan_next
        cmp eax, 0x0A
        je .Ltn_scan_next
        xor esi, esi
        jmp .Ltn_scanned
.Ltn_scan_next:
        add rcx, 2
        cmp rcx, rdx
        jb .Ltn_scan
.Ltn_scanned:
        mov ebx, dword ptr OV(OV_TE_EDIT1)
        dec ebx                         /* e */
        mov dword ptr OV(OV_TE_EDIT1), 0
        test ebx, ebx
        js .Ltn_new
        cmp ebx, dword ptr OV(OV_NANN)
        jge .Ltn_new
        test r12d, r12d                 /* editing an existing one */
        jz .Ltn_unpick
        movsxd rax, ebx
        ANNP rdi, rax
        test esi, esi
        jz .Ltn_changed
        cmp dword ptr OV(OV_PICK), ebx  /* kept blank: deleted */
        jne .Ltn_unpick
        call pick_delete
        jmp .Ltn_unpick
.Ltn_changed:
        mov eax, dword ptr OV(OV_TE_LEN)
        cmp dword ptr [rdi + AN_NTEXT], eax
        jne .Ltn_store
        mov ecx, dword ptr OV(OV_TE_PX)
        cmp dword ptr [rdi + AN_SIZE], ecx
        jne .Ltn_store
        mov ecx, dword ptr OV(OV_TE_COLOR)
        cmp dword ptr [rdi + AN_COLOR], ecx
        jne .Ltn_store
        movzx ecx, byte ptr OV(OV_TE_STYLE)
        and ecx, TEXT_STYLE_MASK
        movzx edx, word ptr OV(OV_TE_FONT)
        and edx, AN_FONT_MASK
        shl edx, AN_FONT_SHIFT
        or ecx, edx
        cmp dword ptr [rdi + AN_STYLE], ecx
        jne .Ltn_store
        mov rcx, qword ptr [rdi + AN_TEXT]
        mov rdx, qword ptr OV(OV_TE_BUF)
        xor r8d, r8d                    /* len > 0: not blank */
.Ltn_cmp:
        movzx r9d, word ptr [rcx + r8*2]
        cmp r9w, word ptr [rdx + r8*2]
        jne .Ltn_store
        inc r8
        cmp r8, rax
        jb .Ltn_cmp
        jmp .Ltn_unpick                 /* unchanged: no step */
.Ltn_store:
        mov rcx, qword ptr OV(OV_TE_BUF)
        mov edx, dword ptr OV(OV_TE_LEN)
        call u16_dup
        mov rsi, rax
        test rax, rax
        jz .Ltn_unpick
        lea rcx, [rsp + 32]
        mov rdx, rdi
        call anno_copy
        test al, al
        jz .Ltn_nocopy
        mov rcx, qword ptr [rdi + AN_TEXT]
        call mem_free
        mov qword ptr [rdi + AN_TEXT], rsi
        mov eax, dword ptr OV(OV_TE_LEN)
        mov dword ptr [rdi + AN_NTEXT], eax
        mov eax, dword ptr OV(OV_TE_PX)
        mov dword ptr [rdi + AN_SIZE], eax
        mov eax, dword ptr OV(OV_TE_COLOR)
        mov dword ptr [rdi + AN_COLOR], eax
        movzx eax, byte ptr OV(OV_TE_STYLE)
        and eax, TEXT_STYLE_MASK
        movzx ecx, word ptr OV(OV_TE_FONT)
        and ecx, AN_FONT_MASK
        shl ecx, AN_FONT_SHIFT
        or eax, ecx
        mov dword ptr [rdi + AN_STYLE], eax
        mov ecx, OP_EDIT
        mov edx, ebx
        lea r8, [rsp + 32]
        call op_push
        jmp .Ltn_unpick
.Ltn_nocopy:
        mov rcx, rsi
        call mem_free
.Ltn_unpick:
        cmp dword ptr OV(OV_PICK), ebx
        jne .Ltn_done
        call pick_clear
        jmp .Ltn_done
.Ltn_new:
        test r12d, r12d
        jz .Ltn_done
        test esi, esi
        jnz .Ltn_done
        lea rdi, [rsp + 32]             /* a new text annotation */
        ZERO48 rdi
        mov dword ptr [rdi + AN_TOOL], T_TEXT
        mov eax, dword ptr OV(OV_TE_COLOR)
        mov dword ptr [rdi + AN_COLOR], eax
        mov eax, dword ptr OV(OV_TE_PX)
        mov dword ptr [rdi + AN_SIZE], eax
        movzx eax, byte ptr OV(OV_TE_STYLE)
        and eax, TEXT_STYLE_MASK
        movzx ecx, word ptr OV(OV_TE_FONT)
        and ecx, AN_FONT_MASK
        shl ecx, AN_FONT_SHIFT
        or eax, ecx
        mov dword ptr [rdi + AN_STYLE], eax
        mov rcx, qword ptr OV(OV_TE_BUF)
        mov edx, dword ptr OV(OV_TE_LEN)
        call u16_dup
        mov qword ptr [rdi + AN_TEXT], rax
        mov ecx, dword ptr OV(OV_TE_LEN)
        mov dword ptr [rdi + AN_NTEXT], ecx
        test rax, rax
        jz .Ltn_newfail
        mov rcx, rdi
        mov rdx, qword ptr OV(OV_TE_POS)
        call anno_push
        test al, al
        jz .Ltn_newfail
        mov rcx, rdi
        xor edx, edx
        call commit_anno
        jmp .Ltn_done
.Ltn_newfail:
        AFREE rdi
.Ltn_done:
        mov dword ptr OV(OV_TE_LEN), 0
        inc dword ptr OV(OV_ACT_VER)
.Ltn_ret:
        add rsp, 88
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* int text_at(POINT p, int typed): a press with the text tool. Returns the text under p for the
 * caller to grab as without a tool (a drag moves it, a click types into it on release); the one
 * that was being typed (typed) is typed into at once, as before, and elsewhere a new text begins:
 * then -1. */
FUNC text_at
        PUSHREG rbx
        ALLOC 32
        ENDPROLOG
        mov rbx, rcx
        mov dword ptr [rsp + 56], edx   /* typed, in its home slot */
        call ov_reedit_mode
        cmp eax, OV_REEDIT_OFF
        je .Lta_begin
        cmp eax, OV_REEDIT_NEVER
        je .Lta_begin
        mov rcx, rbx
        call anno_at
        test eax, eax
        js .Lta_begin
        movsxd rdx, eax
        ANNP r8, rdx
        cmp dword ptr [r8 + AN_TOOL], T_TEXT
        jne .Lta_begin
        cmp eax, dword ptr [rsp + 56]
        jne .Lta_ret
        mov ecx, eax
        call text_edit
        jmp .Lta_none
.Lta_begin:
        mov rcx, rbx
        call text_begin
.Lta_none:
        mov eax, -1
.Lta_ret:
        add rsp, 32
        pop rbx
        ret
ENDF

/* void text_insert(const WCHAR *t, int n) */
FUNC text_insert
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        ALLOC 48                        /* [32]: the new capacity */
        ENDPROLOG
        mov rsi, rcx
        movsxd rax, edx
        lea r12, [rcx + rax*2]          /* end */
        test eax, eax
        jle 1f
        call text_sel_cut               /* the new characters replace the selection */
1:      mov ebx, dword ptr OV(OV_TE_LEN)
        mov r15d, ebx                   /* appended from here, then moved to the caret */
        cmp rsi, r12
        jae .Lti_store
        mov rdi, qword ptr OV(OV_TE_BUF)
        mov r13d, dword ptr OV(OV_TE_CAP)
.Lti_loop:
        movzx r14d, word ptr [rsi]
        add rsi, 2
        cmp r14d, 0x0D                  /* \r: dropped */
        je .Lti_next
        cmp r14d, 0x09                  /* \t: a space */
        jne .Lti_ctl
        mov r14d, 0x20
.Lti_ctl:
        cmp r14d, 0x20
        jae .Lti_ok
        cmp r14d, 0x0A                  /* other controls but \n: dropped */
        jne .Lti_next
.Lti_ok:
        cmp ebx, TEXT_MAX
        jge .Lti_store
        lea eax, [rbx + 1]
        cmp eax, r13d
        jl .Lti_put
        lea eax, [r13 + r13]            /* cap = cap ? cap * 2 : 64 */
        mov ecx, 64
        test r13d, r13d
        cmovz eax, ecx
        mov dword ptr [rsp + 32], eax
        mov rcx, rdi
        movsxd rdx, eax
        add rdx, rdx
        call mem_grow
        test rax, rax
        jz .Lti_store
        mov rdi, rax
        mov r13d, dword ptr [rsp + 32]
        mov qword ptr OV(OV_TE_BUF), rdi
        mov dword ptr OV(OV_TE_CAP), r13d
.Lti_put:
        mov word ptr [rdi + rbx*2], r14w
        inc ebx
.Lti_next:
        cmp rsi, r12
        jb .Lti_loop
.Lti_store:
        mov dword ptr OV(OV_TE_LEN), ebx
        movzx ecx, word ptr OV(OV_TE_CARET)
        cmp ecx, r15d
        je 2f
        mov r8, qword ptr OV(OV_TE_BUF) /* [caret, old end) and the new ones swapped: three reversals */
        lea r9, [r8 + rcx*2]
        lea r10, [r8 + r15*2]
        WREV r9, r10
        lea r9, [r8 + r15*2]
        lea r10, [r8 + rbx*2]
        WREV r9, r10
        lea r9, [r8 + rcx*2]
        lea r10, [r8 + rbx*2]
        WREV r9, r10
2:      add ecx, ebx
        sub ecx, r15d
        mov eax, ecx
        shl eax, 16
        or eax, ecx
        mov dword ptr OV(OV_TE_CARET), eax      /* after them, nothing selected */
        inc dword ptr OV(OV_ACT_VER)
        add rsp, 48
        pop r15
        pop r14
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbx
        jmp text_caret_update
ENDF

/* void text_backspace(void): the selection, else the character before the caret (a surrogate
 * pair as one) */
FUNC text_backspace
        ALLOC 40
        ENDPROLOG
        movzx eax, word ptr OV(OV_TE_CARET)
        cmp ax, word ptr OV(OV_TE_ANCHOR)
        jne 1f
        test eax, eax
        jz 2f
        TPREV rax, ecx
        mov word ptr OV(OV_TE_ANCHOR), ax
1:      call text_sel_cut
        add rsp, 40
        jmp text_caret_update
2:      add rsp, 40
        ret
ENDF

/* void text_sel_cut(void): the selected characters taken out; the caret and the anchor where they were */
FUNC text_sel_cut
        PUSHREG rsi
        PUSHREG rdi
        ENDPROLOG
        movzx ecx, word ptr OV(OV_TE_CARET)
        movzx edx, word ptr OV(OV_TE_ANCHOR)
        cmp ecx, edx
        je 2f
        jb 1f
        xchg ecx, edx
1:      mov eax, ecx
        shl eax, 16
        or eax, ecx
        mov dword ptr OV(OV_TE_CARET), eax
        mov r8, qword ptr OV(OV_TE_BUF)
        lea rdi, [r8 + rcx*2]
        lea rsi, [r8 + rdx*2]
        mov eax, dword ptr OV(OV_TE_LEN)
        sub eax, edx                    /* the characters after it */
        sub edx, ecx
        sub dword ptr OV(OV_TE_LEN), edx
        lea ecx, [rax + rax]
        rep movsb
        inc dword ptr OV(OV_ACT_VER)
2:      pop rdi
        pop rsi
        ret
ENDF

/* int text_index_at(POINT p): delegates to ov_text_index_at using exact 2x metrics */
FUNC text_index_at
        ALLOC 56
        ENDPROLOG
        mov qword ptr [rsp + 40], rcx           /* p */
        movzx eax, byte ptr OV(OV_TE_STYLE)
        and eax, TEXT_STYLE_MASK
        shl eax, TEXT_STYLE_SHIFT
        movzx edx, word ptr OV(OV_TE_FONT)
        and edx, TEXT_FONT_MASK
        shl edx, TEXT_FONT_SHIFT
        or eax, edx
        mov edx, dword ptr OV(OV_TE_PX)
        and edx, TEXT_PX_MASK
        or eax, edx
        mov dword ptr [rsp + 32], eax           /* px_packed */
        mov rcx, qword ptr OV(OV_MDC)
        mov rdx, qword ptr OV(OV_TE_BUF)
        mov r8d, dword ptr OV(OV_TE_LEN)
        mov r9, qword ptr OV(OV_TE_POS)
        call ov_text_index_at
        add rsp, 56
        ret
ENDF

/* void text_caret_at(POINT p, bool extend): the caret to the boundary nearest to p; the selection
 * collapsed there, or from the anchor to it (extend: a Shift+press, a drag) */
FUNC text_caret_at
        PUSHREG rbx
        ALLOC 32
        ENDPROLOG
        mov ebx, edx
        call text_index_at
        test ebx, ebx
        jz 1f
        cmp ax, word ptr OV(OV_TE_CARET)
        jne 2f
        add rsp, 32                     /* a drag that reached no other boundary */
        pop rbx
        ret
1:      mov word ptr OV(OV_TE_ANCHOR), ax
2:      mov word ptr OV(OV_TE_CARET), ax
        inc dword ptr OV(OV_ACT_VER)
        add rsp, 32
        pop rbx
        jmp text_caret_update
ENDF

/* bool text_press(POINT p): a press while typing. Inside the text (its box and the margin of the frame
 * drawn around it) the caret goes there (with Shift the selection from the anchor to it) and a drag
 * selects (DR_TSEL): true. Elsewhere false. */
FUNC text_press
        PUSHREG rbx
        ALLOC 96
        ENDPROLOG
        mov rbx, rcx
        lea rcx, [rsp + 56]
        call ov_number_te_box
        test al, al
        jz 0f
        SCALE r8d, .Lk2, xmm0, xmm1
        jmp 3f
0:      lea rcx, [rsp + 56]
        mov r8d, dword ptr OV(OV_TE_LEN)
        TEXTBOX_N 72, 80
        SCALE r8d, .Lk4, xmm0, xmm1
3:      mov ecx, dword ptr [rsp + 56 + RC_L]
        sub ecx, r8d
        cmp ebx, ecx
        jl 1f
        mov ecx, dword ptr [rsp + 56 + RC_R]
        add ecx, r8d
        cmp ebx, ecx
        jge 1f
        mov rax, rbx
        sar rax, 32
        mov ecx, dword ptr [rsp + 56 + RC_T]
        sub ecx, r8d
        cmp eax, ecx
        jl 1f
        mov ecx, dword ptr [rsp + 56 + RC_B]
        add ecx, r8d
        cmp eax, ecx
        jge 1f
        mov ecx, 0x10                   /* VK_SHIFT */
        API GetKeyState
        movzx edx, ax
        shr edx, 15
        mov rcx, rbx
        call text_caret_at
        mov dword ptr OV(OV_DRAG), DR_TSEL
        mov eax, 1
        jmp 2f
1:      xor eax, eax
2:      add rsp, 96
        pop rbx
        ret
ENDF

/* bool text_key(UINT vk, bool ctrl, bool shift): a key while typing. The arrows, Home and End move the
 * caret (Ctrl+Home / Ctrl+End to the text's start / end; Up / Down to the line above / below at the
 * caret's x, from the first / last line to the start / end); Shift extends the selection from the
 * anchor, without it a selection collapses (Left / Right: to its start / end). Delete takes the
 * selection or the character after the caret; Ctrl+A selects everything. false: none of these. */
FUNC text_key
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        ALLOC 88
        ENDPROLOG
        mov ebx, ecx
        mov esi, edx
        mov edi, r8d
        movzx r12d, word ptr OV(OV_TE_CARET)    /* the new caret */
        mov r8, qword ptr OV(OV_TE_BUF)
        mov r9d, dword ptr OV(OV_TE_LEN)
        cmp ebx, 0x41                   /* A */
        je .Lk_all
        cmp ebx, 0x2E                   /* VK_DELETE */
        je .Lk_del
        cmp ebx, 0x24                   /* VK_HOME */
        je .Lk_home
        cmp ebx, 0x23                   /* VK_END */
        je .Lk_end
        cmp ebx, 0x25                   /* VK_LEFT */
        je .Lk_left
        cmp ebx, 0x27                   /* VK_RIGHT */
        je .Lk_right
        cmp ebx, 0x26                   /* VK_UP */
        je .Lk_up
        cmp ebx, 0x28                   /* VK_DOWN */
        je .Lk_down
.Lk_no:
        xor eax, eax
        jmp .Lk_ret
.Lk_all:
        test esi, esi
        jz .Lk_no
        mov word ptr OV(OV_TE_ANCHOR), 0
        mov r12d, r9d
        mov edi, 1                      /* the anchor stays */
        jmp .Lk_set
.Lk_del:
        cmp r12w, word ptr OV(OV_TE_ANCHOR)
        jne 1f
        cmp r12d, r9d
        jae .Lk_yes
        TNEXT r12, eax, r9
        mov word ptr OV(OV_TE_ANCHOR), r12w
1:      call text_sel_cut
        jmp .Lk_moved
.Lk_left:
        test edi, edi
        jnz 1f
        movzx eax, word ptr OV(OV_TE_ANCHOR)
        cmp eax, r12d
        je 1f
        cmovb r12d, eax
        jmp .Lk_set
1:      test r12d, r12d
        jz .Lk_set
        TPREV r12, eax
        jmp .Lk_set
.Lk_right:
        test edi, edi
        jnz 1f
        movzx eax, word ptr OV(OV_TE_ANCHOR)
        cmp eax, r12d
        je 1f
        cmova r12d, eax
        jmp .Lk_set
1:      cmp r12d, r9d
        jae .Lk_set
        TNEXT r12, eax, r9
        jmp .Lk_set
.Lk_home:
        test esi, esi
        jnz .Lk_first
1:      test r12d, r12d
        jz .Lk_set
        cmp word ptr [r8 + r12*2 - 2], 10
        je .Lk_set
        dec r12d
        jmp 1b
.Lk_end:
        test esi, esi
        jnz .Lk_last
1:      cmp r12d, r9d
        jae .Lk_set
        cmp word ptr [r8 + r12*2], 10
        je .Lk_set
        inc r12d
        jmp 1b
.Lk_up:
        mov eax, r12d
1:      test eax, eax
        jz .Lk_first
        dec eax
        cmp word ptr [r8 + rax*2], 10
        jne 1b
        mov ebx, -1                     /* the line above: the caret's y - 1 */
        jmp .Lk_vert
.Lk_first:
        xor r12d, r12d
        jmp .Lk_set
.Lk_down:
        mov eax, r12d
1:      cmp eax, r9d
        jae .Lk_last
        cmp word ptr [r8 + rax*2], 10
        je 2f
        inc eax
        jmp 1b
.Lk_last:
        mov r12d, r9d
        jmp .Lk_set
2:      xor ebx, ebx                    /* the line below: the caret's y + the line height */
.Lk_vert:
        lea rcx, [rsp + 56]
        TEXTBOX_TE 72, 80
        mov eax, dword ptr [rsp + 76]
        test ebx, ebx
        cmovz ebx, dword ptr [rsp + 80]
        add eax, ebx
        shl rax, 32
        mov ecx, dword ptr [rsp + 72]
        or rcx, rax
        call text_index_at
        mov r12d, eax
.Lk_set:
        mov word ptr OV(OV_TE_CARET), r12w
        test edi, edi
        jnz .Lk_moved
        mov word ptr OV(OV_TE_ANCHOR), r12w
.Lk_moved:
        inc dword ptr OV(OV_ACT_VER)
        call text_caret_update
.Lk_yes:
        mov eax, 1
.Lk_ret:
        add rsp, 88
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void text_sel_paint(const Surf *s, HDC dc): delegates to ov_text_sel_paint */
FUNC text_sel_paint
        ALLOC 72
        ENDPROLOG
        mov eax, dword ptr OV(OV_TE_LEN)
        mov dword ptr [rsp + 32], eax           /* len */
        mov rax, qword ptr OV(OV_TE_POS)
        mov qword ptr [rsp + 40], rax           /* pos */
        movzx eax, byte ptr OV(OV_TE_STYLE)
        and eax, TEXT_STYLE_MASK
        shl eax, TEXT_STYLE_SHIFT
        movzx r10d, word ptr OV(OV_TE_FONT)
        and r10d, TEXT_FONT_MASK
        shl r10d, TEXT_FONT_SHIFT
        or eax, r10d
        mov r10d, dword ptr OV(OV_TE_PX)
        and r10d, TEXT_PX_MASK
        or eax, r10d
        mov dword ptr [rsp + 48], eax           /* px_packed */
        movzx eax, word ptr OV(OV_TE_CARET)
        mov dword ptr [rsp + 56], eax           /* caret */
        movzx eax, word ptr OV(OV_TE_ANCHOR)
        mov dword ptr [rsp + 64], eax           /* anchor */
        mov r8, qword ptr OV(OV_MDC)
        mov r9, qword ptr OV(OV_TE_BUF)
        call ov_text_sel_paint
        add rsp, 72
        ret
ENDF

/* void text_paste(void): the clipboard's text up to its terminator */
FUNC text_paste
        PUSHREG rbx
        PUSHREG rsi
        ALLOC 40
        ENDPROLOG
        mov rcx, qword ptr OV(OV_HWND)
        API OpenClipboard
        test eax, eax
        jz .Ltp_ret
        mov ecx, W_CF_UNICODETEXT
        API GetClipboardData
        test rax, rax
        jz .Ltp_close
        mov rbx, rax
        mov rcx, rax
        API GlobalLock
        test rax, rax
        jz .Ltp_close
        mov rsi, rax
        mov rcx, rbx
        API GlobalSize
        shr rax, 1                      /* WCHARs that fit */
        xor edx, edx                    /* n */
        pxor xmm1, xmm1
        cmp rax, 8
        jb .Ltp_tail
        lea r8, [rax - 8]
.Ltp_vec:                               /* eight at a time, inside the block */
        movdqu xmm0, xmmword ptr [rsi + rdx*2]
        pcmpeqw xmm0, xmm1
        pmovmskb ecx, xmm0
        test ecx, ecx
        jnz .Ltp_zero
        add rdx, 8
        cmp rdx, r8
        jbe .Ltp_vec
.Ltp_tail:
        cmp rdx, rax
        jae .Ltp_len
        cmp word ptr [rsi + rdx*2], 0
        je .Ltp_len
        inc rdx
        jmp .Ltp_tail
.Ltp_zero:
        bsf ecx, ecx
        shr ecx, 1
        add rdx, rcx
.Ltp_len:
        mov rcx, rsi
        call text_insert
        mov rcx, rbx
        API GlobalUnlock
.Ltp_close:
        API CloseClipboard
.Ltp_ret:
        add rsp, 40
        pop rsi
        pop rbx
        ret
ENDF
