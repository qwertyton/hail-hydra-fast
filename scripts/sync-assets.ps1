#requires -Version 5.1
<#
.SYNOPSIS
    Copies runtime assets from the reference Python project into dist/.

.DESCRIPTION
    Copies only the asset files listed in SPEC.md section 4:
      templates\**, assets\**, modes\harvest\config.json,
      modes\harvest\templates\**, bot\ocr.ps1, accounts.example.txt,
      accounts.example.json, README.md, Run-Hail-Hydra.bat

    Personal/runtime data is NEVER copied:
      accounts.txt, accounts.json, state.json, config.json (real), logs\,
      screenshots\, modes\harvest\status.json, worker.pid, stop.flag

    dist\config.json is generated from the canonical defaults when missing.
#>
[CmdletBinding()]
param(
    [string]$Source = 'D:\project\hail-hydra',
    [string]$Dest = '',
    [switch]$ForceConfig
)

$ErrorActionPreference = 'Stop'

if (-not $Dest) {
    $Dest = Join-Path (Split-Path -Parent $PSScriptRoot) 'dist'
}

function Write-Step([string]$Message) {
    Write-Host "[sync-assets] $Message"
}

if (-not (Test-Path -LiteralPath $Source -PathType Container)) {
    throw "Reference project not found: $Source"
}

New-Item -ItemType Directory -Force -Path $Dest | Out-Null

function Copy-Tree([string]$RelativeSource, [string]$RelativeDest) {
    $src = Join-Path $Source $RelativeSource
    $dst = Join-Path $Dest $RelativeDest
    if (-not (Test-Path -LiteralPath $src -PathType Container)) {
        Write-Warning "Skipping missing directory: $src"
        return 0
    }
    New-Item -ItemType Directory -Force -Path $dst | Out-Null
    $count = 0
    Get-ChildItem -LiteralPath $src -Recurse -Force | ForEach-Object {
        $rel = $_.FullName.Substring($src.Length).TrimStart('\', '/')
        $target = Join-Path $dst $rel
        if ($_.PSIsContainer) {
            New-Item -ItemType Directory -Force -Path $target | Out-Null
        } else {
            $parent = Split-Path -Parent $target
            if (-not (Test-Path -LiteralPath $parent)) {
                New-Item -ItemType Directory -Force -Path $parent | Out-Null
            }
            Copy-Item -LiteralPath $_.FullName -Destination $target -Force
            $count++
        }
    }
    return $count
}

function Copy-One([string]$RelativeSource, [string]$RelativeDest) {
    $src = Join-Path $Source $RelativeSource
    $dst = Join-Path $Dest $RelativeDest
    if (-not (Test-Path -LiteralPath $src -PathType Leaf)) {
        Write-Warning "Skipping missing file: $src"
        return 0
    }
    $parent = Split-Path -Parent $dst
    if (-not (Test-Path -LiteralPath $parent)) {
        New-Item -ItemType Directory -Force -Path $parent | Out-Null
    }
    Copy-Item -LiteralPath $src -Destination $dst -Force
    return 1
}

$total = 0

$total += Copy-Tree 'templates' 'templates'
Write-Step "templates copied"
$total += Copy-Tree 'assets' 'assets'
Write-Step "assets copied"
$total += Copy-Tree 'modes\harvest\templates' 'modes\harvest\templates'
Write-Step "harvest templates copied"

$total += Copy-One 'modes\harvest\config.json' 'modes\harvest\config.json'
$total += Copy-One 'bot\ocr.ps1' 'bot\ocr.ps1'
$total += Copy-One 'accounts.example.txt' 'accounts.example.txt'
$total += Copy-One 'accounts.example.json' 'accounts.example.json'
$total += Copy-One 'README.md' 'README.md'
$total += Copy-One 'Run-Hail-Hydra.bat' 'Run-Hail-Hydra.bat'
Write-Step "single files copied"

# Project-local template overrides (versioned here so release packages keep
# fixed crops/thresholds even when the reference project has older templates).
$repoRoot = Split-Path -Parent $PSScriptRoot
$overrideRoot = Join-Path $repoRoot 'resources\templates'
if (Test-Path -LiteralPath $overrideRoot -PathType Container) {
    $overrideCount = 0
    Get-ChildItem -LiteralPath $overrideRoot -Recurse -File | ForEach-Object {
        $rel = $_.FullName.Substring($overrideRoot.Length).TrimStart('\', '/')
        $target = Join-Path $Dest (Join-Path 'templates' $rel)
        $parent = Split-Path -Parent $target
        if (-not (Test-Path -LiteralPath $parent)) {
            New-Item -ItemType Directory -Force -Path $parent | Out-Null
        }
        Copy-Item -LiteralPath $_.FullName -Destination $target -Force
        $overrideCount++
        $total++
    }
    Write-Step "template overrides applied ($overrideCount files)"
}

# Harvest template overrides (e.g. item-agnostic golden gather-prompt frame).
$harvestOverrideRoot = Join-Path $repoRoot 'resources\harvest_templates'
if (Test-Path -LiteralPath $harvestOverrideRoot -PathType Container) {
    $harvestOverrideCount = 0
    Get-ChildItem -LiteralPath $harvestOverrideRoot -Recurse -File | ForEach-Object {
        $rel = $_.FullName.Substring($harvestOverrideRoot.Length).TrimStart('\', '/')
        $target = Join-Path $Dest (Join-Path 'modes\harvest\templates' $rel)
        $parent = Split-Path -Parent $target
        if (-not (Test-Path -LiteralPath $parent)) {
            New-Item -ItemType Directory -Force -Path $parent | Out-Null
        }
        Copy-Item -LiteralPath $_.FullName -Destination $target -Force
        $harvestOverrideCount++
        $total++
    }
    Write-Step "harvest template overrides applied ($harvestOverrideCount files)"
}

# dist\config.json is generated from canonical defaults, never copied from the
# reference project (the live config.json may contain personal settings).
$configPath = Join-Path $Dest 'config.json'
if ($ForceConfig -or -not (Test-Path -LiteralPath $configPath -PathType Leaf)) {
    $configJson = @'
{
  "mumu_dir": "C:\\Program Files\\Netease\\MuMuPlayer",
  "instance": 0,
  "adb_port": null,
  "package": "com.ggv.roworldsea.aos",
  "server_name": "Stormy Knight",
  "server_tabs": ["Prontera", "Morroc", "Geffen"],
  "templates_dir": "templates",
  "screenshots_dir": "screenshots",
  "logs_dir": "logs",
  "match_threshold": 0.82,
  "delay_min": 0.25,
  "delay_max": 0.6,
  "sleep_scale": 0.4,
  "check_interval": 0.3,
  "stuck_timeout": 60.0,
  "quest_click_point": [230, 285],
  "quest_click_interval": 2.5,
  "dialogue_skip_point": [1495, 40],
  "screenshots_max_files": 200,
  "screenshots_max_age_days": 7,
  "adb_transport": "auto",
  "foreground_cache_ms": 0,
  "match_threads": 0,
  "ocr_backend": "auto"
}
'@
    [System.IO.File]::WriteAllText($configPath, $configJson, (New-Object System.Text.UTF8Encoding($false)))
    Write-Step "config.json generated from defaults"
} else {
    Write-Step "config.json kept (already exists)"
}

# Safety check: forbidden files must not exist in dist because of this script.
$forbidden = @(
    'accounts.txt', 'accounts.json', 'state.json',
    'logs', 'screenshots',
    'modes\harvest\status.json', 'modes\harvest\worker.pid', 'modes\harvest\stop.flag',
    'modes\harvest\accounts.txt', 'modes\harvest\accounts.json', 'modes\harvest\state.json'
)
foreach ($f in $forbidden) {
    $p = Join-Path $Dest $f
    if (Test-Path -LiteralPath $p) {
        Write-Warning "Runtime/personal file present in dist (not copied by this script): $f"
    }
}

Write-Step "done: $total asset files copied to $Dest"
