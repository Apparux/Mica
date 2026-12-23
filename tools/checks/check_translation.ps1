# Synthetic images and local protocol fixtures. Uses no translation account or desktop capture.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    New-Item -ItemType Directory -Path build/translation-check -Force | Out-Null
    $flags = Get-MicaCFlags
    $src = Get-BuildSources
    & gcc @flags -Dhttp_text=unused_online_transport -c src/net/http.c -o build/translation-check/http.o
    if ($LASTEXITCODE -ne 0) { throw 'HTTP fixture compilation failed.' }
    $baseGroups = Get-SourceGroups -Groups @('SRC_ENTRY', 'SRC_BASE', 'SRC_IPC', 'SRC_NET', 'SRC_TR_SHARED') -Exclude @('http.c') -Sources $src
    $sources = @($baseGroups) + @(
        'tools/checks/check_translation.c',
        'build/translation-check/http.o',
        'src/translate/translate_layout.c',
        'src/translate/line2para.c',
        'src/shared/text/para.c',
        'src/shared/text/para_style.c',
        'src/ocr/ocr.c',
        'src/shared/ocr/ocr_lines.c',
        'src/shared/ocr/pp_ocr.c',
        'src/ocr/ocr_get.c'
    )
    & gcc @flags @sources -nostdlib -nostartfiles -e start `
        '-Wl,--gc-sections,--subsystem,console' -lkernel32 -luser32 -lgdi32 -lbcrypt -lgcc `
        -o build/translation-check/check.exe
    if ($LASTEXITCODE -ne 0) { throw 'Translation check compilation failed.' }
    & ./build/translation-check/check.exe
    if ($LASTEXITCODE -ne 0) { throw "Translation fixture failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
