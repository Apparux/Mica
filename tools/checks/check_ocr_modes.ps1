param([switch]$DownloadSmall)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    $dir = 'build/ocr-modes-check'
    New-Item -ItemType Directory -Force -Path "$dir/ocr" | Out-Null
    $tiny = @('onnxruntime.dll', 'PP-OCRv6_det_tiny.onnx', 'PP-OCRv6_rec_tiny.onnx')
    foreach ($file in $tiny) { Copy-Item -LiteralPath "build/ocr/$file" -Destination "$dir/ocr" -Force }
    Get-ChildItem build/ocr -Filter '*140*.dll' | Copy-Item -Destination "$dir/ocr" -Force
    $flags = Get-MicaCFlags
    $src = Get-BuildSources
    $sources = @((Get-SourceGroups -Groups @('SRC_ENTRY', 'SRC_BASE', 'SRC_IPC', 'SRC_NET') -Exclude @('json.c') -Sources $src)) +
        @('tools/checks/check_ocr_modes.c', 'src/ocr/ocr.c', 'src/ocr/ocr_system.c', 'src/ocr/ocr_get.c',
          'src/shared/ocr/ocr_lines.c', 'src/shared/ocr/pp_ocr.c')
    & gcc @flags -DCONSOLE @sources `
        -nostdlib -nostartfiles -e start '-Wl,--gc-sections,--subsystem,console' -lkernel32 -luser32 -lgdi32 -lgcc -o "$dir/check.exe"
    if ($LASTEXITCODE -ne 0) { throw 'OCR fixture compilation failed.' }
    Set-Content "$dir/Mica.ini" -Encoding Unicode -Value "[Mica]`r`nocr_small=0"
    & "$dir/check.exe" tiny
    if ($LASTEXITCODE -ne 0) { throw "Tiny fixture failed (exit $LASTEXITCODE)." }
    & "$dir/check.exe" system
    if ($LASTEXITCODE -eq 77) { Write-Output 'Windows OCR unavailable in this process.' }
    elseif ($LASTEXITCODE -ne 0) { throw "System OCR fixture failed (exit $LASTEXITCODE)." }
    if ($DownloadSmall) {
        & "$dir/check.exe" download
        if ($LASTEXITCODE -ne 0) { throw "Small download fixture failed (exit $LASTEXITCODE)." }
        Set-Content "$dir/Mica.ini" -Encoding Unicode -Value "[Mica]`r`nocr_small=1"
        & "$dir/check.exe" small
        if ($LASTEXITCODE -ne 0) { throw "Small fixture failed (exit $LASTEXITCODE)." }
    }
} finally {
    Pop-Location
}
