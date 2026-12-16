$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    New-Item -ItemType Directory -Path build/rec-gif-check -Force | Out-Null
    $flags = Get-MicaCFlags
    $sources = Get-SourceGroups -Groups @('SRC_ENTRY', 'SRC_BASE') -Exclude @('lang.c')
    & gcc @flags '-Wl,--subsystem,console' -o build/rec-gif-check/check.exe @sources tools/checks/check_rec_gif.c `
        -nostdlib -nostartfiles -e start '-Wl,--gc-sections' -lkernel32 -luser32 -lgdi32 -ldwmapi -lole32 -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'GIF check compilation failed.' }
    & ./build/rec-gif-check/check.exe
    if ($LASTEXITCODE -ne 0) { throw "GIF checks failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
