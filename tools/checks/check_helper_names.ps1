# The names helpers run under (src/core/role_exe.c): links next to an installed Mica.exe, none next to a portable
# one, and new ones after an update has replaced the file they led to.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
$dir = 'build/helper-names-check'
$held = $null

function Check([bool]$ok, [string]$what) {
    if (-not $ok) { throw "FAILED: $what" }
    Write-Host "ok: $what"
}

function Get-Paths([string]$exe, [string]$mode) {
    $out = @(& $exe path $mode)
    if ($LASTEXITCODE -ne 0 -or $out.Count -ne 2) { throw "$exe path $mode failed (exit $LASTEXITCODE)." }
    return @($out | ForEach-Object { Split-Path -Leaf $_ })
}

try {
    if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
    New-Item -ItemType Directory -Path $dir -Force | Out-Null
    $flags = Get-MicaCFlags
    $src = Get-BuildSources
    $sources = @((Get-SourceGroups -Groups @('SRC_ENTRY', 'SRC_BASE') -Exclude @('lang.c') -Sources $src)) +
        @('tools/checks/check_helper_names.c')
    & gcc @flags -DCONSOLE '-Wl,--subsystem,console' -o "$dir/Mica.exe" @sources `
        -nostdlib -nostartfiles -e start '-Wl,--gc-sections' -lkernel32 -luser32 -lgdi32 -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'Helper name check compilation failed.' }
    $exe = "$dir/Mica.exe"

    Check ((Get-Paths $exe '--ocr')[0] -eq 'Mica.exe' -and @(Get-ChildItem $dir).Count -eq 1) 'a lone Mica.exe gets no other files'

    Set-Content "$dir/Mica.com" 'stands for the installed copy'
    $names = @{ '--shelf' = 'Mica.Shelf.exe'; '--settings' = 'Mica.Settings.exe'; '--ocr' = 'Mica.OCR.exe'
        '--translate' = 'Mica.Translate.exe'; '--translate-offline' = 'Mica.Translate.exe'; '--record' = 'Mica.Record.exe' }
    foreach ($mode in $names.Keys) {
        Check ((Get-Paths $exe $mode)[0] -eq $names[$mode] -and (Test-Path "$dir/$($names[$mode])")) "$mode runs as $($names[$mode])"
    }
    Check ((Get-Paths $exe '--save-dialog')[0] -eq 'Mica.exe') 'other modes keep Mica.exe'
    $nested = Get-Paths "$dir/Mica.OCR.exe" '--translate'
    Check ($nested[0] -eq 'Mica.Translate.exe' -and $nested[1] -eq 'Mica.exe') 'a helper knows Mica.exe and the names of the others'

    # An update moves Mica.exe aside and puts another file there, while a helper of the old one still runs.
    $held = Start-Process (Resolve-Path "$dir/Mica.OCR.exe").Path 'hold' -WindowStyle Hidden -PassThru
    Start-Sleep -Milliseconds 500
    Check ((Get-Process -Id $held.Id).ProcessName -eq 'Mica.OCR') 'Windows shows the helper under its own name'
    Copy-Item $exe "$dir/Mica.exe.new"
    Move-Item $exe "$dir/Mica.exe.old"
    Move-Item "$dir/Mica.exe.new" $exe
    Check ((Get-Paths $exe '--ocr')[0] -eq 'Mica.OCR.exe') 'the name is given again after an update'
    $links = @(& fsutil hardlink list $exe | ForEach-Object { Split-Path -Leaf $_ })
    Check ($links -contains 'Mica.OCR.exe') 'and leads to the new file'
    $left = @(Get-ChildItem $dir -File | Where-Object { $_.Name -notmatch '^Mica(\.(Shelf|Settings|OCR|Translate|Record))?\.exe$|^Mica\.com$|\.old$' })
    Check ($left.Count -eq 0) 'what is left over has a name the next start deletes'
} finally {
    if ($held -and -not $held.HasExited) { Stop-Process -Id $held.Id -Force; $held.WaitForExit() }
    if (Test-Path $dir) { Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue }
    Pop-Location
}
