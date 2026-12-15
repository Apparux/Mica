$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    New-Item -ItemType Directory -Path build/font-list-check -Force | Out-Null
    $flags = Get-MicaCFlags
    $src = Get-BuildSources
    $sources = @((Get-SourceGroups -Groups @('SRC_ENTRY', 'SRC_BASE') -Sources $src)) +
        @('tools/checks/check_font_list.c', 'src/ui/font_list.c')
    & gcc @flags '-Wl,--subsystem,console' -o build/font-list-check/check.exe @sources `
        -nostdlib -nostartfiles -e start '-Wl,--gc-sections' -lkernel32 -luser32 -lgdi32 -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'Font list check compilation failed.' }
    & ./build/font-list-check/check.exe
    if ($LASTEXITCODE -ne 0) { throw "Font list checks failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
