$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    $dir = 'build/pin-text-check'
    New-Item -ItemType Directory -Path $dir -Force | Out-Null
    $flags = Get-MicaCFlags
    $src = Get-BuildSources
    $sources = @((Get-SourceGroups -Groups @('SRC_ENTRY', 'SRC_BASE', 'SRC_PIN') `
        -Exclude @('lang.c', 'pin.c', 'pin_ops.c', 'pin_paint.c', 'pin_zoom.c', 'pin_qr.c', 'pin_edit.c') -Sources $src)) + @('tools/checks/check_pin_text.c')
    & gcc @flags -DCONSOLE -o "$dir/check.exe" @sources `
        -nostdlib -nostartfiles -e start '-Wl,--gc-sections,--subsystem,console' -lkernel32 -luser32 -lgdi32 -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'Pin text compilation failed.' }
    & "$dir/check.exe"
    if ($LASTEXITCODE -ne 0) { throw "Pin text checks failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
