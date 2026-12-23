$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    New-Item -ItemType Directory -Path build/snap-point-check -Force | Out-Null
    $flags = Get-MicaCFlags
    $src = Get-BuildSources
    $sources = @((Get-SourceGroups -Groups @('SRC_ENTRY', 'SRC_BASE') -Exclude @('lang.c') -Sources $src)) +
        @('tools/checks/check_snap_point.c', 'tools/checks/check_snap_controls.c',
          'tools/checks/check_snap_tree.c',
          'src/overlay/snap_panels.c', 'src/shared/detect/panels.c', 'src/capture/shot.S')
    & gcc @flags '-Wl,--subsystem,console' -o build/snap-point-check/check.exe @sources `
        -nostdlib -nostartfiles -e start '-Wl,--gc-sections' -lkernel32 -luser32 -lgdi32 -ldwmapi -luuid -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'Element-at-point check compilation failed.' }
    & ./build/snap-point-check/check.exe
    if ($LASTEXITCODE -ne 0) { throw "Element-at-point checks failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
