$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    New-Item -ItemType Directory -Path build/rec-fallback-check -Force | Out-Null
    $flags = Get-MicaCFlags
    $src = Get-BuildSources
    $sources = @((Get-SourceGroups -Groups @('SRC_ENTRY', 'SRC_BASE') -Exclude @('lang.c') -Sources $src)) +
        @('tools/checks/check_rec_fallback.c', 'src/render/draw.S', 'src/render/draw_aa.S')
    & gcc @flags '-Wl,--subsystem,console' -o build/rec-fallback-check/check.exe @sources `
        -nostdlib -nostartfiles -e start '-Wl,--gc-sections' -lkernel32 -luser32 -lgdi32 -ldwmapi -limm32 -luuid -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'Recording fallback check compilation failed.' }
    & ./build/rec-fallback-check/check.exe
    if ($LASTEXITCODE -ne 0) { throw "Recording fallback checks failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
