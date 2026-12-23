$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Push-Location $repoRoot
try {
    $outDir = 'build/qr-check'
    New-Item -ItemType Directory -Path $outDir -Force | Out-Null

    $cflags = @(
        '-Isrc', '-Ires', '-std=c11', '-Os', '-Wall', '-Wextra',
        '-Wno-unused-parameter', '-Wno-missing-field-initializers',
        '-D_WIN32_WINNT=0x0A00', '-DWINVER=0x0A00', '-DCONSOLE',
        '-fno-math-errno', '-ffunction-sections', '-fdata-sections', '-fno-ident'
    )
    $ldflags = @(
        '-Wl,--subsystem,console', '-nostdlib', '-nostartfiles', '-e', 'start',
        '-s', '-Wl,--gc-sections', '-Wl,--nxcompat', '-Wl,--dynamicbase', '-Wl,--high-entropy-va'
    )
    $libs = @('-lkernel32', '-luser32', '-lgdi32', '-lgcc')

    # Compile qr_*.c individually first so object .text/.rdata sizes can be inspected.
    $qrUnits = @('qr_detect', 'qr_decode', 'qr_scan', 'barcode')
    $qrObjs = @()
    foreach ($u in $qrUnits) {
        $obj = "$outDir/$u.o"
        & gcc @cflags -c "src/shared/qr/$u.c" -o $obj
        if ($LASTEXITCODE -ne 0) { throw "Failed to compile src/shared/qr/$u.c" }
        $qrObjs += $obj
    }

    $sources = @(
        'src/core/start.S',
        'src/core/crt.c',
        'src/core/util.c',
        'src/core/platform_win.c',
        'src/shared/base.c',
        'tools/checks/shared/check_qr_gen.c',
        'tools/checks/check_qr.c'
    ) + $qrObjs

    & gcc @cflags @ldflags -o "$outDir/check.exe" @sources @libs
    if ($LASTEXITCODE -ne 0) { throw 'QR check compilation/linking failed.' }

    & "./$outDir/check.exe"
    if ($LASTEXITCODE -ne 0) { throw "QR checks failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
