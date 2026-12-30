$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    New-Item -ItemType Directory -Path build/preferences-check -Force | Out-Null
    $flags = Get-MicaCFlags
    $src = Get-BuildSources
    & windres --input-format=rc -O coff -I res res/Mica.rc build/preferences-check/app.res
    if ($LASTEXITCODE -ne 0) { throw 'Preferences resources failed.' }
    $groups = Get-SourceGroups -Groups @('SRC_ENTRY', 'SRC_BASE', 'SRC_IPC', 'SRC_CONFIG', 'SRC_NET', 'SRC_TR_SHARED', 'SRC_UI', 'SRC_RENDER', 'SRC_SETTINGS') -Exclude @('notice.c') -Sources $src
    $tests = Get-ChildItem 'tools/checks/preferences/*.c' | Sort-Object Name | ForEach-Object { "tools/checks/preferences/$($_.Name)" }
    $sources = @($groups) + @($tests) + @(
        'src/shared/beautify/beautify.c',
        'src/shared/beautify/beautify_frame.c',
        'src/translate/translate_ui.c',
        'src/overlay/ov_history_file.c',
        'src/shared/history/history.c',
        'src/ocr/ocr_get.c',
        'src/ocr/ocr.c',
        'src/shared/ocr/ocr_lines.c',
        'src/shared/ocr/pp_ocr.c',
        'src/app/uninstall_ui.c',
        'build/preferences-check/app.res'
    )
    & gcc @flags '-DPREF_TEST' '-Wl,--subsystem,console' -o build/preferences-check/check.exe @sources `
        -nostdlib -nostartfiles -e start '-Wl,--gc-sections' -lkernel32 -luser32 -lgdi32 -ldwmapi -luuid -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'Preferences check compilation failed.' }
    & ./build/preferences-check/check.exe
    if ($LASTEXITCODE -ne 0) { throw "Preferences checks failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
