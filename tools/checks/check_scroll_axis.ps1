$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    New-Item -ItemType Directory -Path build/scroll-axis-check -Force | Out-Null
    & gcc -Isrc -Ires -std=c11 -Os -fwhole-program -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 `
        tools/checks/check_scroll_axis.c -o build/scroll-axis-check/check.exe -lgdi32 -luser32
    if ($LASTEXITCODE -ne 0) { throw 'Scroll axis check compilation failed.' }
    & ./build/scroll-axis-check/check.exe
    if ($LASTEXITCODE -ne 0) { throw "Scroll axis checks failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
