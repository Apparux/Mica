# Opens a small window for some seconds and lets the long screenshot scroll it by itself.
# With -Title (and -Part left,top,right,bottom in percent) it scrolls that window instead.
param([string]$Title = '', [int[]]$Part = @(), [switch]$Sideways)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    New-Item -ItemType Directory -Path build/scroll-auto-check -Force | Out-Null
    $sources = @(Get-SourceGroups -Groups @('SRC_BASE', 'SRC_RENDER', 'SRC_SCROLL') `
            -Exclude @('crt.c', 'scroll_ui.c', 'scroll_drive.c', 'scroll_render.c', 'scroll_cli.c', 'scroll_edit.c', 'scroll_edit_render.c') -Sources (Get-BuildSources))
    # the real colors, so that the picture of the bar shows what users see
    $base = Get-Content src/overlay/ov_base.S -Raw
    $colors = foreach ($name in 'Light', 'Dark') {
        $rows = [regex]::Match($base, "(?m)^kPal${name}:\s+\.long (.+)\r?\n\s+\.long (.+)").Groups
        "-DPAL_$($name.ToUpper())=$($rows[1].Value.Trim()),$($rows[2].Value.Trim())" -replace ' '
    }
    & gcc @(Get-MicaCFlags) @colors -o build/scroll-auto-check/check.exe tools/checks/check_scroll_auto.c src/ui/ui_chrome.c @sources `
        '-Wl,--gc-sections' -lkernel32 -luser32 -lgdi32 -ldwmapi
    if ($LASTEXITCODE -ne 0) { throw 'Auto-scroll check compilation failed.' }
    $arguments = @()
    if ($Title) { $arguments = @($Title) + $Part; if ($Sideways) { $arguments += 'shift' } }
    & ./build/scroll-auto-check/check.exe @arguments
    if ($LASTEXITCODE -ne 0) { throw "Auto-scroll checks failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
