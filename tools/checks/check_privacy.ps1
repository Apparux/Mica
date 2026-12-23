$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    New-Item -ItemType Directory -Path build/privacy-check -Force | Out-Null
    $src = Get-BuildSources
    $sources = @((Get-SourceGroups -Groups @('SRC_ENTRY', 'SRC_BASE') -Exclude @('lang.c') -Sources $src)) +
        @('tools/checks/check_privacy.c', 'src/shared/ocr/privacy.c', 'src/render/draw.S')
    & gcc -Isrc -Ires -std=c11 -Os -DCONSOLE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 `
        -ffunction-sections -fdata-sections -fno-math-errno `
        -o build/privacy-check/rules.exe @sources `
        -nostdlib -nostartfiles -e start '-Wl,--gc-sections' -lkernel32 -luser32 -lgdi32 -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'Privacy check compilation failed.' }
    & ./build/privacy-check/rules.exe
    if ($LASTEXITCODE -ne 0) { throw "Privacy check failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
