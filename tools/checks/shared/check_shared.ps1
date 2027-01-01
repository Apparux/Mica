# Runs every shared algorithm the way Windows builds it and the way other systems do, and compares
# both with shared_golden.txt. -Update writes that file anew after a deliberate change.
param([switch]$Update)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
try {
    $out = 'build/shared'
    New-Item -ItemType Directory -Path $out -Force | Out-Null
    $here = 'tools/checks/shared'
    $golden = "$here/shared_golden.txt"
    $cases = @("$here/main.c", "$here/shared_draw.c", "$here/shared_pictures.c", "$here/shared_text.c", "$here/shared_history.c", "$here/shared_scroll_auto.c",
        "$here/shared_s9.c", "$here/check_qr_gen.c")
    $shared = @(Get-ChildItem src/shared -Recurse -Filter *.c | ForEach-Object { $_.FullName })
    # The Swift package compiles src/shared with no include path at all.
    $rooted = @(Get-ChildItem src/shared -Recurse -Include *.c, *.h | Select-String -Pattern '#include "(shared|core)/')
    if ($rooted) { throw "Files in src/shared include each other by relative path: $($rooted -join '; ')" }
    $common = @(Get-MicaCFlags) + @("-I$here", '-DCONSOLE')
    # Off Windows the C rasterizer and the character tables stand in for draw.S and the system.
    $elsewhere = @('raster.c', 'char_class.c', 'platform_posix.c')
    $libs = @('-lkernel32', '-luser32', '-lgdi32')

    function Invoke-Gcc {
        & gcc @args
        if ($LASTEXITCODE -ne 0) { throw "Compilation failed: $($args[-1])" }
    }

    $native = @($shared | Where-Object { $elsewhere -notcontains (Split-Path $_ -Leaf) })
    Invoke-Gcc @common '-Wl,--gc-sections' @cases @native src/render/draw.S src/render/draw_aa.S `
        src/core/util.c src/core/platform_win.c @libs -o "$out/windows.exe"

    # Memory and code pages still come from Windows, whose pictures have another layout.
    Invoke-Gcc @common -c src/core/util.c -Dimg_create=win_img_create -Dimg_destroy=win_img_destroy -o "$out/util.o"
    Invoke-Gcc @common -c src/core/platform_win.c -Dch_space=win_space -Dch_alnum=win_alnum -Dch_mark=win_mark `
        -Dtext_han_script=win_han -o "$out/platform.o"
    $portable = @($shared | Where-Object { (Split-Path $_ -Leaf) -ne 'platform_posix.c' })
    Invoke-Gcc @common -DMICA_PORTABLE '-ffp-contract=off' '-Wl,--gc-sections' @cases @portable "$here/portable_img.c" `
        "$out/util.o" "$out/platform.o" @libs -o "$out/portable.exe"

    $runs = [ordered]@{}
    foreach ($form in 'windows', 'portable') {
        $lines = @(& "./$out/$form.exe")
        if ($LASTEXITCODE -ne 0) { throw "$form.exe stopped (exit $LASTEXITCODE) after: $($lines[-1])" }
        $runs[$form] = $lines
    }
    if ($Update) {
        [System.IO.File]::WriteAllText((Join-Path (Get-Location) $golden), ($runs['windows'] -join "`n") + "`n")
        Write-Host "Wrote $golden."
    }
    $want = @(Get-Content $golden)
    $bad = 0
    foreach ($form in $runs.Keys) {
        foreach ($d in @(Compare-Object $want $runs[$form] | Where-Object SideIndicator -eq '=>')) {
            $name = ($d.InputObject -split ' ')[0]
            # A newer Windows knows more letters; the tables are what the other systems use.
            if ($form -eq 'windows' -and $name -like 'system_*') {
                Write-Host "note: $name differs on this Windows; see tools/gen/gen_char_tables.py"
                continue
            }
            Write-Host "FAIL ($form): $name"
            $bad++
        }
        if ($runs[$form].Count -ne $want.Count) { Write-Host "FAIL ($form): $($runs[$form].Count) cases"; $bad++ }
    }
    Write-Host "$($want.Count) cases in 2 forms, $bad failures"
    if ($bad) { throw 'The shared code gives different results.' }
} finally {
    Pop-Location
}
