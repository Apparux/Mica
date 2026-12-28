param(
    [ValidateSet('fast', 'all', 'ocr', 'desktop')]
    [string]$Suite = 'fast',
    [string]$Filter = ''
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/lib/build_sources.ps1"

$repoRoot = Get-RepoRoot $PSScriptRoot
Push-Location $repoRoot
try {
    $catalog = @(
        [pscustomobject]@{ Name = 'beautify';      Suite = 'fast';    Path = 'tools/checks/check_beautify.ps1' }
        [pscustomobject]@{ Name = 'clipboard';     Suite = 'fast';    Path = 'tools/checks/check_clipboard.ps1' }
        [pscustomobject]@{ Name = 'font_list';     Suite = 'fast';    Path = 'tools/checks/check_font_list.ps1' }
        [pscustomobject]@{ Name = 'helper_names';  Suite = 'fast';    Path = 'tools/checks/check_helper_names.ps1' }
        [pscustomobject]@{ Name = 'install_pkg';   Suite = 'fast';    Path = 'tools/checks/check_install_pkg.ps1' }
        [pscustomobject]@{ Name = 'pin_text';      Suite = 'fast';    Path = 'tools/checks/check_pin_text.ps1' }
        [pscustomobject]@{ Name = 'privacy';       Suite = 'fast';    Path = 'tools/checks/check_privacy.ps1' }
        [pscustomobject]@{ Name = 'qr';            Suite = 'fast';    Path = 'tools/checks/check_qr.ps1' }
        [pscustomobject]@{ Name = 'rec_gif';       Suite = 'fast';    Path = 'tools/checks/check_rec_gif.ps1' }
        [pscustomobject]@{ Name = 'shared';        Suite = 'fast';    Path = 'tools/checks/shared/check_shared.ps1' }
        [pscustomobject]@{ Name = 'snap_point';    Suite = 'fast';    Path = 'tools/checks/check_snap_point.ps1' }
        [pscustomobject]@{ Name = 'scroll_crop';   Suite = 'fast';    Path = 'tools/checks/check_scroll_crop.ps1' }
        [pscustomobject]@{ Name = 'scroll_stitch'; Suite = 'fast';    Path = 'tools/checks/check_scroll_stitch.ps1' }
        [pscustomobject]@{ Name = 'scroll_track'; Suite = 'fast';    Path = 'tools/checks/check_scroll_track.ps1' }
        [pscustomobject]@{ Name = 'scroll_axis';  Suite = 'fast';    Path = 'tools/checks/check_scroll_axis.ps1' }
        [pscustomobject]@{ Name = 'scroll_cli';    Suite = 'fast';    Path = 'tools/checks/check_scroll_cli.ps1' }
        [pscustomobject]@{ Name = 'translation';   Suite = 'fast';    Path = 'tools/checks/check_translation.ps1' }
        [pscustomobject]@{ Name = 'tray';          Suite = 'fast';    Path = 'tools/checks/check_tray.ps1' }
        [pscustomobject]@{ Name = 'preferences';   Suite = 'fast';    Path = 'tools/checks/preferences/check_preferences.ps1' }
        [pscustomobject]@{ Name = 'rec_fallback';  Suite = 'desktop'; Path = 'tools/checks/check_rec_fallback.ps1' }
        [pscustomobject]@{ Name = 'shelf_life';    Suite = 'desktop'; Path = 'tools/checks/check_shelf_life.ps1' }
        [pscustomobject]@{ Name = 'scroll_auto';   Suite = 'desktop'; Path = 'tools/checks/check_scroll_auto.ps1' }
        [pscustomobject]@{ Name = 'cli_agent';     Suite = 'desktop'; Path = 'tools/checks/check_cli_agent.ps1' }
        [pscustomobject]@{ Name = 'ocr_modes';     Suite = 'ocr';     Path = 'tools/checks/check_ocr_modes.ps1' }
        [pscustomobject]@{ Name = 'line2para';     Suite = 'ocr';     Path = 'tools/checks/check_line2para.ps1' }
    )

    $suiteSpecified = $PSBoundParameters.ContainsKey('Suite')
    $selected = @($catalog | Where-Object {
        if ($Filter -and -not $suiteSpecified) {
            return ($_.Name -like "*$Filter*") -or ($_.Name -like $Filter)
        }
        $inSuite = ($Suite -eq 'all') -or ($_.Suite -eq $Suite)
        if (-not $inSuite) { return $false }
        if ($Filter) { return ($_.Name -like "*$Filter*") -or ($_.Name -like $Filter) }
        return $true
    })

    if ($selected.Count -eq 0) {
        Write-Host "No checks matched Suite='$Suite' Filter='$Filter'." -ForegroundColor Yellow
        exit 2
    }

    $results = New-Object System.Collections.Generic.List[object]
    $failed = 0
    foreach ($entry in $selected) {
        Write-Host "=== [$($entry.Suite)] $($entry.Name) ($($entry.Path)) ===" -ForegroundColor Cyan
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $entry.Path
        $code = $LASTEXITCODE
        $sw.Stop()
        $status = if ($code -eq 0) { 'PASS' } else { 'FAIL' }
        if ($code -ne 0) {
            $failed++
            Write-Host "--> FAIL ($($entry.Name), exit $code, $([int]$sw.ElapsedMilliseconds) ms)" -ForegroundColor Red
        } else {
            Write-Host "--> PASS ($($entry.Name), $([int]$sw.ElapsedMilliseconds) ms)" -ForegroundColor Green
        }
        $results.Add([pscustomobject]@{
            Check  = $entry.Name
            Suite  = $entry.Suite
            Status = $status
            Exit   = $code
            Ms     = [int]$sw.ElapsedMilliseconds
        })
    }

    Write-Host ''
    Write-Host '=== Summary ===' -ForegroundColor Cyan
    $results | Format-Table -AutoSize | Out-String | Write-Host
    Write-Host ("Total: {0}, Passed: {1}, Failed: {2}" -f $results.Count, ($results.Count - $failed), $failed)
    if ($failed -gt 0) { exit 1 }
} finally {
    Pop-Location
}
