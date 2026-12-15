# Shared repository root and source-list helpers for tools/ scripts.
# Parses grouped SRC_* variables directly from build.bat so build.bat stays the single source of truth.

function Get-RepoRoot {
    param([string]$StartDir = $PSScriptRoot)
    $dir = (Resolve-Path -LiteralPath $StartDir).Path
    while ($dir) {
        if (Test-Path -LiteralPath (Join-Path $dir 'build.bat') -PathType Leaf) {
            return $dir
        }
        $parent = Split-Path -Parent $dir
        if (-not $parent -or $parent -eq $dir) { break }
        $dir = $parent
    }
    throw "Could not locate repository root (build.bat) from $StartDir."
}

function Get-BuildSources {
    param([string]$RepoRoot = (Get-RepoRoot))
    $batPath = Join-Path $RepoRoot 'build.bat'
    if (-not (Test-Path -LiteralPath $batPath -PathType Leaf)) {
        throw "build.bat not found at $batPath."
    }
    $rawLines = Get-Content -LiteralPath $batPath
    $logical = New-Object System.Collections.Generic.List[string]
    $acc = ''
    foreach ($line in $rawLines) {
        if ($line -match '^(.*)\^\s*$') {
            $acc += $Matches[1]
        } else {
            $logical.Add($acc + $line)
            $acc = ''
        }
    }
    if ($acc) { $logical.Add($acc) }

    $vars = @{}
    foreach ($line in $logical) {
        if ($line -match '^\s*set\s+"(SRC_[A-Za-z0-9_]+)=(.*)"\s*$' -or
            $line -match '^\s*set\s+(SRC_[A-Za-z0-9_]+)=(.+?)\s*$') {
            $name = $Matches[1].ToUpperInvariant()
            $val = $Matches[2]
            $val = [regex]::Replace($val, '%(SRC_[A-Za-z0-9_]+)%', {
                param($m)
                $key = $m.Groups[1].Value.ToUpperInvariant()
                if ($vars.ContainsKey($key)) { return ($vars[$key] -join ' ') }
                return ''
            })
            $items = @($val.Trim() -split '\s+' | Where-Object { $_ } | ForEach-Object { $_ -replace '\\', '/' })
            $vars[$name] = [string[]]$items
        }
    }
    if ($vars.Count -eq 0) {
        throw "No SRC_* source groups found in $batPath."
    }
    return $vars
}

function Select-FilteredSources {
    param(
        [string[]]$Items,
        [string[]]$Exclude = @()
    )
    $list = New-Object System.Collections.Generic.List[string]
    $normEx = @($Exclude | ForEach-Object { ($_ -replace '\\', '/').Trim() } | Where-Object { $_ })
    foreach ($item in $Items) {
        if (-not $item) { continue }
        $skip = $false
        $leaf = [System.IO.Path]::GetFileName($item)
        foreach ($ex in $normEx) {
            if ($item -ieq $ex -or $leaf -ieq $ex) {
                $skip = $true
                break
            }
        }
        if (-not $skip) { $list.Add($item) }
    }
    return ,([string[]]$list.ToArray())
}

function Get-SourceGroups {
    param(
        [Parameter(Mandatory = $true)][string[]]$Groups,
        [string[]]$Exclude = @(),
        [hashtable]$Sources = (Get-BuildSources)
    )
    $list = New-Object System.Collections.Generic.List[string]
    foreach ($g in $Groups) {
        $key = $g.ToUpperInvariant()
        if (-not $Sources.ContainsKey($key)) {
            throw "Source group '$key' not found in build.bat."
        }
        foreach ($item in $Sources[$key]) { $list.Add($item) }
    }
    [string[]]$res = Select-FilteredSources -Items $list.ToArray() -Exclude $Exclude
    return ,$res
}

function Get-MicaExeSources {
    param(
        [string[]]$Exclude = @(),
        [hashtable]$Sources = (Get-BuildSources)
    )
    $exeGroups = @(
        'SRC_ENTRY', 'SRC_APP_DAEMON', 'SRC_OVERLAY', 'SRC_CAPTURE', 'SRC_RENDER',
        'SRC_PIN', 'SRC_IMAGE', 'SRC_CONFIG', 'SRC_UI', 'SRC_RULER', 'SRC_SETTINGS',
        'SRC_NET', 'SRC_BASE', 'SRC_IPC', 'SRC_TR_SHARED', 'SRC_TR_GUI', 'SRC_OCR',
        'SRC_SCROLL', 'SRC_RECORD', 'SRC_SHELF'
    )
    [string[]]$res = Get-SourceGroups -Groups $exeGroups -Exclude $Exclude -Sources $Sources
    return ,$res
}

function Get-MicaComSources {
    param(
        [string[]]$Exclude = @(),
        [hashtable]$Sources = (Get-BuildSources)
    )
    $comGroups = @(
        'SRC_ENTRY', 'SRC_APP_CLI', 'SRC_NET', 'SRC_BASE', 'SRC_IPC', 'SRC_TR_SHARED'
    )
    [string[]]$res = Get-SourceGroups -Groups $comGroups -Exclude $Exclude -Sources $Sources
    return ,$res
}

function Get-MicaCFlags {
    return [string[]]@(
        '-Isrc', '-Ires', '-std=c11', '-Os', '-Wall', '-Wextra',
        '-Wno-unused-parameter', '-Wno-missing-field-initializers',
        '-D_WIN32_WINNT=0x0A00', '-DWINVER=0x0A00',
        '-fno-math-errno', '-ffunction-sections', '-fdata-sections', '-fno-ident'
    )
}

function Get-MicaLdFlags {
    return [string[]]@(
        '-nostdlib', '-nostartfiles', '-e', 'start', '-s', '-Wl,--gc-sections',
        '-Wl,--nxcompat', '-Wl,--dynamicbase', '-Wl,--high-entropy-va'
    )
}
