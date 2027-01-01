@echo off
rem Build Mica: x86-64 assembly where speed matters (capture, composition, drawing,
rem the capture overlay, images: src\**\*.S, GNU as through gcc) and C for the rest
rem (src\**\*.c). No C runtime: src\core\crt.c has the few library functions the C uses.
rem Each program carries its texts in every language (src\core\lang.c, src\core\lang_text.h).
rem Needs MinGW-w64 binutils and gcc on PATH (e.g. w64devkit). Output goes to build\.
setlocal
cd /d "%~dp0"
where gcc >nul 2>nul || (echo gcc not found: put MinGW-w64 ^(e.g. w64devkit^) on PATH & exit /b 1)
if not exist build mkdir build

rem No -fdata-sections: MinGW then writes zeroed variables into the file too (120 KB of them).
rem src\core\start.S is the entry point (start); every program links only what it uses.
set "CF=-Isrc -Ires -std=c11 -Os -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -fno-math-errno -ffunction-sections -fno-ident"
set "LDFLAGS=-nostdlib -nostartfiles -e start -s -Wl,--gc-sections -Wl,--nxcompat -Wl,--dynamicbase -Wl,--high-entropy-va"

set "SRC_ENTRY=src\core\start.S"
set "SRC_BASE=src\shared\base.c src\core\util.c src\core\platform_win.c src\core\role_exe.c src\core\lang.c src\core\crt.c"
set "SRC_IPC=src\core\ipc.c"
set "SRC_CONFIG=src\core\config.c src\core\config_keys.c"
set "SRC_NET=src\net\http.c src\shared\text\json.c src\net\module_archive.c src\net\update.c"
set "SRC_RENDER=src\render\draw.S src\render\draw_aa.S src\shared\draw\blur.c src\shared\draw\icons.c"
set "SRC_IMAGE=src\image\image.S src\image\image_clip.c src\shared\beautify\beautify.c src\shared\beautify\beautify_frame.c src\shared\qr\qr_detect.c src\shared\qr\qr_decode.c src\shared\qr\qr_scan.c src\shared\qr\barcode.c"
set "SRC_UI=src\ui\ui_chrome.c src\ui\ui_dropdown.c src\ui\font_list.c src\ui\ripple.c src\ui\notice.c"
set "SRC_CAPTURE=src\capture\shot.S src\capture\delay.c"
set "SRC_OVERLAY=src\overlay\ov_base.S src\overlay\ov_edit.S src\overlay\ov_text_edit.S src\overlay\ov_paint.S src\overlay\ov_paint_layout.S src\overlay\ov_paint_widgets.S"
set "SRC_OVERLAY=%SRC_OVERLAY% src\overlay\ov_show.S src\overlay\ov_action.S src\overlay\ov_input.S src\overlay\present.S"
set "SRC_OVERLAY=%SRC_OVERLAY% src\overlay\ov_text.c src\overlay\ov_cursor.c src\overlay\ov_style.c src\overlay\ov_shapes.c src\shared\annotate\shape_recognize.c src\shared\annotate\ov_shapes_draw.c src\shared\annotate\ov_marker_draw.c src\overlay\ov_marker.c src\overlay\ov_preview.c src\overlay\ov_quickmark.c"
set "SRC_OVERLAY=%SRC_OVERLAY% src\overlay\ov_style_popup.c src\overlay\ov_font_popup.c src\overlay\ov_number.c src\shared\annotate\ov_callout.c src\overlay\ov_number_edit.c src\shared\annotate\ov_arrow.c src\overlay\ov_more.c src\overlay\ov_beautify.c src\overlay\ov_picture.c src\overlay\ov_history.c src\overlay\ov_history_file.c src\shared\history\history.c src\overlay\ov_toolbar.c src\overlay\ov_dialogs.c src\overlay\ov_live_text.c src\overlay\ov_qr.c src\overlay\snap.c src\overlay\snap_panels.c src\overlay\snap_tree.c src\shared\detect\panels.c src\overlay\annotate.c"
set "SRC_SCROLL=src\shared\scroll\scroll_stitch.c src\shared\scroll\scroll_track.c src\shared\scroll\scroll_axis.c src\shared\scroll\scroll_auto.c src\scroll\scroll_grab.c src\scroll\scroll_drive.c src\scroll\scroll_render.c src\scroll\scroll_ui.c src\scroll\scroll_cli.c src\scroll\scroll_edit.c src\scroll\scroll_edit_render.c"
set "SRC_RECORD=src\record\rec.c src\record\rec_ui.c src\record\rec_cli.c src\record\rec_av.c src\record\rec_capture.c src\record\rec_audio.c src\record\rec_encode.c"
set "SRC_RULER=src\shared\annotate\ruler.c src\ruler\ruler_win.c"
set "SRC_PIN=src\pin\pin.c src\pin\pin_ops.c src\pin\pin_edit.c src\shared\image\pin_merge.c src\shared\image\pin_xform.c src\pin\pin_paint.c src\shared\image\pin_scale.c src\shared\image\zoom.c src\pin\pin_zoom.c src\shared\ocr\pin_text.c src\pin\pin_qr.c"
set "SRC_SHELF=src\shelf\shelf.c src\shelf\shelf_ui.c src\shelf\ole_drag.c src\shelf\shelf_daemon.c src\shelf\shelf_cache.c src\shelf\shelf_edge.c"
set "SRC_OCR=src\ocr\ocr.c src\ocr\ocr_system.c src\ocr\ocr_daemon.c src\ocr\ocr_panel.c src\ocr\ocr_helper.c src\shared\ocr\ocr_lines.c src\shared\ocr\pp_ocr.c src\shared\ocr\ocr_table.c src\ocr\ocr_get.c src\shared\ocr\privacy.c"
set "SRC_TR_SHARED=src\translate\translate.c src\translate\translate_lang.c src\shared\text\lang_detect.c src\translate\translate_providers.c src\translate\translate_config.c src\translate\translate_offline.c"
set "SRC_TR_GUI=src\translate\translate_ui.c src\translate\translate_picture.c src\translate\translate_picture_ui.c src\translate\translate_layout.c src\translate\line2para.c src\shared\text\para.c src\shared\text\para_style.c"
set "SRC_SETTINGS=src\settings\settings.c src\settings\settings_commands.c src\settings\settings_style.c src\settings\settings_controls.c src\settings\settings_layout.c src\settings\settings_pages.c"
set "SRC_SETTINGS=%SRC_SETTINGS% src\settings\settings_palette.c src\settings\settings_toolbar.c src\settings\settings_toolbar_ui.c src\settings\settings_translate.c src\settings\settings_fields.c src\settings\settings_dialogs.c src\settings\settings_workers.c"
set "SRC_APP_DAEMON=src\app\main.c src\app\daemon_tray.c src\app\daemon_ipc_parse.c src\app\daemon_ipc.c src\app\daemon_capture.c src\app\uninstall.c"
set "SRC_APP_CLI=src\app\cli.c src\app\cli_inspect.c src\app\cli_ops.c src\shared\image\pin_merge.c src\translate\translate_cli.c"
set "SRC_APP_SETUP=src\app\setup.c src\net\module_archive.c"

windres --input-format=rc -O coff -I res res\Mica.rc build\Mica.res || exit /b 1
windres --input-format=rc -O coff -I res -DMICA_CLI res\Mica.rc build\cli.res || exit /b 1

gcc %CF% -Wl,--subsystem,windows -o build\Mica.exe %SRC_ENTRY% %SRC_APP_DAEMON% %SRC_BASE% %SRC_IPC% %SRC_CONFIG% %SRC_NET% ^
 %SRC_RENDER% %SRC_IMAGE% %SRC_UI% %SRC_CAPTURE% %SRC_OVERLAY% %SRC_SCROLL% %SRC_RECORD% %SRC_RULER% %SRC_PIN% %SRC_SHELF% ^
 %SRC_OCR% %SRC_TR_SHARED% %SRC_TR_GUI% %SRC_SETTINGS% build\Mica.res ^
 %LDFLAGS% -lkernel32 -luser32 -lgdi32 -ldwmapi -limm32 -luuid -lgcc || exit /b 1

gcc %CF% -DCONSOLE -Wl,--subsystem,console -o build\Mica.com %SRC_ENTRY% %SRC_APP_CLI% %SRC_BASE% %SRC_IPC% %SRC_NET% ^
 %SRC_TR_SHARED% build\cli.res %LDFLAGS% -lkernel32 -luser32 -lgdi32 -lgcc || exit /b 1

rem The installer carries both files above as resources, compressed, so it is built last.
powershell -NoProfile -ExecutionPolicy Bypass -File tools\pack\pack_setup.ps1 || exit /b 1
windres --input-format=rc -O coff -I res -I build res\setup.rc build\setup.res || exit /b 1
gcc %CF% -DSETUP -Wl,--subsystem,windows -o build\Mica_win_setup_amd64.exe %SRC_ENTRY% %SRC_APP_SETUP% %SRC_BASE% ^
 build\setup.res %LDFLAGS% -lkernel32 -luser32 -lgdi32 -lole32 -lshell32 -ladvapi32 -luuid -lgcc || exit /b 1

for %%f in (build\Mica.exe build\Mica.com build\Mica_win_setup_amd64.exe) do echo %%~nxf  %%~zf bytes
