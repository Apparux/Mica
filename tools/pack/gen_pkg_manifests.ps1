param(
    [string]$Version = '',
    [string]$SetupExe = '',
    [string]$PortableZip = '',
    [string]$SetupSha256 = '',
    [string]$ZipSha256 = '',
    [string]$OutDir = 'build/pkg-manifests',
    [string]$Repo = 'dark-hxx/Mica'
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

if (-not $Version) {
    $commonPath = Join-Path $repoRoot 'src/core/common.h'
    $commonRaw = [System.IO.File]::ReadAllText($commonPath, [System.Text.Encoding]::UTF8)
    if ($commonRaw -match '(?m)^#define\s+MICA_VERSION\s+L"([^"]+)"\s*$') {
        $Version = $Matches[1]
    } else {
        throw "Could not parse MICA_VERSION from $commonPath."
    }
}

if ($Version -cnotmatch '^\d+\.\d+\.\d+$') {
    throw "Invalid Version '$Version'. Expected MAJOR.MINOR.PATCH."
}

if (-not $SetupSha256) {
    if (-not $SetupExe) {
        $SetupExe = 'build/dist/Mica_win_setup_amd64.exe'
    }
    if (-not (Test-Path -LiteralPath $SetupExe -PathType Leaf)) {
        throw "Setup installer not found: $SetupExe"
    }
    $SetupSha256 = (Get-FileHash -LiteralPath $SetupExe -Algorithm SHA256).Hash
}

if (-not $ZipSha256) {
    if (-not $PortableZip) {
        $PortableZip = "build/dist/Mica_${Version}_portable_x64.zip"
    }
    if (-not (Test-Path -LiteralPath $PortableZip -PathType Leaf)) {
        throw "Portable zip not found: $PortableZip"
    }
    $ZipSha256 = (Get-FileHash -LiteralPath $PortableZip -Algorithm SHA256).Hash
}

if ($SetupSha256 -notmatch '^[0-9a-fA-F]{64}$') {
    throw "Invalid SetupSha256 '$SetupSha256'."
}
if ($ZipSha256 -notmatch '^[0-9a-fA-F]{64}$') {
    throw "Invalid ZipSha256 '$ZipSha256'."
}

$scoopHash = $ZipSha256.ToLowerInvariant()
$wingetHash = $SetupSha256.ToUpperInvariant()
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)

function Write-TextFile {
    param([string]$Path, [string]$Text, [string]$Eol = "`r`n")
    $parent = Split-Path -Parent $Path
    if ($parent) {
        New-Item -ItemType Directory -Path $parent -Force | Out-Null
    }
    $norm = ($Text -replace "`r`n", "`n") -replace "`n", $Eol
    [System.IO.File]::WriteAllText($Path, $norm, $utf8NoBom)
}

# ---- Scoop manifest --------------------------------------------------------------

$scoopDir = Join-Path $OutDir 'scoop/bucket'
$scoopPath = Join-Path $scoopDir 'mica.json'
$zipUrl = "https://github.com/$Repo/releases/download/v$Version/Mica_${Version}_portable_x64.zip"
$autoUrl = "https://github.com/$Repo/releases/download/v`$version/Mica_`$version_portable_x64.zip"

$scoopObj = [ordered]@{
    version      = $Version
    description  = 'Lightweight Windows screenshot, screen pin, OCR, translation, and screen recording tool with a native AI Agent CLI'
    homepage     = "https://github.com/$Repo"
    license      = 'MIT'
    architecture = [ordered]@{
        '64bit' = [ordered]@{
            url  = $zipUrl
            hash = $scoopHash
        }
    }
    env_add_path = '.'
    shortcuts    = , @('Mica.exe', 'Mica')
    persist      = @('Mica.ini', 'translate.ini', 'ocr', 'translate-offline')
    pre_install  = @(
        'if (!(Test-Path "$persist_dir\Mica.ini")) { [System.IO.File]::WriteAllText("$persist_dir\Mica.ini", "[Mica]`r`nauto_update=0`r`nauto_install=0`r`n", [System.Text.UTF8Encoding]::new($false)) }',
        'if (!(Test-Path "$persist_dir\translate.ini")) { [System.IO.File]::WriteAllText("$persist_dir\translate.ini", "", [System.Text.UTF8Encoding]::new($false)) }'
    )
    notes        = 'Run "Mica.com status --json" to test the CLI or "Mica.com settings agent" to install AI Agent skills.'
    checkver     = 'github'
    autoupdate   = [ordered]@{
        architecture = [ordered]@{
            '64bit' = [ordered]@{
                url = $autoUrl
            }
        }
    }
}

$scoopJson = ($scoopObj | ConvertTo-Json -Depth 10) + "`n"
Write-TextFile -Path $scoopPath -Text $scoopJson -Eol "`n"

# ---- WinGet manifests (schema 1.10.0) --------------------------------------------

$wingetDir = Join-Path $OutDir "winget/manifests/d/dark-hxx/Mica/$Version"
$setupUrl = "https://github.com/$Repo/releases/download/v$Version/Mica_win_setup_amd64.exe"
$releaseNotesUrl = "https://github.com/$Repo/releases/tag/v$Version"

$verYaml = @"
# Created using Mica gen_pkg_manifests.ps1
# yaml-language-server: `$schema=https://aka.ms/winget-manifest.version.1.10.0.schema.json

PackageIdentifier: dark-hxx.Mica
PackageVersion: $Version
DefaultLocale: en-US
ManifestType: version
ManifestVersion: 1.10.0
"@

$instYaml = @"
# Created using Mica gen_pkg_manifests.ps1
# yaml-language-server: `$schema=https://aka.ms/winget-manifest.installer.1.10.0.schema.json

PackageIdentifier: dark-hxx.Mica
PackageVersion: $Version
Platform:
- Windows.Desktop
MinimumOSVersion: 10.0.17763.0
InstallerType: exe
Scope: user
InstallModes:
- interactive
- silent
InstallerSwitches:
  Silent: /S
  SilentWithProgress: /S
  InstallLocation: /D="<INSTALLPATH>"
  Upgrade: /update
UpgradeBehavior: install
AppsAndFeaturesEntries:
- DisplayName: Mica
  Publisher: dark-hxx
  DisplayVersion: $Version
  InstallerType: exe
Installers:
- Architecture: x64
  InstallerUrl: $setupUrl
  InstallerSha256: $wingetHash
ManifestType: installer
ManifestVersion: 1.10.0
"@

$enYaml = @"
# Created using Mica gen_pkg_manifests.ps1
# yaml-language-server: `$schema=https://aka.ms/winget-manifest.defaultLocale.1.10.0.schema.json

PackageIdentifier: dark-hxx.Mica
PackageVersion: $Version
PackageLocale: en-US
Publisher: dark-hxx
PublisherUrl: https://github.com/dark-hxx
PublisherSupportUrl: https://github.com/$Repo/issues
PackageName: Mica
PackageUrl: https://github.com/$Repo
License: MIT
LicenseUrl: https://github.com/$Repo/blob/main/LICENSE
ShortDescription: Lightweight Windows tool for screenshots, screen pins, OCR, translation, and screen recording.
Description: |-
  Mica is a lightweight native Windows screenshot, annotation, screen pin, scrolling capture, OCR, translation, and screen recording tool built with C11 and x86-64 assembly without a C runtime. It also includes Mica.com for headless CLI and AI Agent workflows.
Moniker: mica
Tags:
- screenshot
- annotation
- ocr
- screen-recorder
- pin
- cli
ReleaseNotesUrl: $releaseNotesUrl
ManifestType: defaultLocale
ManifestVersion: 1.10.0
"@

$zhYaml = @"
# Created using Mica gen_pkg_manifests.ps1
# yaml-language-server: `$schema=https://aka.ms/winget-manifest.locale.1.10.0.schema.json

PackageIdentifier: dark-hxx.Mica
PackageVersion: $Version
PackageLocale: zh-CN
Publisher: dark-hxx
PublisherUrl: https://github.com/dark-hxx
PublisherSupportUrl: https://github.com/$Repo/issues
PackageName: Mica
PackageUrl: https://github.com/$Repo
License: MIT
LicenseUrl: https://github.com/$Repo/blob/main/LICENSE
ShortDescription: 轻量、快速的 Windows 截图、贴图、OCR 识别、翻译与录屏工具。
Description: |-
  Mica 是一款基于 C11 与 x86-64 汇编开发的轻量原生 Windows 截图、标注、桌面贴图、滚动长截图、本地 OCR 识字、文本与图片翻译及录屏工具，无 C 运行库依赖，并内置面向命令行与 AI Agent 的 Mica.com 接口。
Tags:
- 截图
- 标注
- 贴图
- 录屏
- ocr
- cli
ReleaseNotesUrl: $releaseNotesUrl
ManifestType: locale
ManifestVersion: 1.10.0
"@

Write-TextFile -Path (Join-Path $wingetDir 'dark-hxx.Mica.yaml') -Text $verYaml
Write-TextFile -Path (Join-Path $wingetDir 'dark-hxx.Mica.installer.yaml') -Text $instYaml
Write-TextFile -Path (Join-Path $wingetDir 'dark-hxx.Mica.locale.en-US.yaml') -Text $enYaml
Write-TextFile -Path (Join-Path $wingetDir 'dark-hxx.Mica.locale.zh-CN.yaml') -Text $zhYaml

Write-Host "Generated Scoop manifest: $scoopPath"
Write-Host "Generated WinGet manifests: $wingetDir"
