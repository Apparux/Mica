# The two programs as the installer carries them (res/setup.rc): the size, then the bytes deflated.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
$build = Join-Path (Get-RepoRoot $PSScriptRoot) 'build'
foreach ($name in @('Mica.exe', 'Mica.com')) {
    $data = [IO.File]::ReadAllBytes((Join-Path $build $name))
    $file = [IO.File]::Create((Join-Path $build "$name.z"))
    try {
        $size = [BitConverter]::GetBytes([uint32]$data.Length)
        $file.Write($size, 0, $size.Length)
        $deflate = [IO.Compression.DeflateStream]::new($file, [IO.Compression.CompressionLevel]::Optimal)
        $deflate.Write($data, 0, $data.Length)
        $deflate.Dispose()
    } finally {
        $file.Dispose()
    }
}
