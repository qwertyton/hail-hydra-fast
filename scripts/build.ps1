#requires -Version 5.1
<#
.SYNOPSIS
    Configure + build (+ test) hail-hydra-cpp with a CMake preset.

.DESCRIPTION
    Works with both toolchains prepared by scripts\bootstrap.ps1:
      * Visual Studio Build Tools installed (cl.exe available via environment)
      * Portable user-mode MSVC under D:\tools (activates D:\tools\msvc-env.ps1)

    Example:
      powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Test
      powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Preset windows-x64-debug -Test
      powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
#>
[CmdletBinding()]
param(
    [ValidateSet('windows-x64-debug', 'windows-x64-release')]
    [string]$Preset = 'windows-x64-release',
    [switch]$Test,
    [switch]$Clean,
    [switch]$ConfigureOnly,
    [string]$ToolsDir = ''
)

$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $RepoRoot

if (-not $ToolsDir) {
    if ($env:HAIL_HYDRA_TOOLS) { $ToolsDir = $env:HAIL_HYDRA_TOOLS }
    elseif (Test-Path -LiteralPath 'D:\tools\msvc-env.ps1') { $ToolsDir = 'D:\tools' }
    elseif (Test-Path -LiteralPath 'C:\tools\msvc-env.ps1') { $ToolsDir = 'C:\tools' }
    else { $ToolsDir = '' }
}

if ($ToolsDir -and (Test-Path -LiteralPath (Join-Path $ToolsDir 'msvc-env.ps1'))) {
    Write-Host "[build] Activating portable MSVC environment from $ToolsDir\msvc-env.ps1"
    & (Join-Path $ToolsDir 'msvc-env.ps1')
}

function Find-Executable([string]$Name, [string[]]$Candidates) {
    $cmd = Get-Command $Name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    foreach ($c in $Candidates) {
        $hit = Get-ChildItem -Path $c -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($hit) { return $hit.FullName }
    }
    return $null
}

$cmakeCandidates = @(
    'C:\Program Files\CMake\bin\cmake.exe',
    'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
    'D:\tools\cmake-*\bin\cmake.exe',
    'C:\tools\cmake-*\bin\cmake.exe'
)
if ($ToolsDir) { $cmakeCandidates = @((Join-Path $ToolsDir 'cmake-*\bin\cmake.exe')) + $cmakeCandidates }
$cmake = Find-Executable 'cmake' $cmakeCandidates
if (-not $cmake) { throw 'cmake.exe not found. Run scripts\bootstrap.ps1 first.' }

$ninjaCandidates = @(
    'D:\tools\ninja\ninja.exe',
    'C:\tools\ninja\ninja.exe'
)
if ($ToolsDir) { $ninjaCandidates = @((Join-Path $ToolsDir 'ninja\ninja.exe')) + $ninjaCandidates }
$ninja = Find-Executable 'ninja' $ninjaCandidates
if (-not $ninja) { throw 'ninja.exe not found. Run scripts\bootstrap.ps1 first.' }
$env:PATH = "$(Split-Path -Parent $cmake);$(Split-Path -Parent $ninja);$env:PATH"

if (-not $env:VCPKG_ROOT) {
    foreach ($cand in @((Join-Path $ToolsDir 'vcpkg'), 'C:\vcpkg', 'D:\tools\vcpkg')) {
        if ($cand -and (Test-Path -LiteralPath (Join-Path $cand 'scripts\buildsystems\vcpkg.cmake'))) {
            $env:VCPKG_ROOT = $cand
            break
        }
    }
}
if (-not $env:VCPKG_ROOT) { throw 'VCPKG_ROOT is not set and vcpkg was not found. Run scripts\bootstrap.ps1 first.' }
$ctest = Join-Path (Split-Path -Parent $cmake) 'ctest.exe'

Write-Host "[build] cmake     = $cmake"
Write-Host "[build] ninja     = $ninja"
Write-Host "[build] VCPKG_ROOT= $env:VCPKG_ROOT"
Write-Host "[build] preset    = $Preset"

if ($Clean) {
    $buildDir = Join-Path $RepoRoot "build\$Preset"
    if (Test-Path -LiteralPath $buildDir) {
        Write-Host "[build] Removing $buildDir"
        Remove-Item -LiteralPath $buildDir -Recurse -Force
    }
}

$configureArgs = @('--preset', $Preset)
if (-not $Clean) {
    # Reconfigure is always safe with CMake presets; avoid stale cache only on -Clean.
}

& $cmake @configureArgs
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)" }
if ($ConfigureOnly) { exit 0 }

& $cmake --build --preset $Preset
if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)" }

if ($Test) {
    & $ctest --preset $Preset --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "Tests failed ($LASTEXITCODE)" }
}

Write-Host '[build] OK'
