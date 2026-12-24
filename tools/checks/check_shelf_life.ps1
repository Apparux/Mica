# How long the pin shelf's process lives: it leaves when the shelf is empty and closed, and stays while it holds a
# picture. An isolated build with its own window classes and cache folder: the user's Mica is not touched.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../lib/build_sources.ps1"
Push-Location (Get-RepoRoot $PSScriptRoot)
$dir = 'build/shelf-life-check'
$localAppData = $env:LOCALAPPDATA
$started = New-Object System.Collections.Generic.List[object]

function Check([bool]$ok, [string]$what) {
    if (-not $ok) { throw "FAILED: $what" }
    Write-Host "ok: $what"
}

function Get-Shelves { return @(Get-Process -Name 'Mica.Shelf' -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "*shelf-life-check*" }) }

function Wait-Shelves([int]$count, [int]$ms) {
    $until = [DateTime]::Now.AddMilliseconds($ms)
    while (@(Get-Shelves).Count -ne $count -and [DateTime]::Now -lt $until) { Start-Sleep -Milliseconds 100 }
    return @(Get-Shelves).Count -eq $count
}

# What runs and which files there are: the reason a wait was too short cannot be found afterwards.
function Show-State {
    $procs = Get-CimInstance Win32_Process -Filter "Name like 'Mica%'" | Where-Object { $_.CommandLine -like '*shelf-life-check*' }
    $procs | ForEach-Object { Write-Host "  process $($_.ProcessId) $($_.Name): $($_.CommandLine)" }
    Get-ChildItem $dir -File | ForEach-Object { Write-Host "  file $($_.Name)" }
}

function Set-SaveDir([string]$path) {
    [IO.File]::WriteAllText((Join-Path (Resolve-Path $dir) 'Mica.ini'), "[Mica]`r`nsave_dir=$path`r`n", [Text.UTF8Encoding]::new($false))
}

# A picture handed to the shelf as the resident process does it (ShelfPixWire); true when it was taken.
Add-Type -Namespace MicaCheck -Name Wire -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] struct CopyData { public IntPtr id; public int size; public IntPtr data; }
[DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowW(string cls, string title);
[DllImport("user32.dll")] static extern IntPtr SendMessageTimeoutW(IntPtr w, uint m, IntPtr wp, ref CopyData lp, uint flags, uint ms, out IntPtr res);
public static bool Add(string cls) {
    int[] wire = new int[3 + 8 * 6];
    wire[0] = 8; wire[1] = 6;
    for (int i = 3; i < wire.Length; i++) wire[i] = 0x336699;
    GCHandle h = GCHandle.Alloc(wire, GCHandleType.Pinned);
    CopyData cd = new CopyData { id = (IntPtr)0x4C534E10, size = wire.Length * 4, data = h.AddrOfPinnedObject() };
    IntPtr res;
    SendMessageTimeoutW(FindWindowW(cls, null), 0x4A, IntPtr.Zero, ref cd, 2, 5000, out res);
    h.Free();
    return res != IntPtr.Zero;
}
'@

function Start-Mica([string[]]$arguments) {
    $p = Start-Process $script:exe $arguments -PassThru
    $started.Add($p)
    return $p
}

try {
    if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
    New-Item -ItemType Directory -Path $dir -Force | Out-Null
    @'
#define DAEMON_CLASS L"Mica.shelf_check.daemon"
#define DAEMON_MUTEX L"Local\\Mica.shelf_check.daemon"
#define REC_CLI_CLASS L"Mica.shelf_check.rec.cli"
#define SHELF_CLASS L"Mica.shelf_check.shelf"
#define SHELF_EDGE_CLASS L"Mica.shelf_check.shelf.e"
#define SHELF_PREVIEW_CLASS L"Mica.shelf_check.shelf.p"
#define SHELF_MUTEX L"Local\\Mica.shelf_check.shelf"
#define SHELF_READY_EVENT L"Local\\Mica.shelf_check.shelf.ready"
#define SHELF_IDLE_MS 1500
'@ | Set-Content -Path "$dir/defs.h" -Encoding ASCII
    $flags = @((Get-MicaCFlags)) + @('-include', "$dir/defs.h")
    $ld = Get-MicaLdFlags
    & windres --input-format=rc -O coff -I res res/Mica.rc "$dir/Mica.res"
    if ($LASTEXITCODE -ne 0) { throw 'Shelf check resource compilation failed.' }
    $sources = @((Get-MicaExeSources -Sources (Get-BuildSources))) + @("$dir/Mica.res")
    & gcc @flags '-Wl,--subsystem,windows' -o "$dir/Mica.exe" @sources @ld -lkernel32 -luser32 -lgdi32 -ldwmapi -limm32 -luuid -lgcc
    if ($LASTEXITCODE -ne 0) { throw 'Shelf check compilation failed.' }
    Set-Content "$dir/Mica.com" 'stands for the installed copy'
    $script:exe = (Resolve-Path "$dir/Mica.exe").Path
    $env:LOCALAPPDATA = (New-Item -ItemType Directory "$dir/local").FullName
    $save = (New-Item -ItemType Directory "$dir/pictures").FullName
    Set-SaveDir $save
    $cache = "$save/Shelf"

    # --daemon: started as Mica.com does it, without the message about hotkeys the user's Mica holds
    $daemon = Start-Mica @('start', '--daemon')
    Start-Sleep -Milliseconds 1500
    Check (-not $daemon.HasExited -and @(Get-Shelves).Count -eq 0) 'an empty shelf starts no process'
    Stop-Process -Id $daemon.Id -Force; $daemon.WaitForExit()

    New-Item -ItemType Directory -Path $cache -Force | Out-Null
    Add-Type -AssemblyName System.Drawing
    $bmp = New-Object System.Drawing.Bitmap 40, 30
    $png = Join-Path $cache 'shelf_check.png'
    $bmp.Save($png, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    $daemon = Start-Mica @('start', '--daemon')
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $up = Wait-Shelves 1 5000
    if (-not $up) {
        Write-Host "  daemon exited: $($daemon.HasExited)"
        Show-State
        Write-Host "  within 30 s: $(Wait-Shelves 1 25000), $($sw.ElapsedMilliseconds) ms"
        Show-State
    }
    Check $up 'a kept picture starts it, under the name Mica.Shelf'
    Start-Sleep -Milliseconds 4000
    Check (@(Get-Shelves).Count -eq 1 -and (Test-Path $png)) 'it stays while it holds a picture'
    Stop-Process -Id $daemon.Id -Force; $daemon.WaitForExit()
    Get-Shelves | Stop-Process -Force
    Check (Wait-Shelves 0 3000) 'the shelf is stopped for the next step'

    Remove-Item $png
    Start-Mica @('--shelf') | Out-Null
    Start-Sleep -Milliseconds 700
    $first = $started[$started.Count - 1]
    Check (-not $first.HasExited) 'an empty shelf that was started waits for its picture'
    Check ($first.WaitForExit(6000)) 'and leaves when none comes'

    $p = Start-Mica @('--shelf')
    Start-Sleep -Milliseconds 700
    Check ([MicaCheck.Wire]::Add('Mica.shelf_check.shelf')) 'a picture is taken'
    Check (@(Get-ChildItem $cache -Filter 'shelf_*.png').Count -eq 1) 'and kept in the folder pictures are saved in'
    $p | Stop-Process -Force; $p.WaitForExit()

    # a folder on a drive that is not there: nothing is kept, and nowhere else either
    $used = @(Get-PSDrive -PSProvider FileSystem).Name
    $free = @('Z', 'Y', 'X', 'W', 'V', 'U') | Where-Object { $used -notcontains $_ -and -not (Test-Path "${_}:\") } | Select-Object -First 1
    Set-SaveDir "${free}:\pictures"
    Start-Mica @('--shelf') | Out-Null
    Start-Sleep -Milliseconds 700
    Check (-not [MicaCheck.Wire]::Add('Mica.shelf_check.shelf')) 'without its folder the picture is refused'
    Check (@(Get-ChildItem $cache -Filter 'shelf_*.png').Count -eq 1) 'and the other folder is left as it was'
    Check (-not (Test-Path "$env:LOCALAPPDATA/Mica")) 'nothing is written to LOCALAPPDATA'
} finally {
    $env:LOCALAPPDATA = $localAppData
    foreach ($p in $started) { if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue } }
    Get-Shelves | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 300
    if (Test-Path $dir) { Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue }
    Pop-Location
}
