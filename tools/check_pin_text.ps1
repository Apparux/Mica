$ErrorActionPreference = 'Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $dir = 'build/pin-text-check'
    New-Item -ItemType Directory -Path $dir -Force | Out-Null
    $flags = @('-Isrc', '-Ires', '-std=c11', '-Os', '-Wall', '-Wextra', '-Wno-unused-parameter',
        '-DCONSOLE', '-ffunction-sections', '-fdata-sections', '-fno-math-errno')
    & gcc @flags -o "$dir/check.exe" src/start.S tools/check_pin_text.c src/pin_text.c src/util.c src/crt.c `
        -nostdlib -nostartfiles -e start '-Wl,--gc-sections,--subsystem,console' -lkernel32 -luser32 -lgdi32 -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'Pin text compilation failed.' }
    & "$dir/check.exe"
    if ($LASTEXITCODE -ne 0) { throw "Pin text checks failed (exit $LASTEXITCODE)." }
} finally {
    Pop-Location
}
