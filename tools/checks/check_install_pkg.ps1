$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"

$repoRoot = Get-RepoRoot $PSScriptRoot
Push-Location $repoRoot
$testRegPath = 'HKCU:\Software\MicaCheckArpTemp'
try {
    $workDir = 'build/install-pkg-check'
    New-Item -ItemType Directory -Path $workDir -Force | Out-Null

    # 1. Compile and run isolated HKCU ARP registration/lookup/removal check
    $cflags = Get-MicaCFlags
    $ldflags = Get-MicaLdFlags
    $src = Get-BuildSources
    $baseSources = @(Get-SourceGroups -Groups @('SRC_ENTRY', 'SRC_BASE') -Exclude @('lang.c') -Sources $src)

    & gcc @cflags -DSETUP '-DwWinMain=setup_unused_wWinMain' -DMICA_ARP_TEST_KEY -c src/app/setup.c -o "$workDir/setup.o"
    if ($LASTEXITCODE -ne 0) { throw 'Failed to compile setup.c for ARP check.' }

    & gcc @cflags -DMICA_ARP_TEST_KEY -c src/app/uninstall.c -o "$workDir/uninstall.o"
    if ($LASTEXITCODE -ne 0) { throw 'Failed to compile uninstall.c for ARP check.' }

    # with a finished build at hand: what its installer unpacks is compared with the two programs
    $built = @('build/setup.res', 'build/Mica.exe', 'build/Mica.com')
    $setupRes = @()
    if (-not (@($built | ForEach-Object { Test-Path -LiteralPath $_ -PathType Leaf }) -contains $false)) {
        $setupRes = @('-DCHECK_SETUP_FILES', 'build/setup.res')
    } else {
        Write-Host 'No finished build; skipped the comparison of the installer''s files.'
    }

    & gcc @cflags -DMICA_ARP_TEST_KEY '-Wl,--subsystem,console' -o "$workDir/check.exe" `
        @baseSources 'src/net/module_archive.c' 'tools/checks/check_install_pkg.c' "$workDir/setup.o" "$workDir/uninstall.o" @setupRes `
        @ldflags -lkernel32 -luser32 -lgdi32 -lole32 -lshell32 -ladvapi32 -luuid -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'Failed to link check_install_pkg.exe.' }

    & "./$workDir/check.exe"
    if ($LASTEXITCODE -ne 0) { throw "ARP registry check failed (exit $LASTEXITCODE)." }
    if (Test-Path -LiteralPath $testRegPath) {
        throw "Isolated ARP test key still exists: $testRegPath"
    }

    # 2. Verify portable zip archive contains Mica.exe + Mica.com at archive root
    $commonRaw = [System.IO.File]::ReadAllText((Join-Path $repoRoot 'src/core/common.h'), [System.Text.Encoding]::UTF8)
    if ($commonRaw -notmatch '(?m)^#define\s+MICA_VERSION\s+L"([^"]+)"\s*$') {
        throw 'Could not parse MICA_VERSION from src/core/common.h.'
    }
    $version = $Matches[1]

    $stageDir = "$workDir/stage"
    $unzipDir = "$workDir/unzip"
    Remove-Item -LiteralPath $stageDir, $unzipDir -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Path $stageDir, $unzipDir -Force | Out-Null

    if ((Test-Path -LiteralPath 'build/Mica.exe' -PathType Leaf) -and (Test-Path -LiteralPath 'build/Mica.com' -PathType Leaf)) {
        Copy-Item -LiteralPath 'build/Mica.exe', 'build/Mica.com' -Destination $stageDir -Force
    } else {
        [System.IO.File]::WriteAllText((Join-Path $stageDir 'Mica.exe'), 'dummy exe', [System.Text.UTF8Encoding]::new($false))
        [System.IO.File]::WriteAllText((Join-Path $stageDir 'Mica.com'), 'dummy com', [System.Text.UTF8Encoding]::new($false))
    }

    $zipPath = "$workDir/Mica_${version}_portable_x64.zip"
    Remove-Item -LiteralPath $zipPath -Force -ErrorAction SilentlyContinue
    $tar = Join-Path $env:SystemRoot 'System32\tar.exe'
    & $tar -a -c -f $zipPath -C $stageDir Mica.exe Mica.com
    if ($LASTEXITCODE -ne 0) { throw 'tar.exe failed to create portable zip.' }

    Expand-Archive -LiteralPath $zipPath -DestinationPath $unzipDir -Force
    if (-not (Test-Path -LiteralPath "$unzipDir/Mica.exe" -PathType Leaf) -or
        -not (Test-Path -LiteralPath "$unzipDir/Mica.com" -PathType Leaf)) {
        throw 'Portable zip missing Mica.exe or Mica.com at archive root.'
    }

    # 3. Generate and validate Scoop + WinGet manifests
    $setupForHash = 'build/Mica_win_setup_amd64.exe'
    if (-not (Test-Path -LiteralPath $setupForHash -PathType Leaf)) {
        $setupForHash = "$workDir/dummy_setup.exe"
        [System.IO.File]::WriteAllText($setupForHash, 'dummy setup', [System.Text.UTF8Encoding]::new($false))
    }
    $setupHashUpper = (Get-FileHash -LiteralPath $setupForHash -Algorithm SHA256).Hash.ToUpperInvariant()
    $zipHashLower = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()

    $manifestOut = "$workDir/manifests"
    Remove-Item -LiteralPath $manifestOut -Recurse -Force -ErrorAction SilentlyContinue
    & "$repoRoot/tools/pack/gen_pkg_manifests.ps1" -Version $version -SetupExe $setupForHash -PortableZip $zipPath -OutDir $manifestOut | Out-Null

    $scoopPath = "$manifestOut/scoop/bucket/mica.json"
    $scoop = [System.IO.File]::ReadAllText((Resolve-Path $scoopPath), [System.Text.Encoding]::UTF8) | ConvertFrom-Json
    if ($scoop.version -ne $version) { throw "Scoop version mismatch: $($scoop.version)" }
    if ($scoop.env_add_path -ne '.') { throw "Scoop env_add_path mismatch: $($scoop.env_add_path)" }
    if ($scoop.architecture.'64bit'.hash -ne $zipHashLower) { throw 'Scoop sha256 mismatch.' }
    foreach ($p in @('Mica.ini', 'translate.ini', 'ocr', 'translate-offline')) {
        if ($scoop.persist -notcontains $p) { throw "Scoop persist missing '$p'." }
    }
    if ($scoop.pre_install.Count -lt 2) { throw 'Scoop pre_install missing.' }
    if ($scoop.autoupdate.architecture.'64bit'.url -notlike '*Mica_$version_portable_x64.zip') {
        throw 'Scoop autoupdate url mismatch.'
    }

    # Verify Scoop pre_install initializes UTF-8 without BOM
    $persist_dir = "$workDir/persist-test"
    Remove-Item -LiteralPath $persist_dir -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Path $persist_dir -Force | Out-Null
    foreach ($cmd in $scoop.pre_install) {
        Invoke-Expression $cmd
    }
    $iniBytes = [System.IO.File]::ReadAllBytes((Join-Path $persist_dir 'Mica.ini'))
    if ($iniBytes.Length -ge 3 -and $iniBytes[0] -eq 0xEF -and $iniBytes[1] -eq 0xBB -and $iniBytes[2] -eq 0xBF) {
        throw 'Scoop pre_install wrote a UTF-8 BOM to Mica.ini.'
    }
    $iniText = [System.Text.Encoding]::UTF8.GetString($iniBytes)
    if ($iniText -notmatch '\[Mica\]\r\nauto_update=0\r\nauto_install=0\r\n') {
        throw "Unexpected pre_install Mica.ini content: $iniText"
    }
    if (-not (Test-Path -LiteralPath (Join-Path $persist_dir 'translate.ini') -PathType Leaf)) {
        throw 'Scoop pre_install did not create translate.ini.'
    }

    $wingetDir = "$manifestOut/winget/manifests/d/dark-hxx/Mica/$version"
    $instYaml = [System.IO.File]::ReadAllText((Resolve-Path "$wingetDir/dark-hxx.Mica.installer.yaml"), [System.Text.Encoding]::UTF8)
    foreach ($needle in @(
        'DisplayName: Mica',
        'Publisher: dark-hxx',
        "DisplayVersion: $version",
        'Silent: /S',
        'Upgrade: /update',
        "InstallerSha256: $setupHashUpper"
    )) {
        if ($instYaml -notmatch [regex]::Escape($needle)) {
            throw "WinGet installer YAML missing '$needle'."
        }
    }

    $wingetCmd = Get-Command winget.exe -ErrorAction SilentlyContinue
    if ($wingetCmd) {
        & $wingetCmd.Source validate --manifest $wingetDir
        if ($LASTEXITCODE -ne 0) { throw "winget validate failed (exit $LASTEXITCODE)." }
    } else {
        Write-Host 'winget.exe not found; skipped winget validate.'
    }

    Write-Host 'install_pkg check passed.'
} finally {
    if (Test-Path -LiteralPath $testRegPath) {
        Remove-Item -LiteralPath $testRegPath -Force -ErrorAction SilentlyContinue
    }
    Pop-Location
}
