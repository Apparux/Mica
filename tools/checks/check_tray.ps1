$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    New-Item -ItemType Directory -Path build/tray-check -Force | Out-Null
    $flags = Get-MicaCFlags
    $src = Get-BuildSources
    $entry = Get-SourceGroups -Groups @('SRC_ENTRY') -Sources $src
    $rest = Get-MicaExeSources -Exclude @('start.S', 'main.c', 'daemon_tray.c', 'daemon_capture.c', 'rec.c', 'ocr_daemon.c') -Sources $src
    $sources = @($entry) + @('tools/checks/check_tray.c', 'tools/checks/check_tray_update.c', 'tools/checks/check_tray_overlay.c', 'tools/checks/check_tray_marker.c', 'tools/checks/check_tray_live_text.c', 'tools/checks/check_tray_qr.c', 'tools/checks/check_tray_picture.c', 'tools/checks/check_tray_history.c', 'tools/checks/shared/check_qr_gen.c', 'tools/checks/check_rec_controls.c') + @($rest)
    & gcc @flags '-Wl,--subsystem,console' -o build/tray-check/check.exe @sources `
        -nostdlib -nostartfiles -e start '-Wl,--gc-sections' -lkernel32 -luser32 -lgdi32 -ldwmapi -limm32 -luuid -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'Tray check compilation failed.' }
    & ./build/tray-check/check.exe
    if ($LASTEXITCODE -ne 0) { throw "Tray checks failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
