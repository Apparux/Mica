/* ov_show.S: the capture overlay's lifetime: showing the overlay (ov_begin, the
 * hotkey-to-screen path), ending it, and the output image and finish (copy, save,
 * pin, color picker, screen ruler). State transitions, edge hit testing, cursors,
 * drawing/drag and toolbar dispatch live in ov_action.S.
 *
 * The order of the window, DWM and composition calls decides what is on screen:
 * with composition the overlay is transparent until the first commit, with GDI it
 * stays cloaked until the first full paint, so it never shows up in its own
 * screenshot and appears in one composition frame.
 *
 * What makes it fast: ov_begin reads each virtual-screen metric once; finish hides
 * the overlay before it builds the output, so it goes away sooner; output_image
 * skips the screenshot copy when the canvas covers the whole selection; inv,
 * inv_ring, ring_w and S are inlined. */
#include "core/asm.inc"
#include "overlay/ov_layout.inc"
#include "core/lang.inc"

/* ---- Windows values ------------------------------------------------------------------ */
#define W_DWMWA_CLOAK 13
#define W_DWMWA_TRANSITIONS_FORCEDISABLED 3
#define W_WM_NCDESTROY 0x0082
#define W_HWND_TOPMOST -1
#define W_SWP_SHOW 0x50                 /* SWP_NOACTIVATE | SWP_SHOWWINDOW */
#define W_SWP_SHRINK 0x94               /* SWP_NOZORDER | SWP_NOACTIVATE | SWP_HIDEWINDOW */
#define W_SW_HIDE 0
#define W_SM_XVIRTUALSCREEN 76
#define W_SM_YVIRTUALSCREEN 77
#define W_SM_CXVIRTUALSCREEN 78
#define W_SM_CYVIRTUALSCREEN 79
#define W_CREATE_SUSPENDED 4
#define W_INFINITE 0xFFFFFFFF
#define W_SRCCOPY 0x00CC0020
#define W_SI_NPROC 32                   /* SYSTEM_INFO.dwNumberOfProcessors */
#define W_SI_BYTES 48
#define W_MB_SAVEFAIL 0x40010           /* MB_OK | MB_ICONERROR | MB_TOPMOST */
#define W_PATH_CAP 520                  /* MAX_PATH * 2 */

#define OV(f) [rip + O + (f)]

/* the code below relies on these neighbours */
.if OV_RUBBER - OV_LDOWN - 1
        .error "ldown and rubber are no longer adjacent bytes"
.endif
.if OV_TIP - OV_HOVER - 4
        .error "hover and tip are no longer adjacent ints"
.endif
.if OV_HOVER - OV_TE - 48
        .error "te is no longer 48 bytes"
.endif

        .section .rdata$ov_show,"dr"
        .balign 4
.Lf1_5: .long 0x3FC00000                /* 1.5f */
.Lf7:   .long 0x40E00000                /* 7.0f */
        .balign 2
/* L"#%06X" */
.Lw_hex: .short 0x0023, 0x0025, 0x0030, 0x0036, 0x0058, 0
/* L"%d, %d, %d" */
.Lw_dec: .short 0x0025, 0x0064, 0x002C, 0x0020, 0x0025, 0x0064, 0x002C, 0x0020, 0x0025, 0x0064, 0
/* L"Mica" */
.Lw_title: .short 0x004D, 0x0069, 0x0063, 0x0061, 0
/* L"NonRudeHWND" */
.Lw_non_rude: .short 0x004E, 0x006F, 0x006E, 0x0052, 0x0075, 0x0064, 0x0065, 0x0048, 0x0057, 0x004E, 0x0044, 0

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

/* inv(O.vis.<off>): InvalidateRect(O.hwnd, &rect, FALSE) unless the rect is empty.
 * Clobbers the volatile registers. */
.macro INV_VIS off
        lea rdx, [rip + O + OV_VIS + \off]
        mov eax, dword ptr [rdx + RC_R]
        cmp eax, dword ptr [rdx + RC_L]
        jle 97f
        mov eax, dword ptr [rdx + RC_B]
        cmp eax, dword ptr [rdx + RC_T]
        jle 97f
        mov rcx, qword ptr OV(OV_HWND)
        xor r8d, r8d
        API InvalidateRect
97:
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

/* ---- showing / ending ---------------------------------------------------------------- */

/* void force_foreground(HWND h) */
FUNC force_foreground
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ALLOC 32
        ENDPROLOG
        mov rbx, rcx
        API SetForegroundWindow
        API GetForegroundWindow
        cmp rax, rbx
        je .Lff_focus
        test rax, rax
        jz .Lff_focus
        mov rcx, rax
        xor edx, edx
        API GetWindowThreadProcessId
        mov esi, eax                    /* ft */
        test eax, eax
        jz .Lff_focus
        API GetCurrentThreadId
        mov edi, eax                    /* me */
        cmp esi, edi
        je .Lff_focus
        mov ecx, edi
        mov edx, esi
        mov r8d, 1
        API AttachThreadInput
        test eax, eax
        jz .Lff_focus
        mov rcx, rbx
        API BringWindowToTop
        mov rcx, rbx
        API SetForegroundWindow
        mov ecx, edi
        mov edx, esi
        xor r8d, r8d
        API AttachThreadInput
.Lff_focus:
        mov rcx, rbx
        add rsp, 32
        pop rdi
        pop rsi
        pop rbx
        jmp qword ptr [rip + __imp_SetFocus]
ENDF

/* Invalidate what the first frame leaves to WM_PAINT: the frame ring around the
 * bright area (inv_ring(v->bright, ring_w())) and the UI panels. */
SFUNC inv_ui
        PUSHREG rbx
        PUSHREG rsi
        ALLOC 56
        ENDPROLOG
        SPX ebx, .Lf1_5                 /* border_t() */
        SPX esi, .Lf7                   /* handle_sz() = S(7) | 1 */
        or esi, 1
        lea ebx, [rbx + rsi + 3]        /* d = ring_w() */
        mov eax, dword ptr OV(OV_VIS + VIS_BRIGHT + RC_R)
        cmp eax, dword ptr OV(OV_VIS + VIS_BRIGHT + RC_L)
        jle .Lui_panels
        mov eax, dword ptr OV(OV_VIS + VIS_BRIGHT + RC_B)
        cmp eax, dword ptr OV(OV_VIS + VIS_BRIGHT + RC_T)
        jle .Lui_panels
        xor esi, esi                    /* the four sides: top, bottom, left, right */
.Lui_side:
        mov r8d, dword ptr OV(OV_VIS + VIS_BRIGHT + RC_L)
        mov r9d, dword ptr OV(OV_VIS + VIS_BRIGHT + RC_T)
        mov r10d, dword ptr OV(OV_VIS + VIS_BRIGHT + RC_R)
        mov r11d, dword ptr OV(OV_VIS + VIS_BRIGHT + RC_B)
        mov eax, r8d
        sub eax, ebx
        mov dword ptr [rsp + 32 + RC_L], eax    /* l - d (top, bottom, left) */
        mov eax, r9d
        sub eax, ebx
        mov dword ptr [rsp + 32 + RC_T], eax    /* t - d (top, left, right) */
        lea eax, [r10 + rbx]
        mov dword ptr [rsp + 32 + RC_R], eax    /* r + d (top, bottom, right) */
        lea eax, [r11 + rbx]
        mov dword ptr [rsp + 32 + RC_B], eax    /* b + d (bottom, left, right) */
        cmp esi, 1
        jb .Lui_top
        je .Lui_bottom
        cmp esi, 2
        je .Lui_left
        mov eax, r10d                   /* right: {r - d, t - d, r + d, b + d} */
        sub eax, ebx
        mov dword ptr [rsp + 32 + RC_L], eax
        jmp .Lui_inv
.Lui_top:                               /* {l - d, t - d, r + d, t + d} */
        lea eax, [r9 + rbx]
        mov dword ptr [rsp + 32 + RC_B], eax
        jmp .Lui_inv
.Lui_bottom:                            /* {l - d, b - d, r + d, b + d} */
        mov eax, r11d
        sub eax, ebx
        mov dword ptr [rsp + 32 + RC_T], eax
        jmp .Lui_inv
.Lui_left:                              /* {l - d, t - d, l + d, b + d} */
        lea eax, [r8 + rbx]
        mov dword ptr [rsp + 32 + RC_R], eax
.Lui_inv:
        mov rcx, qword ptr OV(OV_HWND)
        lea rdx, [rsp + 32]
        xor r8d, r8d
        API InvalidateRect
        inc esi
        cmp esi, 4
        jb .Lui_side
.Lui_panels:
        INV_VIS VIS_LABEL
        INV_VIS VIS_MAG
        INV_VIS VIS_TB
        INV_VIS VIS_PB
        INV_VIS VIS_TIP
        INV_VIS VIS_ACT
        add rsp, 56
        pop rsi
        pop rbx
        ret
ENDF

/* First frame with GDI: the backdrop of the whole virtual screen is composed and
 * blitted by two threads at once, each with its own band buffer and window DC
 * (measured: 2 beats 1 and 4, GDI serializes concurrent blits).
 * DWORD WINAPI paint_worker(void *arg): arg = PaintJob {int k, n}, paints the
 * bands k, k + n, k + 2n ... */
#define PW_H 72                         /* height of the current band */
#define PW_OWN 80                       /* Img */
#define PW_SURF 120                     /* Surf */
#define PW_RECT 160                     /* RECT, compose_base's copy */
#define PW_FRAME 176
FUNC paint_worker
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        ALLOC PW_FRAME
        ENDPROLOG
        mov rsi, rcx                    /* j */
        lea rbx, OV(OV_BAND)            /* band */
        mov r12d, dword ptr [rcx]       /* b = j->k */
        test r12d, r12d
        jz .Lpw_dc
        lea rcx, [rsp + PW_OWN]
        mov edx, dword ptr OV(OV_SHOT + SHOT_VW)
        mov r8d, BAND_H
        call img_create
        test al, al
        jz .Lpw_fail
        lea rbx, [rsp + PW_OWN]
.Lpw_dc:
        mov rcx, qword ptr OV(OV_HWND)
        API GetDC
        mov rdi, rax                    /* wdc */
        mov eax, dword ptr OV(OV_SHOT + SHOT_VH)
        add eax, BAND_H - 1             /* nb = (vh + BAND_H - 1) / BAND_H */
        cdq
        and edx, BAND_H - 1
        add eax, edx
        sar eax, 6
        mov r13d, eax
        mov r14d, dword ptr [rsi + 4]   /* n */
        cmp r12d, r13d
        jge .Lpw_done
.Lpw_band:
        mov r15d, r12d
        shl r15d, 6                     /* B.top = b * BAND_H */
        lea eax, [r15 + BAND_H]
        mov ecx, dword ptr OV(OV_SHOT + SHOT_VH)
        cmp eax, ecx
        cmovg eax, ecx                  /* B.bottom */
        mov edx, eax
        sub edx, r15d
        mov dword ptr [rsp + PW_H], edx
        mov ecx, dword ptr OV(OV_SHOT + SHOT_VW)
        mov rdx, qword ptr [rbx + IMG_PX]
        mov qword ptr [rsp + PW_SURF + SURF_PX], rdx
        mov edx, dword ptr [rbx + IMG_W]
        mov dword ptr [rsp + PW_SURF + SURF_STRIDE], edx
        mov dword ptr [rsp + PW_SURF + SURF_OX], 0
        mov dword ptr [rsp + PW_SURF + SURF_OY], r15d
        mov dword ptr [rsp + PW_SURF + SURF_CL], 0
        mov dword ptr [rsp + PW_SURF + SURF_CT], r15d
        mov dword ptr [rsp + PW_SURF + SURF_CR], ecx
        mov dword ptr [rsp + PW_SURF + SURF_CB], eax
        mov dword ptr [rsp + PW_RECT + RC_L], 0
        mov dword ptr [rsp + PW_RECT + RC_T], r15d
        mov dword ptr [rsp + PW_RECT + RC_R], ecx
        mov dword ptr [rsp + PW_RECT + RC_B], eax
        lea rcx, [rsp + PW_SURF]
        lea rdx, [rsp + PW_RECT]
        call compose_base
        mov eax, dword ptr [rsp + PW_H] /* BitBlt(wdc, 0, top, vw, h, band->dc, 0, 0, SRCCOPY) */
        mov qword ptr [rsp + 32], rax
        mov rax, qword ptr [rbx + IMG_DC]
        mov qword ptr [rsp + 40], rax
        mov qword ptr [rsp + 48], 0
        mov qword ptr [rsp + 56], 0
        mov dword ptr [rsp + 64], W_SRCCOPY
        mov rcx, rdi
        xor edx, edx
        mov r8d, r15d
        mov r9d, dword ptr OV(OV_SHOT + SHOT_VW)
        API BitBlt
        add r12d, r14d
        cmp r12d, r13d
        jl .Lpw_band
.Lpw_done:
        API GdiFlush
        mov rcx, qword ptr OV(OV_HWND)
        mov rdx, rdi
        API ReleaseDC
        cmp dword ptr [rsi], 0
        je .Lpw_ok
        lea rcx, [rsp + PW_OWN]
        call img_destroy
.Lpw_ok:
        xor eax, eax
        jmp .Lpw_ret
.Lpw_fail:
        mov eax, 1
.Lpw_ret:
        add rsp, PW_FRAME
        pop r15
        pop r14
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void paint_all(void): the first GDI frame, then the UI through WM_PAINT */
#define PA_SI 48                        /* SYSTEM_INFO */
#define PA_JOBS 96                      /* PaintJob[2] */
#define PA_CODE 112
HFUNC paint_all, 32
        PUSHREG rbx
        PUSHREG rsi
        ALLOC 120
        ENDPROLOG
        lea rcx, [rsp + PA_SI]
        API GetSystemInfo
        xor esi, esi                    /* started */
        cmp dword ptr [rsp + PA_SI + W_SI_NPROC], 2
        jl .Lpa_jobs                    /* CLAMPI(n, 1, 2) == 1 */
        mov dword ptr [rsp + PA_JOBS + 8], 1    /* jobs[1].k */
        xor ecx, ecx
        xor edx, edx
        lea r8, [rip + paint_worker]
        lea r9, [rsp + PA_JOBS + 8]
        mov qword ptr [rsp + 32], W_CREATE_SUSPENDED
        mov qword ptr [rsp + 40], 0
        API CreateThread
        mov rbx, rax
        test rax, rax
        jz .Lpa_jobs
        mov esi, 1
.Lpa_jobs:
        lea eax, [rsi + 1]              /* n = started + 1 */
        mov dword ptr [rsp + PA_JOBS], 0
        mov dword ptr [rsp + PA_JOBS + 4], eax
        mov dword ptr [rsp + PA_JOBS + 8], 1
        mov dword ptr [rsp + PA_JOBS + 12], eax
        test esi, esi
        jz .Lpa_own
        mov rcx, rbx
        API ResumeThread
.Lpa_own:
        lea rcx, [rsp + PA_JOBS]
        call paint_worker
        test esi, esi
        jz .Lpa_ok
        mov rcx, rbx
        mov edx, W_INFINITE
        API WaitForSingleObject
        mov dword ptr [rsp + PA_CODE], 1
        mov rcx, rbx
        lea rdx, [rsp + PA_CODE]
        API GetExitCodeThread
        mov rcx, rbx
        API CloseHandle
        cmp dword ptr [rsp + PA_CODE], 0
        je .Lpa_ok
        mov rcx, qword ptr OV(OV_HWND)  /* a worker had no buffer: paint everything normally */
        xor edx, edx
        xor r8d, r8d
        API InvalidateRect
        jmp .Lpa_update
.Lpa_ok:
        mov rcx, qword ptr OV(OV_HWND)
        xor edx, edx
        API ValidateRect
        call inv_ui
.Lpa_update:
        mov rcx, qword ptr OV(OV_HWND)
        add rsp, 120
        pop rsi
        pop rbx
        jmp qword ptr [rip + __imp_UpdateWindow]
ENDF

/* void show_overlay(void). With GDI, and with composition when the window was hidden
 * meanwhile (the save dialog was cancelled), the window is shown cloaked and
 * uncloaked once its content is there (a hidden window is not painted). */
#define SO_VAL 56                       /* BOOL for DWM, or RECT for pr_dim */
#define SO_T1 72
FUNC show_overlay
        PUSHREG rbx
        ALLOC 80
        ENDPROLOG
        mov ebx, 1                      /* cloak */
        cmp byte ptr OV(OV_DC), 0
        je .Lso_show
        mov rcx, qword ptr OV(OV_HWND)
        API IsWindowVisible
        xor ebx, ebx
        test eax, eax
        jnz .Lso_dc
        mov ebx, 1
.Lso_show:
        mov dword ptr [rsp + SO_VAL], 1
        mov rcx, qword ptr OV(OV_HWND)
        mov edx, W_DWMWA_CLOAK
        lea r8, [rsp + SO_VAL]
        mov r9d, 4
        API DwmSetWindowAttribute
        mov eax, dword ptr OV(OV_SHOT + SHOT_VW)
        mov qword ptr [rsp + 32], rax
        mov eax, dword ptr OV(OV_SHOT + SHOT_VH)
        mov qword ptr [rsp + 40], rax
        mov qword ptr [rsp + 48], W_SWP_SHOW
        mov rcx, qword ptr OV(OV_HWND)
        mov rdx, W_HWND_TOPMOST
        mov r8d, dword ptr OV(OV_SHOT + SHOT_VX)
        mov r9d, dword ptr OV(OV_SHOT + SHOT_VY)
        API SetWindowPos
        cmp byte ptr OV(OV_DC), 0
        je .Lso_gdi
.Lso_dc:
        /* transparent: DWM composes the screenshot and the dimming; paint only the
         * UI. Everything appears at once with the commit. */
        call now_ms
        movsd qword ptr [rsp + SO_T1], xmm0
        lea rcx, OV(OV_VIS)
        call compute_visual
        movups xmm0, xmmword ptr OV(OV_VIS + VIS_BRIGHT)
        movups xmmword ptr [rsp + SO_VAL], xmm0
        lea rcx, [rsp + SO_VAL]
        call pr_dim
        /* Shown by ov_begin (ebx 0): Windows marks the whole new window for painting,
         * but the UI layer is still transparent from pr_end, so only the UI parts
         * need painting. Repainting all of it cost 10 to 15 ms per capture (13.8
         * million pixels uploaded). Shown again from hidden (ebx 1): the layer holds
         * the old picture, so the full repaint stays. */
        test ebx, ebx
        jz .Lso_validate
        cmp byte ptr OV(OV_PICK_SMALL), 0
        je 1f
.Lso_validate:
        mov rcx, qword ptr OV(OV_HWND)
        xor edx, edx
        API ValidateRect
1:      call inv_ui
        mov rcx, qword ptr OV(OV_HWND)
        API UpdateWindow
        call pr_commit                  /* also when nothing needed painting */
        jmp .Lso_uncloak
.Lso_gdi:
        call now_ms
        movsd qword ptr [rsp + SO_T1], xmm0
        lea rcx, OV(OV_VIS)
        call compute_visual
        call paint_all
.Lso_uncloak:
        test ebx, ebx
        jz .Lso_visible
        mov dword ptr [rsp + SO_VAL], 0
        mov rcx, qword ptr OV(OV_HWND)
        mov edx, W_DWMWA_CLOAK
        lea r8, [rsp + SO_VAL]
        mov r9d, 4
        API DwmSetWindowAttribute
.Lso_visible:
        call now_ms
        movsd qword ptr OV(OV_T_VISIBLE), xmm0
        cmp byte ptr OV(OV_PIXELS), 0
        jne 2f
        lea rcx, OV(OV_SHOT)
        call shot_stage                 /* the GPU reads the frames back while the focus is taken */
2:
        mov rcx, qword ptr OV(OV_HWND)
        call force_foreground
        mov rcx, qword ptr OV(OV_CUR)
        call cursor_for
        mov rcx, rax
        API SetCursor
        call now_ms
        movsd xmm1, qword ptr OV(OV_T_VISIBLE)
        subsd xmm0, xmm1
        movsd qword ptr OV(OV_T + OVT_FOCUS), xmm0
        subsd xmm1, qword ptr [rsp + SO_T1]
        movsd qword ptr OV(OV_T + OVT_PAINT), xmm1
        add rsp, 80
        pop rbx
        ret
ENDF

/* void hide_overlay(void) */
FUNC hide_overlay
        ENDPROLOG
        mov rcx, qword ptr OV(OV_HWND)
        xor edx, edx                    /* SW_HIDE */
        jmp qword ptr [rip + __imp_ShowWindow]
ENDF

/* void release_capture(void): ReleaseCapture sends WM_CAPTURECHANGED at once;
 * that handler must only react to capture being taken away, not to ours. */
FUNC release_capture
        ALLOC 40
        ENDPROLOG
        API GetCapture
        cmp rax, qword ptr OV(OV_HWND)
        jne .Lrc_ret
        mov byte ptr OV(OV_RELEASING), 1
        API ReleaseCapture
        mov byte ptr OV(OV_RELEASING), 0
.Lrc_ret:
        add rsp, 40
        ret
ENDF

/* void ov_cancel(void) */
FUNC ov_cancel
        ALLOC 56
        ENDPROLOG
        cmp byte ptr OV(OV_ACTIVE), 0
        je .Lca_ret
        cmp dword ptr [rip + g_log_enabled], 0
        je .Lca_nolog
        mov ecx, dword ptr OV(OV_PHASE)
        call log_ov_cancel
.Lca_nolog:
        cmp byte ptr [rip + ov_picture], 0
        je 1f
        call ov_picture_leave           /* what was edited is back before the overlay goes */
        jmp 2f
1:      call capture_closing            /* for the caller of `capture` (main.c) */
2:
        cmp byte ptr OV(OV_PICKER), 0   /* only the picker hides the overlay from captures */
        je .Lca_wda
        mov rcx, qword ptr OV(OV_HWND_GDI)
        xor edx, edx
        API SetWindowDisplayAffinity    /* WDA_NONE: a normal capture may show the overlay */
        mov rcx, qword ptr OV(OV_HWND_DC)
        test rcx, rcx
        jz .Lca_wda
        xor edx, edx
        API SetWindowDisplayAffinity
.Lca_wda:
        mov byte ptr OV(OV_PICKER), 0
        mov byte ptr OV(OV_RULER), 0
        mov byte ptr OV(OV_RULER_ON), 0
        mov dword ptr OV(OV_RULER_DRAG), 0
        mov byte ptr OV(OV_PICK_SKIP), 0
        mov byte ptr OV(OV_PICK_SMALL), 0
        mov byte ptr OV(OV_EXPANDING), 0
        mov byte ptr OV(OV_EXPAND_SKIP), 0
        SNAP_END
        call ov_popup_hide_all
        call ov_preview_hide
        call ov_quick_mark_cancel
        call ov_assist_reset
        call ov_style_flush
        call ov_pen_cursor_free
        mov byte ptr [rip + ov_esc_down], 0
        cmp byte ptr [rip + ocr_panel_on], 0
        je .Lca_nopanel
        call ocr_hide                   /* the text panel goes with the capture */
.Lca_nopanel:
        call ov_history_leave
        cmp byte ptr OV(OV_TE_ON), 0
        je .Lca_timer
        mov byte ptr OV(OV_TE_ON), 0
        API DestroyCaret
        mov rcx, qword ptr OV(OV_HWND)  /* composition mode blinks the caret it draws */
        mov edx, TIMER_CARET
        API KillTimer
        mov rcx, qword ptr OV(OV_HWND)
        xor edx, edx
        API ImmAssociateContext
.Lca_timer:
        mov rcx, qword ptr OV(OV_HWND)
        mov edx, TIMER_TIP
        API KillTimer
        call release_capture
        mov rcx, qword ptr OV(OV_HWND)  /* hide_overlay() */
        xor edx, edx
        API ShowWindow
        cmp byte ptr OV(OV_DC), 0
        je .Lca_shrink
        call pr_end
.Lca_shrink:                            /* so the system frees the full-screen redirection surface */
        mov qword ptr [rsp + 32], 1
        mov qword ptr [rsp + 40], 1
        mov qword ptr [rsp + 48], W_SWP_SHRINK
        mov rcx, qword ptr OV(OV_HWND)
        xor edx, edx
        xor r8d, r8d
        xor r9d, r9d
        API SetWindowPos
        call annos_reset
        mov rcx, qword ptr OV(OV_ANN)
        call mem_free
        mov qword ptr OV(OV_ANN), 0
        mov dword ptr OV(OV_ANN_CAP), 0
        mov rcx, qword ptr OV(OV_OPS)
        call mem_free
        mov qword ptr OV(OV_OPS), 0
        mov dword ptr OV(OV_OPS_CAP), 0
        mov rcx, qword ptr OV(OV_TE_BUF)
        call mem_free
        xorps xmm0, xmm0
        movups xmmword ptr OV(OV_TE), xmm0
        movups xmmword ptr OV(OV_TE + 16), xmm0
        movups xmmword ptr OV(OV_TE + 32), xmm0
        call canvas_free
        lea rcx, OV(OV_BAND)
        call img_destroy
        lea rcx, OV(OV_SHOT)
        call shot_free
        mov rcx, qword ptr OV(OV_WIN)
        call mem_free
        mov qword ptr OV(OV_WIN), 0
        mov dword ptr OV(OV_NWIN), 0
        mov rcx, qword ptr OV(OV_FBUF)
        call mem_free
        mov qword ptr OV(OV_FBUF), 0
        mov dword ptr OV(OV_FBUF_CAP), 0
        call free_fonts
        call draw_release
        mov byte ptr [rip + ov_auto_copy], 0
        mov byte ptr [rip + ov_picture], 0
        mov byte ptr OV(OV_ACTIVE), 0
.Lca_ret:
        add rsp, 56
        ret
ENDF

/* bool ov_active(void) */
FUNC ov_active
        ENDPROLOG
        movzx eax, byte ptr OV(OV_ACTIVE)
        ret
ENDF

/* bool ov_last_timing(OvTiming *t): false before the first capture */
FUNC ov_last_timing
        ENDPROLOG
        movups xmm0, xmmword ptr OV(OV_T)
        movups xmm1, xmmword ptr OV(OV_T + 16)
        mov rax, qword ptr OV(OV_T + 32)
        movups xmmword ptr [rcx], xmm0
        movups xmmword ptr [rcx + 16], xmm1
        mov qword ptr [rcx + 32], rax
        xorpd xmm1, xmm1
        xor eax, eax
        ucomisd xmm0, xmm1              /* t.total > 0 */
        seta al
        ret
ENDF

/* void frame_cb(void *ctx, int i, void *dev, void *tex): a duplicated frame,
 * while it is held: copy it to the screen surface (GPU to GPU). */
FUNC frame_cb
        PUSHREG rbx
        ALLOC 48
        ENDPROLOG
        cmp edx, SHOT_MAX_TILES
        jae .Lfc_ret                    /* i < 0 || i >= SHOT_MAX_TILES */
        mov ebx, edx
        imul rax, rbx, TILE_BYTES
        lea rcx, OV(OV_SHOT + SHOT_TILE + TILE_RC)
        movups xmm0, xmmword ptr [rcx + rax]
        movups xmmword ptr [rsp + 32], xmm0
        mov ecx, ebx
        lea rdx, [rsp + 32]
        call pr_tile_gpu                /* r8 = dev, r9 = tex as they came */
        lea rcx, OV(OV_TILE_GPU)
        mov byte ptr [rcx + rbx], al
.Lfc_ret:
        add rsp, 48
        pop rbx
        ret
ENDF

/* bool ov_begin_ex(int mode): start an interactive capture; false if busy or failed.
 * The overlay is shown during the capture without appearing in it: with
 * composition transparent (nothing committed yet), and its appearance is what
 * makes DWM present the frame; with GDI cloaked (cloaked windows are not
 * composed). The window enumeration runs on a thread meanwhile. mode 1 is the
 * picker, mode 2 the screen ruler, mode 3 a recording: the picked area is recorded
 * at once. 1 and 2 stay open without a selection or editing.
 * The ruler always uses GDI: its line and guides need the whole picture. */
#define BG_CLOAK 56
#define BG_SHOW 64                      /* ShotShow */
#define BG_T0 96
#define BG_PT 104
FUNC ov_begin_ex
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        PUSHREG r15
        ALLOC 112
        ENDPROLOG
        xor eax, eax
        cmp byte ptr OV(OV_ACTIVE), 0
        jne .Lbg_ret
        mov byte ptr OV(OV_RULER), 0
        mov byte ptr OV(OV_PICKER), 0
        mov byte ptr OV(OV_RECORD), 0
        cmp ecx, 3
        je .Lbg_record_mode
        cmp ecx, 1
        jb .Lbg_flags
        cmp ecx, 2
        je .Lbg_ruler_mode
        mov byte ptr OV(OV_PICKER), 1
        jmp .Lbg_flags
.Lbg_record_mode:
        mov byte ptr OV(OV_RECORD), 1
        jmp .Lbg_flags
.Lbg_ruler_mode:
        mov byte ptr OV(OV_RULER), 1
.Lbg_flags:
        mov byte ptr OV(OV_PICK_SKIP), 0
        call now_ms
        movsd qword ptr [rsp + BG_T0], xmm0
        mov ecx, W_SM_XVIRTUALSCREEN
        API GetSystemMetrics
        mov r12d, eax
        mov ecx, W_SM_YVIRTUALSCREEN
        API GetSystemMetrics
        mov r13d, eax
        mov ecx, W_SM_CXVIRTUALSCREEN
        API GetSystemMetrics
        mov r14d, eax
        mov ecx, W_SM_CYVIRTUALSCREEN
        API GetSystemMetrics
        mov r15d, eax
        /* composition when a GPU is there: the frame goes straight to the screen and
         * is read back only after the overlay is visible; otherwise GDI painting */
        xor edi, edi                    /* O.dc */
        cmp byte ptr OV(OV_RULER), 0    /* the ruler needs the whole picture in one surface */
        jne .Lbg_mode
        mov rcx, qword ptr OV(OV_HWND_DC)
        test rcx, rcx
        jz .Lbg_mode
        call pr_setup
        test al, al
        jz .Lbg_mode
        mov ecx, r14d
        mov edx, r15d
        cmp byte ptr OV(OV_PICKER), 0
        je .Lbg_pr
        call pr_pick_begin
        jmp .Lbg_pred
.Lbg_pr:
        call pr_begin
.Lbg_pred:
        movzx edi, al
.Lbg_mode:
        mov byte ptr OV(OV_DC), dil
        mov rax, qword ptr OV(OV_HWND_GDI)
        test edi, edi
        cmovnz rax, qword ptr OV(OV_HWND_DC)
        mov qword ptr OV(OV_HWND), rax
        mov byte ptr OV(OV_PIXELS), 0
        mov byte ptr OV(OV_PICK_SMALL), 0
        mov qword ptr OV(OV_PICK_MON), 0
        mov qword ptr OV(OV_PICK_MON + 8), 0
        xorps xmm0, xmm0
        movups xmmword ptr OV(OV_TILE_GPU), xmm0
        mov qword ptr OV(OV_WIN), 0
        mov dword ptr OV(OV_NWIN), 0
        /* the picker does not grab the whole screen: one small BitBlt tile follows
         * the cursor. Its overlay is hidden from capture, so the tile is the desktop. */
        cmp byte ptr OV(OV_PICKER), 0
        je .Lbg_full
        test edi, edi
        jz .Lbg_full
        mov rcx, qword ptr OV(OV_HWND)
        mov edx, 0x11                   /* WDA_EXCLUDEFROMCAPTURE */
        API SetWindowDisplayAffinity
        test eax, eax
        jz .Lbg_pickfail
        lea rcx, OV(OV_SHOT)
        call shot_pick_init
        test al, al
        jnz .Lbg_picksmall
        /* the small-tile path could not start: restore the normal UI layers before
         * falling back to the full-screen grab, or the overlay stays invisible */
.Lbg_pickfail:
        mov ecx, r14d
        mov edx, r15d
        call pr_begin
        test al, al
        jz .Lbg_fail
        movzx edi, al
        jmp .Lbg_full
.Lbg_picksmall:
        mov byte ptr OV(OV_PICK_SMALL), 1
        mov esi, 1
        xor ebx, ebx
        jmp .Lbg_check
.Lbg_full:
        xor ecx, ecx
        xor edx, edx
        lea r8, [rip + collect_windows]
        xor r9d, r9d
        mov qword ptr [rsp + 32], 0
        mov qword ptr [rsp + 40], 0
        API CreateThread
        mov rbx, rax                    /* th */
        test edi, edi
        jnz .Lbg_take
        mov dword ptr [rsp + BG_CLOAK], 1
        mov rcx, qword ptr OV(OV_HWND)
        mov edx, W_DWMWA_CLOAK
        lea r8, [rsp + BG_CLOAK]
        mov r9d, 4
        API DwmSetWindowAttribute
.Lbg_take:
        mov rax, qword ptr OV(OV_HWND)
        mov qword ptr [rsp + BG_SHOW + SHOW_HWND], rax
        mov dword ptr [rsp + BG_SHOW + SHOW_X], r12d
        mov dword ptr [rsp + BG_SHOW + SHOW_Y], r13d
        mov dword ptr [rsp + BG_SHOW + SHOW_W], r14d
        mov dword ptr [rsp + BG_SHOW + SHOW_H], r15d
        mov qword ptr [rsp + BG_SHOW + SHOW_POKE], rdi
        lea rcx, OV(OV_SHOT)
        lea rdx, [rsp + BG_SHOW]
        xor r8d, r8d
        test edi, edi
        jz 1f
        cmp byte ptr [rip + ov_picture], 0      /* its pixels go in first: uploaded below */
        jne 1f
        lea r8, [rip + frame_cb]
1:
        xor r9d, r9d
        call shot_take_gpu
        movzx esi, al                   /* ok */
        test esi, esi
        jz .Lbg_wait
        cmp byte ptr [rip + ov_picture], 0
        je 3f
        call ov_picture_put             /* frees the shot when it fails */
        movzx esi, al
        test esi, esi
        jz .Lbg_wait
3:
        test edi, edi
        jz .Lbg_map
        /* monitors captured with GDI or on another GPU: upload their pixels */
        xor r12d, r12d
.Lbg_tile:
        cmp r12d, dword ptr OV(OV_SHOT + SHOT_NTILE)
        jge .Lbg_wait
        lea rax, OV(OV_TILE_GPU)
        cmp byte ptr [rax + r12], 0
        jne .Lbg_next
        imul r13, r12, TILE_BYTES
        lea rax, OV(OV_SHOT + SHOT_TILE)
        add r13, rax                    /* &O.shot.tile[i] */
        cmp qword ptr [r13 + TILE_BITS], 0
        jne 2f
        lea rcx, OV(OV_SHOT)
        call shot_map
2:
        mov ecx, r12d
        mov rdx, r13
        call pr_tile_cpu
.Lbg_next:
        inc r12d
        jmp .Lbg_tile
.Lbg_map:
        lea rcx, OV(OV_SHOT)
        call shot_map
        mov byte ptr OV(OV_PIXELS), 1
.Lbg_wait:
        test rbx, rbx
        jz .Lbg_enum
        mov rcx, rbx
        mov edx, W_INFINITE
        API WaitForSingleObject
        mov rcx, rbx
        API CloseHandle
        jmp .Lbg_check
.Lbg_enum:
        xor ecx, ecx
        call collect_windows
.Lbg_check:
        test esi, esi
        jz .Lbg_fail
        lea rcx, OV(OV_BAND)
        mov edx, dword ptr OV(OV_SHOT + SHOT_VW)
        mov r8d, BAND_H
        call img_create
        test al, al
        jnz .Lbg_ok
        lea rcx, OV(OV_SHOT)
        call shot_free
.Lbg_fail:
        mov byte ptr OV(OV_PICKER), 0
        mov byte ptr OV(OV_RULER), 0
        mov byte ptr OV(OV_RULER_ON), 0
        mov dword ptr OV(OV_RULER_DRAG), 0
        mov byte ptr OV(OV_PICK_SMALL), 0
        mov rcx, qword ptr OV(OV_HWND)
        xor edx, edx
        API SetWindowDisplayAffinity
        mov rcx, qword ptr OV(OV_WIN)
        call mem_free
        mov qword ptr OV(OV_WIN), 0
        mov dword ptr OV(OV_NWIN), 0
        mov qword ptr [rsp + 32], 1
        mov qword ptr [rsp + 40], 1
        mov qword ptr [rsp + 48], W_SWP_SHRINK
        mov rcx, qword ptr OV(OV_HWND)
        xor edx, edx
        xor r8d, r8d
        xor r9d, r9d
        API SetWindowPos
        cmp byte ptr OV(OV_DC), 0
        je 3f
        call pr_end
3:
        xor eax, eax
        jmp .Lbg_ret
.Lbg_ok:
        movsd xmm0, qword ptr OV(OV_SHOT + SHOT_GRAB_MS)
        movsd qword ptr OV(OV_T + OVT_GRAB), xmm0
        movsd xmm0, qword ptr OV(OV_T_ENUM)
        movsd qword ptr OV(OV_T + OVT_WINDOWS), xmm0
        mov byte ptr OV(OV_ACTIVE), 1
        mov dword ptr OV(OV_PHASE), PH_SELECT
        mov word ptr OV(OV_LDOWN), 0    /* ldown, rubber */
        mov dword ptr OV(OV_DRAG), DR_NONE
        mov dword ptr OV(OV_TOOL), T_NONE
        call ov_toolbar_begin
        call ov_beautify_begin
        call ov_style_reset
        mov byte ptr OV(OV_STYLE_PICK), 0
        mov byte ptr OV(OV_STYLE_SKIP), 0
        mov byte ptr OV(OV_EXPANDING), 0
        mov byte ptr OV(OV_EXPAND_SKIP), 0
        mov qword ptr OV(OV_HOVER), 0   /* hover, tip */
        mov dword ptr OV(OV_LEVEL), 0
        mov byte ptr OV(OV_HAS_ACT), 0
        mov dword ptr OV(OV_PICK), -1
        mov byte ptr OV(OV_NUDGING), 0
        mov qword ptr [rsp + BG_PT], 0
        lea rcx, [rsp + BG_PT]
        API GetCursorPos
        mov eax, dword ptr [rsp + BG_PT + PT_X]
        sub eax, dword ptr OV(OV_SHOT + SHOT_VX)
        mov dword ptr OV(OV_CUR + PT_X), eax
        mov eax, dword ptr [rsp + BG_PT + PT_Y]
        sub eax, dword ptr OV(OV_SHOT + SHOT_VY)
        mov dword ptr OV(OV_CUR + PT_Y), eax
        cmp byte ptr OV(OV_RULER), 0
        je .Lbg_scale
        mov eax, dword ptr OV(OV_CUR + PT_X)
        mov dword ptr OV(OV_RULER_AX), eax
        mov dword ptr OV(OV_RULER_BX), eax
        mov dword ptr OV(OV_RULER_CX), eax
        mov dword ptr OV(OV_RULER_PX), eax
        mov eax, dword ptr OV(OV_CUR + PT_Y)
        mov dword ptr OV(OV_RULER_AY), eax
        mov dword ptr OV(OV_RULER_BY), eax
        mov dword ptr OV(OV_RULER_CY), eax
        mov dword ptr OV(OV_RULER_PY), eax
        mov dword ptr OV(OV_RULER_DRAG), 0
        mov byte ptr OV(OV_RULER_ON), 0
.Lbg_scale:
        cmp byte ptr OV(OV_PICK_SMALL), 0
        je .Lbg_scale2
        call pick_track
        mov byte ptr OV(OV_PIXELS), 1
.Lbg_scale2:
        cmp byte ptr [rip + ov_picture], 0
        je 3f
        call ov_picture_edit            /* nothing to choose: the first thing seen is the editor */
        jmp 4f
3:      call update_scale
        cmp byte ptr OV(OV_PICKER), 0
        jne 4f
        cmp byte ptr OV(OV_RULER), 0
        jne 4f
        call update_chain
4:
        call show_overlay
        movsd xmm0, qword ptr OV(OV_T_VISIBLE)
        subsd xmm0, qword ptr [rsp + BG_T0]
        movsd qword ptr OV(OV_T + OVT_TOTAL), xmm0
        cmp byte ptr OV(OV_DETECT), DETECT_ELEMENTS
        jne 5f
        cmp byte ptr OV(OV_PICKER), 0
        jne 5f
        cmp byte ptr OV(OV_RULER), 0
        jne 5f
        cmp byte ptr [rip + ov_picture], 0
        jne 5f
        call snap_begin                 /* its thread starts now, not on the way to visible */
5:
        cmp byte ptr OV(OV_PIXELS), 0
        jne .Lbg_true
        /* visible already; now wait for the pixels (magnifier, output) */
        lea rcx, OV(OV_SHOT)
        call shot_map
        mov byte ptr OV(OV_PIXELS), 1
        call snap_pixels_ready
        cmp byte ptr OV(OV_RULER), 0
        je 8f
        INV_VIS VIS_MAG
        INV_VIS VIS_LABEL
        jmp 7f
8:      cmp byte ptr OV(OV_PICKER), 0
        je 6f
        INV_VIS VIS_MAG                 /* the magnifier can show the screenshot now */
        jmp 7f
6:      INV_VIS VIS_LABEL               /* its translucent background can show the screenshot now */
7:
        call refresh
.Lbg_true:
        mov eax, 1
.Lbg_ret:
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

/* bool ov_begin(void): a capture for a selection. */
FUNC ov_begin
        ENDPROLOG
        xor ecx, ecx
        jmp ov_begin_ex
ENDF

/* bool ov_begin_pick(void): the color picker. */
FUNC ov_begin_pick
        ENDPROLOG
        mov ecx, 1
        jmp ov_begin_ex
ENDF

/* bool ov_begin_ruler(void): the screen ruler. */
FUNC ov_begin_ruler
        ENDPROLOG
        mov ecx, 2
        jmp ov_begin_ex
ENDF

/* bool ov_begin_record(void): choose an area, then record it. */
FUNC ov_begin_record
        ENDPROLOG
        mov ecx, 3
        jmp ov_begin_ex
ENDF

/* void ov_gpu_changed(void): the GPU state changed; build the composition for the
 * new device now, so the next capture does not pay for it. */
FUNC ov_gpu_changed
        ENDPROLOG
        cmp byte ptr OV(OV_ACTIVE), 0
        jne .Lgc_ret
        mov rcx, qword ptr OV(OV_HWND_DC)
        test rcx, rcx
        jz .Lgc_ret
        jmp pr_setup
.Lgc_ret:
        ret
ENDF

/* ---- output -------------------------------------------------------------------------- */

/* bool output_image(Img *out): the selection with its annotations */
FUNC output_image
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        PUSHREG r12
        PUSHREG r13
        PUSHREG r14
        ALLOC 56
        ENDPROLOG
        mov rbx, rcx
        mov r12d, dword ptr OV(OV_SEL + RC_R)
        sub r12d, dword ptr OV(OV_SEL + RC_L)   /* w */
        mov edx, r12d
        mov r8d, dword ptr OV(OV_SEL + RC_B)
        sub r8d, dword ptr OV(OV_SEL + RC_T)
        call img_create
        test al, al
        jz .Loi_ret
        cmp byte ptr OV(OV_CANVAS_OK), 0
        je .Loi_shot
        /* the canvas covers the selection: it overwrites every pixel of the screenshot */
        mov eax, dword ptr OV(OV_CRECT + RC_L)
        cmp eax, dword ptr OV(OV_SEL + RC_L)
        jg .Loi_shot
        mov eax, dword ptr OV(OV_CRECT + RC_T)
        cmp eax, dword ptr OV(OV_SEL + RC_T)
        jg .Loi_shot
        mov eax, dword ptr OV(OV_CRECT + RC_R)
        cmp eax, dword ptr OV(OV_SEL + RC_R)
        jl .Loi_shot
        mov eax, dword ptr OV(OV_CRECT + RC_B)
        cmp eax, dword ptr OV(OV_SEL + RC_B)
        jge .Loi_canvas
.Loi_shot:
        movups xmm0, xmmword ptr OV(OV_SEL)
        movups xmmword ptr [rsp + 32], xmm0
        lea rcx, OV(OV_SHOT)
        lea rdx, [rsp + 32]
        mov r8, qword ptr [rbx + IMG_PX]
        mov r9d, r12d
        call shot_copy
        cmp byte ptr OV(OV_CANVAS_OK), 0
        je .Loi_true
.Loi_canvas:                            /* the annotated part: I = sel & crect */
        mov eax, dword ptr OV(OV_SEL + RC_L)
        mov ecx, dword ptr OV(OV_CRECT + RC_L)
        cmp eax, ecx
        cmovl eax, ecx                  /* I.left */
        mov edx, dword ptr OV(OV_SEL + RC_T)
        mov ecx, dword ptr OV(OV_CRECT + RC_T)
        cmp edx, ecx
        cmovl edx, ecx                  /* I.top */
        mov r8d, dword ptr OV(OV_SEL + RC_R)
        mov ecx, dword ptr OV(OV_CRECT + RC_R)
        cmp r8d, ecx
        cmovg r8d, ecx                  /* I.right */
        mov r9d, dword ptr OV(OV_SEL + RC_B)
        mov ecx, dword ptr OV(OV_CRECT + RC_B)
        cmp r9d, ecx
        cmovg r9d, ecx                  /* I.bottom */
        sub r8d, eax                    /* columns */
        jle .Loi_true
        sub r9d, edx                    /* rows */
        jle .Loi_true
        movsxd r13, r12d                /* dst stride in pixels (w) */
        mov ecx, edx
        sub ecx, dword ptr OV(OV_SEL + RC_T)
        movsxd rcx, ecx
        imul rcx, r13
        mov r10d, eax
        sub r10d, dword ptr OV(OV_SEL + RC_L)
        movsxd r10, r10d
        add rcx, r10
        mov rdi, qword ptr [rbx + IMG_PX]
        lea rdi, [rdi + rcx*4]          /* dst row */
        movsxd r14, dword ptr OV(OV_CANVAS + IMG_W)     /* src stride */
        sub edx, dword ptr OV(OV_CRECT + RC_T)
        movsxd rdx, edx
        imul rdx, r14
        sub eax, dword ptr OV(OV_CRECT + RC_L)
        movsxd rax, eax
        add rdx, rax
        mov rsi, qword ptr OV(OV_CANVAS + IMG_PX)
        lea rsi, [rsi + rdx*4]          /* src row */
        mov r8d, r8d
        shl r8, 2                       /* bytes per row */
        shl r13, 2
        sub r13, r8                     /* dst stride minus the row */
        shl r14, 2
        sub r14, r8
.Loi_row:
        mov rcx, r8
        rep movsb
        add rdi, r13
        add rsi, r14
        dec r9d
        jnz .Loi_row
.Loi_true:
        mov eax, 1
.Loi_ret:
        add rsp, 56
        pop r14
        pop r13
        pop r12
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void finish(int act): ACT_COPY, ACT_SAVE or ACT_PIN the selection, ACT_OCR its text,
 * ACT_LONG a long screenshot that begins with it, ACT_RECORD a screen recording */
#define FI_OUT 48                       /* Img */
#define FI_PATH 96                      /* WCHAR[MAX_PATH * 2] */
#define FI_FRAME (FI_PATH + 2 * W_PATH_CAP)
FUNC finish
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ALLOC FI_FRAME
        ENDPROLOG
        mov ebx, ecx
        call privacy_waiting
        movzx esi, al
        cmp dword ptr [rip + g_log_enabled], 0
        je .Lfi_nolog
        mov ecx, ebx
        mov edx, dword ptr OV(OV_PHASE)
        mov r8d, esi
        call log_ov_finish
.Lfi_nolog:
        test esi, esi
        jnz .Lfi_ret
        cmp byte ptr [rip + ov_picture], 0
        je 1f
        cmp ebx, ACT_PIN                /* a given picture is only copied, saved or put back */
        ja .Lfi_ret
1:      cmp byte ptr [rip + ov_replaying], 0
        je 2f
        cmp ebx, ACT_LONG               /* the screen no longer shows what a past capture does */
        jae .Lfi_ret
2:      cmp dword ptr OV(OV_PHASE), PH_SELECT
        jne .Lfi_edit
        mov eax, dword ptr OV(OV_HL + RC_R)
        cmp eax, dword ptr OV(OV_HL + RC_L)
        jle .Lfi_ret
        mov eax, dword ptr OV(OV_HL + RC_B)
        cmp eax, dword ptr OV(OV_HL + RC_T)
        jle .Lfi_ret
        movups xmm0, xmmword ptr OV(OV_HL)
        movups xmmword ptr OV(OV_SEL), xmm0
        mov dword ptr OV(OV_PHASE), PH_EDIT
        SNAP_END
        call canvas_free
.Lfi_edit:
        SNAP_END
        call ocr_hide                   /* the text panel belongs to the capture window */
        cmp ebx, ACT_OCR
        jne .Lfi_notocr
        call ocr_copy                   /* the text of the selection to the clipboard (ocr_ui.c) */
        jmp .Lfi_cancel
.Lfi_notocr:
        cmp ebx, ACT_LONG
        jne .Lfi_notlong
        call long_begin                 /* the selection, growing as the user scrolls (scroll.c) */
        jmp .Lfi_cancel
.Lfi_notlong:
        cmp ebx, ACT_RECORD
        je .Lfi_record
        cmp ebx, ACT_GIF
        jne .Lfi_picture
.Lfi_record:
        mov rcx, qword ptr OV(OV_HWND)
        xor edx, edx
        API ShowWindow
        mov ecx, dword ptr OV(OV_SHOT + SHOT_VX)
        add ecx, dword ptr OV(OV_SEL + RC_L)
        mov edx, dword ptr OV(OV_SHOT + SHOT_VY)
        add edx, dword ptr OV(OV_SEL + RC_T)
        mov r8d, dword ptr OV(OV_SEL + RC_R)
        sub r8d, dword ptr OV(OV_SEL + RC_L)
        mov r9d, dword ptr OV(OV_SEL + RC_B)
        sub r9d, dword ptr OV(OV_SEL + RC_T)
        cmp ebx, ACT_GIF
        je .Lfi_gif
        call record_begin               /* starts the recording helper (main.c) */
        jmp .Lfi_cancel
.Lfi_gif:
        call record_begin_gif
        jmp .Lfi_cancel
.Lfi_picture:
        cmp byte ptr [rip + ov_picture], 0
        je 1f
        cmp ebx, ACT_SAVE               /* a pin comes back under the overlay; the dialog needs the screen */
        jne 2f
1:      /* gone from the screen first: nothing is painted until the next message */
        mov rcx, qword ptr OV(OV_HWND)
        xor edx, edx
        API ShowWindow
2:      mov ecx, 1
        call text_end
        cmp dword ptr OV(OV_DRAG), DR_DRAW      /* e.g. Ctrl+C mid-drag: keep what is shown */
        jne 1f
        call end_draw
1:      call end_grab
        call pick_clear                 /* so the canvas holds every annotation */
        lea rcx, [rsp + FI_OUT]
        call output_image
        test al, al
        jz .Lfi_cancel
        lea rcx, [rsp + FI_OUT]
        call ov_beautify_finish
        cmp byte ptr [rip + ov_picture], 0
        jne .Lfi_given
        mov esi, dword ptr OV(OV_SHOT + SHOT_VX)
        add esi, dword ptr OV(OV_SEL + RC_L)    /* sx */
        mov edi, dword ptr OV(OV_SHOT + SHOT_VY)
        add edi, dword ptr OV(OV_SEL + RC_T)    /* sy */
        cmp ebx, ACT_COPY
        jne .Lfi_notcopy
        mov eax, dword ptr [rsp + FI_OUT + IMG_H]
        mov qword ptr [rsp + 32], rax
        mov rcx, qword ptr OV(OV_DAEMON)
        mov rdx, qword ptr [rsp + FI_OUT + IMG_PX]
        mov r8d, dword ptr [rsp + FI_OUT + IMG_W]
        mov r9d, r8d
        call capture_copy               /* clip_put_image, or what `capture` asked for instead (main.c) */
        test al, al
        jz 1f
        call ov_history_note
1:
        call ov_cancel                  /* the capture is over before its file is thought of */
        mov rcx, qword ptr [rsp + FI_OUT + IMG_PX]
        mov edx, dword ptr [rsp + FI_OUT + IMG_W]
        mov r8d, dword ptr [rsp + FI_OUT + IMG_H]
        mov r9d, edx                    /* the middle of the selection on the screen: x */
        shr r9d, 1
        add r9d, esi
        mov eax, r8d                    /* y */
        shr eax, 1
        add eax, edi
        mov qword ptr [rsp + 32], rax
        call capture_copied             /* also_save: into a file too, while the settings say so (main.c) */
        lea rcx, [rsp + FI_OUT]
        call img_destroy
        jmp .Lfi_ret
.Lfi_notcopy:
        cmp ebx, ACT_PIN
        jne .Lfi_save
        call ov_assist_handoff_pin
        call ov_history_note
        call ov_cancel
        lea rcx, [rsp + FI_OUT]
        mov edx, esi
        mov r8d, edi
        xor r9d, r9d
        call capture_pin                /* pin_add (main.c) */
        test al, al
        jz .Lfi_ret
        mov ecx, esi
        mov edx, edi
        call pin_also_save              /* into a file too, while the settings say so (pin.c) */
        jmp .Lfi_ret
.Lfi_save:
        lea rcx, [rsp + FI_PATH]
        mov edx, W_PATH_CAP
        mov r8d, dword ptr [rsp + FI_OUT + IMG_W]
        shr r8d, 1
        add r8d, esi                    /* the middle of the selection on the screen */
        mov r9d, dword ptr [rsp + FI_OUT + IMG_H]
        shr r9d, 1
        add r9d, edi
        call save_dialog
        movzx esi, al
        cmp byte ptr OV(OV_ACTIVE), 0
        je .Lfi_drop                    /* quit while the dialog was open */
        test esi, esi
        jz .Lfi_back
        mov eax, dword ptr [rsp + FI_OUT + IMG_H]
        mov qword ptr [rsp + 32], rax
        lea rcx, [rsp + FI_PATH]
        mov rdx, qword ptr [rsp + FI_OUT + IMG_PX]
        mov r8d, dword ptr [rsp + FI_OUT + IMG_W]
        mov r9d, r8d
        call capture_saved              /* image_save (main.c) */
        test al, al
        jz 1f
        call ov_history_note
        jmp .Lfi_saved
1:      xor ecx, ecx
        TR rdx, OV_SAVE_FAILED
        lea r8, [rip + .Lw_title]
        mov r9d, W_MB_SAVEFAIL
        API MessageBoxW
.Lfi_saved:
        lea rcx, [rsp + FI_OUT]
        call img_destroy
        jmp .Lfi_cancel
.Lfi_back:                              /* cancelled: back to editing */
        lea rcx, [rsp + FI_OUT]
        call img_destroy
        call show_overlay
        jmp .Lfi_ret
.Lfi_given:
        mov ecx, ebx
        lea rdx, [rsp + FI_OUT]
        call ov_picture_finish
        test al, al
        jnz .Lfi_ret
        call show_overlay               /* not saved: back to editing */
        jmp .Lfi_ret
.Lfi_drop:
        lea rcx, [rsp + FI_OUT]
        call img_destroy
        jmp .Lfi_ret
.Lfi_cancel:
        call ov_cancel
.Lfi_ret:
        add rsp, FI_FRAME
        pop rdi
        pop rsi
        pop rbx
        ret
ENDF

/* void ov_pin_hotkey(void): pin hotkey pressed while capturing */
FUNC ov_pin_hotkey
        ENDPROLOG
        cmp byte ptr OV(OV_ACTIVE), 0
        je .Lph_ret
        cmp byte ptr OV(OV_RULER), 0    /* the ruler has no picture to pin: take the readout */
        jne ruler_copy
        cmp byte ptr OV(OV_PICKER), 0  /* the picker has nothing to pin: take the color */
        jne copy_color
        mov ecx, ACT_PIN
        jmp finish
.Lph_ret:
        ret
ENDF

/* bool pick_track(void): the small picker's tile follows the cursor. False with the
 * full-screen GDI capture, which already has every pixel. */
FUNC pick_track
        PUSHREG rbx
        ALLOC 80                        /* [rsp + 32]: MONITORINFO */
        ENDPROLOG
        cmp byte ptr OV(OV_PICK_SMALL), 0
        je .Lpt_none
        /* the cached monitor rect, unless the cursor left it */
        mov eax, dword ptr OV(OV_CUR + PT_X)
        mov ecx, dword ptr OV(OV_CUR + PT_Y)
        cmp eax, dword ptr OV(OV_PICK_MON + RC_L)
        jl .Lpt_query
        cmp eax, dword ptr OV(OV_PICK_MON + RC_R)
        jge .Lpt_query
        cmp ecx, dword ptr OV(OV_PICK_MON + RC_T)
        jl .Lpt_query
        cmp ecx, dword ptr OV(OV_PICK_MON + RC_B)
        jge .Lpt_query
        jmp .Lpt_grab
.Lpt_query:
        /* MonitorFromPoint((cur.x + vx, cur.y + vy), MONITOR_DEFAULTTONEAREST) */
        xor ecx, ecx
        mov eax, dword ptr OV(OV_CUR + PT_X)
        add eax, dword ptr OV(OV_SHOT + SHOT_VX)
        mov ecx, eax
        mov eax, dword ptr OV(OV_CUR + PT_Y)
        add eax, dword ptr OV(OV_SHOT + SHOT_VY)
        mov edx, eax
        shl rdx, 32
        or rcx, rdx
        mov edx, 2                      /* MONITOR_DEFAULTTONEAREST */
        API MonitorFromPoint
        mov rbx, rax
        mov qword ptr [rsp + 32], 0
        mov qword ptr [rsp + 40], 0
        mov qword ptr [rsp + 48], 0
        mov qword ptr [rsp + 56], 0
        mov qword ptr [rsp + 64], 0
        mov dword ptr [rsp + 32], 40    /* sizeof MONITORINFO */
        mov rcx, rbx
        lea rdx, [rsp + 32]
        API GetMonitorInfoW
        test eax, eax
        jz .Lpt_grab
        mov eax, dword ptr [rsp + 36]   /* rcMonitor.left */
        sub eax, dword ptr OV(OV_SHOT + SHOT_VX)
        mov dword ptr OV(OV_PICK_MON + RC_L), eax
        mov eax, dword ptr [rsp + 40]
        sub eax, dword ptr OV(OV_SHOT + SHOT_VY)
        mov dword ptr OV(OV_PICK_MON + RC_T), eax
        mov eax, dword ptr [rsp + 44]
        sub eax, dword ptr OV(OV_SHOT + SHOT_VX)
        mov dword ptr OV(OV_PICK_MON + RC_R), eax
        mov eax, dword ptr [rsp + 48]
        sub eax, dword ptr OV(OV_SHOT + SHOT_VY)
        mov dword ptr OV(OV_PICK_MON + RC_B), eax
.Lpt_grab:
        lea rcx, OV(OV_SHOT)
        mov edx, dword ptr OV(OV_CUR + PT_X)
        mov r8d, dword ptr OV(OV_CUR + PT_Y)
        call shot_pick_grab
        jmp .Lpt_ret
.Lpt_none:
        xor eax, eax
.Lpt_ret:
        add rsp, 80
        pop rbx
        ret
ENDF

/* void copy_color(void): the color under the cursor as text */
#define CC_TEXT 48                      /* WCHAR[32] */
#define CC_RGB  112                     /* uint32_t */
FUNC copy_color
        ALLOC 120
        ENDPROLOG
        call pick_track
        lea rcx, OV(OV_SHOT)
        mov edx, dword ptr OV(OV_CUR + PT_X)
        mov r8d, dword ptr OV(OV_CUR + PT_Y)
        call shot_pixel
        mov dword ptr [rsp + CC_RGB], eax
        lea rcx, [rsp + CC_TEXT]
        cmp byte ptr OV(OV_HEX), 0
        je .Lcc_dec
        lea rdx, [rip + .Lw_hex]
        mov r8d, eax
        API wsprintfW
        jmp .Lcc_put
.Lcc_dec:
        lea rdx, [rip + .Lw_dec]
        movzx r8d, al
        mov qword ptr [rsp + 32], r8    /* b */
        mov r8d, eax
        shr r8d, 16
        and r8d, 255                    /* r */
        mov r9d, eax
        shr r9d, 8
        movzx r9d, r9b                  /* g */
        API wsprintfW
.Lcc_put:
        cmp byte ptr OV(OV_PICKER), 0
        jne .Lcc_pick
        cmp byte ptr [rip + ov_picture], 0
        jne .Lcc_pick
        mov rcx, qword ptr OV(OV_HWND)  /* hide_overlay() */
        xor edx, edx
        API ShowWindow
        mov rcx, qword ptr OV(OV_DAEMON)
        lea rdx, [rsp + CC_TEXT]
        call clip_put_text
        add rsp, 120
        jmp ov_cancel
.Lcc_pick:                              /* the picker and the editor of a given picture stay open */
        mov rcx, qword ptr OV(OV_DAEMON)
        lea rdx, [rsp + CC_TEXT]
        call clip_put_text
        mov ecx, dword ptr [rsp + CC_RGB]
        mov edx, dword ptr OV(OV_SHOT + SHOT_VX)
        add edx, dword ptr OV(OV_CUR + PT_X)
        mov r8d, dword ptr OV(OV_SHOT + SHOT_VY)
        add r8d, dword ptr OV(OV_CUR + PT_Y)
        call pick_picked
        test eax, eax
        jnz .Lcc_pick_end
        xor ecx, ecx                    /* MB_OK */
        API MessageBeep
        add rsp, 120
        jmp refresh
.Lcc_pick_end:
        add rsp, 120
        jmp ov_cancel
ENDF

/* void ruler_copy(void): the measurement as text; the ruler stays open. */
#define RL_TEXT 48                      /* WCHAR[40] */
FUNC ruler_copy
        ALLOC 136
        ENDPROLOG
        cmp byte ptr OV(OV_RULER_ON), 0
        je .Lrulerc_ret
        lea rcx, [rsp + RL_TEXT]
        mov edx, 40
        lea r8, OV(OV_RULER_AX)
        call ruler_label
        mov rcx, qword ptr OV(OV_DAEMON)
        lea rdx, [rsp + RL_TEXT]
        call clip_put_text
        xor ecx, ecx                    /* MB_OK */
        API MessageBeep
.Lrulerc_ret:
        add rsp, 136
        ret
ENDF

/* void ov_window_init(HWND h): disable show/hide transitions and exempt from
 * Shell's fullscreen/rude detection (avoids triggering Win11 auto Do Not Disturb
 * and shifting taskbar UIA coordinates). */
FUNC ov_window_init
        PUSHREG rbx
        ALLOC 48                        /* 32 shadow + 4 BOOL at [rsp + 32]; 8 + 8 + 48 = 64 */
        ENDPROLOG
        mov rbx, rcx
        mov dword ptr [rsp + 32], 1     /* BOOL yes = TRUE */
        mov edx, W_DWMWA_TRANSITIONS_FORCEDISABLED
        lea r8, [rsp + 32]
        mov r9d, 4
        API DwmSetWindowAttribute
        mov rcx, rbx
        lea rdx, [rip + .Lw_non_rude]
        mov r8d, 1
        API SetPropW
        add rsp, 48
        pop rbx
        ret
ENDF

/* LRESULT ov_ncdestroy(HWND h, UINT m, WPARAM wp, LPARAM lp): clean up NonRudeHWND
 * on window teardown before forwarding to DefWindowProcW. */
FUNC ov_ncdestroy
        PUSHREG rbx
        PUSHREG rsi
        PUSHREG rdi
        ALLOC 32                        /* 8 + 24 + 32 = 64 */
        ENDPROLOG
        mov rbx, rcx
        mov rsi, r8
        mov rdi, r9
        lea rdx, [rip + .Lw_non_rude]
        API RemovePropW
        mov rcx, rbx
        mov edx, W_WM_NCDESTROY
        mov r8, rsi
        mov r9, rdi
        add rsp, 32
        pop rdi
        pop rsi
        pop rbx
        jmp qword ptr [rip + __imp_DefWindowProcW]
ENDF
