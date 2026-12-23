$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    New-Item -ItemType Directory -Path build/beautify-check -Force | Out-Null
    $flags = Get-MicaCFlags
    $src = Get-BuildSources
    $groups = Get-SourceGroups -Groups @('SRC_ENTRY', 'SRC_BASE', 'SRC_CONFIG', 'SRC_RENDER') -Sources $src
    $sources = @($groups) + @(
        'src/image/image.S',
        'src/image/image_clip.c',
        'src/shared/beautify/beautify.c',
        'src/shared/beautify/beautify_frame.c',
        'tools/checks/check_beautify.c'
    )
    & gcc @flags '-Wl,--subsystem,console' -o build/beautify-check/check.exe @sources `
        -nostdlib -nostartfiles -e start '-Wl,--gc-sections' -lkernel32 -luser32 -lgdi32 -luuid -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'Beautify check compilation failed.' }
    & ./build/beautify-check/check.exe
    if ($LASTEXITCODE -ne 0) { throw "Beautify checks failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
