# Requires the OCR module and verified line2para weights in build/ocr.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    # ocr_dir resolves the module relative to check.exe.
    $modules = 'build/line2para-check/ocr'
    New-Item -ItemType Directory -Path $modules -Force | Out-Null
    foreach ($file in @('onnxruntime.dll', 'PP-OCRv6_det_tiny.onnx', 'PP-OCRv6_rec_tiny.onnx', 'line2para_1_2-epoch12-signed-1.625.onnx')) {
        Copy-Item -LiteralPath "build/ocr/$file" -Destination $modules -Force
    }
    Get-ChildItem build/ocr -Filter '*140*.dll' | Copy-Item -Destination $modules -Force
    $flags = Get-MicaCFlags
    $src = Get-BuildSources
    $sources = @((Get-SourceGroups -Groups @('SRC_ENTRY', 'SRC_BASE', 'SRC_IPC', 'SRC_NET') -Exclude @('json.c') -Sources $src)) +
        @('tools/checks/check_line2para.c', 'src/translate/line2para.c', 'src/shared/text/para.c', 'src/shared/text/para_style.c',
          'src/ocr/ocr.c', 'src/ocr/ocr_get.c',
          'src/shared/ocr/ocr_lines.c', 'src/shared/ocr/pp_ocr.c')
    & gcc @flags -DCONSOLE -o build/line2para-check/check.exe @sources `
        -nostdlib -nostartfiles -e start '-Wl,--gc-sections' -lkernel32 -luser32 -lgdi32 -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'line2para check compilation failed.' }
    & ./build/line2para-check/check.exe
    if ($LASTEXITCODE -ne 0) { throw "line2para check failed (exit $LASTEXITCODE). Check build/ocr." }
} finally {
    Pop-Location
}
