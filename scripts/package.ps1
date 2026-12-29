#requires -Version 5.1
<#
.SYNOPSIS
    Build Release, compose a clean runtime folder and create the Windows x64 zip.

.DESCRIPTION
    Steps:
      1. scripts\build.ps1 -Preset windows-x64-release
      2. scripts\sync-assets.ps1 (copies reference templates/assets into dist\)
      3. Stage dist\package\hail-hydra\ with ONLY shippable files:
         hail-hydra.exe, hail-hydra-gui.exe, Run-Hail-Hydra.bat, bot\ocr.ps1,
         templates\, assets\, modes\harvest\ (config.json + templates\),
         config.json (defaults), accounts.example.*, README.md
      4. Compress-Archive -> dist\hail-hydra-cpp-windows-x64.zip

    Personal/runtime files (accounts.txt, accounts.json, state.json, logs\,
    screenshots\, modes\harvest\status.json, worker.pid, stop.flag) are never
    included in the package.
#>
[CmdletBinding()]
param(
    [string]$Preset = 'windows-x64-release',
    [string]$AssetSource = 'D:\project\hail-hydra',
    [string]$Notes = '',
    [switch]$SkipBuild,
    [switch]$SkipSync
)

$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
$Dist = Join-Path $RepoRoot 'dist'
$StageRoot = Join-Path $Dist 'package'
$AppDir = Join-Path $StageRoot 'hail-hydra'
$ZipPath = Join-Path $Dist 'hail-hydra-cpp-windows-x64.zip'
$ManifestPath = Join-Path $Dist 'update.json'
$AssetName = 'hail-hydra-cpp-windows-x64.zip'

function Get-AppVersion {
    $file = Join-Path $RepoRoot 'cmake\Version.cmake'
    $text = Get-Content -LiteralPath $file -Raw
    $major = [regex]::Match($text, 'set\(HAIL_HYDRA_VERSION_MAJOR\s+(\d+)\)').Groups[1].Value
    $minor = [regex]::Match($text, 'set\(HAIL_HYDRA_VERSION_MINOR\s+(\d+)\)').Groups[1].Value
    $patch = [regex]::Match($text, 'set\(HAIL_HYDRA_VERSION_PATCH\s+(\d+)\)').Groups[1].Value
    if (-not $major -or -not $minor -or -not $patch) {
        throw 'Cannot read HAIL_HYDRA_VERSION_* from cmake\Version.cmake'
    }
    return "$major.$minor.$patch"
}

function Write-Step([string]$Message) {
    Write-Host "[package] $Message"
}

if (-not $SkipBuild) {
    Write-Step 'Building Release...'
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build.ps1') -Preset $Preset
    if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)" }
}

if (-not $SkipSync) {
    Write-Step 'Syncing assets into dist\...'
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'sync-assets.ps1') -Source $AssetSource -ForceConfig
    if ($LASTEXITCODE -ne 0) { throw "sync-assets failed ($LASTEXITCODE)" }
}

foreach ($required in @('hail-hydra.exe', 'hail-hydra-gui.exe', 'hail-hydra-updater.exe', 'config.json', 'Run-Hail-Hydra.bat', 'bot\ocr.ps1', 'templates', 'assets', 'modes\harvest\config.json')) {
    if (-not (Test-Path -LiteralPath (Join-Path $Dist $required))) {
        throw "Missing required dist item: $required (run scripts\sync-assets.ps1)"
    }
}

Write-Step 'Staging clean package folder...'
if (Test-Path -LiteralPath $StageRoot) {
    Remove-Item -LiteralPath $StageRoot -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $AppDir | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $AppDir 'bot') | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $AppDir 'modes\harvest') | Out-Null

function Copy-Tree([string]$From, [string]$To) {
    if (-not (Test-Path -LiteralPath $From -PathType Container)) {
        Write-Warning "Skipping missing directory: $From"
        return
    }
    New-Item -ItemType Directory -Force -Path $To | Out-Null
    Get-ChildItem -LiteralPath $From -Recurse -Force | ForEach-Object {
        $rel = $_.FullName.Substring($From.Length).TrimStart('\', '/')
        $target = Join-Path $To $rel
        if ($_.PSIsContainer) {
            New-Item -ItemType Directory -Force -Path $target | Out-Null
        } else {
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $target) | Out-Null
            Copy-Item -LiteralPath $_.FullName -Destination $target -Force
        }
    }
}

function Copy-IfExists([string]$Rel, [string]$DestRel = '') {
    $src = Join-Path $Dist $Rel
    if (-not (Test-Path -LiteralPath $src -PathType Leaf)) {
        Write-Warning "Skipping missing file: $Rel"
        return
    }
    $dst = if ($DestRel) { Join-Path $AppDir $DestRel } else { Join-Path $AppDir $Rel }
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $dst) | Out-Null
    Copy-Item -LiteralPath $src -Destination $dst -Force
}

# Executables and launchers
Copy-IfExists 'hail-hydra.exe'
Copy-IfExists 'hail-hydra-gui.exe'
Copy-IfExists 'hail-hydra-updater.exe'
Copy-IfExists 'Run-Hail-Hydra.bat'
Copy-IfExists 'README.md'
Copy-IfExists 'config.json'
Copy-IfExists 'accounts.example.txt'
Copy-IfExists 'accounts.example.json'
Copy-IfExists 'bot\ocr.ps1'

# Asset trees (exclude runtime/private files defensively)
Copy-Tree (Join-Path $Dist 'templates') (Join-Path $AppDir 'templates')
Copy-Tree (Join-Path $Dist 'assets') (Join-Path $AppDir 'assets')
Copy-Tree (Join-Path $Dist 'modes\harvest\templates') (Join-Path $AppDir 'modes\harvest\templates')
Copy-IfExists 'modes\harvest\config.json'

# Remove any forbidden runtime files that might have slipped into staging.
$forbidden = @(
    'accounts.txt', 'accounts.json', 'state.json',
    'logs', 'screenshots',
    'modes\harvest\status.json', 'modes\harvest\worker.pid', 'modes\harvest\stop.flag',
    'modes\harvest\accounts.txt', 'modes\harvest\accounts.json', 'modes\harvest\state.json'
)
foreach ($f in $forbidden) {
    $p = Join-Path $AppDir $f
    if (Test-Path -LiteralPath $p) {
        Remove-Item -LiteralPath $p -Recurse -Force
    }
}

Write-Step 'Creating zip...'
if (Test-Path -LiteralPath $ZipPath) { Remove-Item -LiteralPath $ZipPath -Force }
# Compress-Archive -Path <folder> stores the folder itself at the zip root.
Compress-Archive -Path $AppDir -DestinationPath $ZipPath -CompressionLevel Optimal -Force
$zipInfo = Get-Item -LiteralPath $ZipPath
$sizeMb = [math]::Round($zipInfo.Length / 1MB, 1)
$files = (Get-ChildItem -LiteralPath $AppDir -Recurse -File | Measure-Object).Count

# update.json is uploaded next to the zip as a separate release asset. The
# in-app updater reads releases/latest/download/update.json, so every release
# MUST include this file with the SHA-256 of the exact zip being uploaded.
$version = Get-AppVersion
$sha256 = (Get-FileHash -LiteralPath $ZipPath -Algorithm SHA256).Hash.ToLowerInvariant()
$manifest = [ordered]@{
    schema       = 1
    version      = $version
    tag          = "v$version"
    asset        = $AssetName
    sha256       = $sha256
    size         = [int64]$zipInfo.Length
    notes        = $Notes
    published_at = [DateTime]::UtcNow.ToString('yyyy-MM-ddTHH:mm:ssZ')
}
$manifestJson = ($manifest | ConvertTo-Json -Depth 4) + "`n"
[System.IO.File]::WriteAllText($ManifestPath, $manifestJson, (New-Object System.Text.UTF8Encoding($false)))
Write-Step "Manifest ready: $ManifestPath (version $version, sha256 $sha256)"
Write-Step "Package ready: $ZipPath ($files files, $sizeMb MB)"
