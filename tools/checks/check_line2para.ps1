# Requires the OCR module and verified line2para weights in build/ocr.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    New-Item -ItemType Directory -Path build/line2para-check -Force | Out-Null
    $flags = Get-MicaCFlags
    $src = Get-BuildSources
    $sources = @((Get-SourceGroups -Groups @('SRC_ENTRY', 'SRC_BASE', 'SRC_IPC', 'SRC_NET') -Exclude @('json.c') -Sources $src)) +
        @('tools/checks/check_line2para.c', 'src/translate/line2para.c', 'src/ocr/ocr.c', 'src/ocr/ocr_get.c')
    & gcc @flags -DCONSOLE -o build/line2para-check/check.exe @sources `
        -nostdlib -nostartfiles -e start '-Wl,--gc-sections' -lkernel32 -luser32 -lgdi32 -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'line2para check compilation failed.' }
    & ./build/line2para-check/check.exe
    if ($LASTEXITCODE -ne 0) { throw "line2para check failed (exit $LASTEXITCODE). Check build/ocr." }
} finally {
    Pop-Location
}
