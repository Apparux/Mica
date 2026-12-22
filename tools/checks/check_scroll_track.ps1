$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    New-Item -ItemType Directory -Path build/scroll-track-check -Force | Out-Null
    & gcc -Isrc -Ires -std=c11 -Os -fwhole-program -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 `
        tools/checks/check_scroll_track.c -o build/scroll-track-check/check.exe -lgdi32 -luser32
    if ($LASTEXITCODE -ne 0) { throw 'Scroll track check compilation failed.' }
    & ./build/scroll-track-check/check.exe
    if ($LASTEXITCODE -ne 0) { throw "Scroll track checks failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
