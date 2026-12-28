#requires -Version 5.1
<#
.SYNOPSIS
    Prepares the Windows x64 build toolchain for hail-hydra-cpp (idempotent).

.DESCRIPTION
    Elevated shell (Administrator):
      * Visual Studio Build Tools 2022 (workload VCTools + recommended, incl. Windows 11 SDK)
      * CMake + Ninja (portable, pinned) if not already on PATH
      * Git check
      * vcpkg cloned to C:\vcpkg and bootstrapped, VCPKG_ROOT persisted (Machine)

    Non-elevated shell (standard user):
      * Portable user-mode toolchain under -ToolsDir (default D:\tools):
          - msvc-kit -> MSVC v143 (14.44) + Windows SDK 10.0.26100.0 in <ToolsDir>\msvc
          - CMake + Ninja portable zips
          - vcpkg cloned to <ToolsDir>\vcpkg, VCPKG_ROOT persisted (User)
        This avoids requiring Administrator rights while still using MSVC v143.

    Requires internet. Safe to run repeatedly.
#>
[CmdletBinding()]
param(
    [string]$ToolsDir = '',
    [string]$VcpkgDir = '',
    [switch]$SkipMsvc,
    [switch]$SkipVcpkg
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$CmakeVersion = '4.5.2'
$NinjaVersion = '1.13.2'
$MsvcKitVersion = '0.2.23'

function Write-Step([string]$Message) {
    $stamp = Get-Date -Format 'HH:mm:ss'
    Write-Host "[bootstrap $stamp] $Message"
}

function Test-IsAdmin {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Ensure-Directory([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Container)) {
        New-Item -ItemType Directory -Force -Path $Path | Out-Null
    }
}

function Get-RemoteFile([string]$Url, [string]$OutFile, [long]$MinBytes = 100000) {
    if ((Test-Path -LiteralPath $OutFile) -and ((Get-Item -LiteralPath $OutFile).Length -ge $MinBytes)) {
        return
    }
    Ensure-Directory (Split-Path -Parent $OutFile)
    $tmp = "$OutFile.part"
    if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Force }
    Write-Step "Downloading $Url"
    $curl = Get-Command curl.exe -ErrorAction SilentlyContinue
    if ($curl) {
        & $curl.Source -L --fail --retry 3 --retry-delay 2 -s -o $tmp $Url
        if ($LASTEXITCODE -ne 0) { throw "curl failed ($LASTEXITCODE) for $Url" }
    } else {
        Invoke-WebRequest -Uri $Url -OutFile $tmp -UseBasicParsing
    }
    Move-Item -LiteralPath $tmp -Destination $OutFile -Force
    $size = (Get-Item -LiteralPath $OutFile).Length
    if ($size -lt $MinBytes) { throw "Downloaded file too small ($size bytes): $Url" }
    Write-Step ("Downloaded {0} ({1:N0} bytes)" -f (Split-Path -Leaf $OutFile), $size)
}

function Expand-ZipFile([string]$ZipPath, [string]$Destination) {
    Ensure-Directory $Destination
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [System.IO.Compression.ZipFile]::ExtractToDirectory($ZipPath, $Destination)
}

function Add-PathEntry([string]$Dir, [string]$Scope) {
    if (-not (Test-Path -LiteralPath $Dir)) { return }
    $current = [Environment]::GetEnvironmentVariable('Path', $Scope)
    if ($null -eq $current) { $current = '' }
    $parts = $current -split ';' | Where-Object { $_ -ne '' }
    $already = $false
    foreach ($p in $parts) {
        if ($p.TrimEnd('\').ToLowerInvariant() -eq $Dir.TrimEnd('\').ToLowerInvariant()) { $already = $true }
    }
    if (-not $already) {
        $newValue = (($parts + $Dir) -join ';')
        [Environment]::SetEnvironmentVariable('Path', $newValue, $Scope)
        Write-Step "Added to $Scope PATH: $Dir"
    }
}

function Ensure-PortableCmakeNinja([string]$Root, [string]$Scope) {
    $cmakeDir = Join-Path $Root "cmake-$CmakeVersion-windows-x86_64"
    $cmakeExe = Join-Path $cmakeDir 'bin\cmake.exe'
    if (-not (Test-Path -LiteralPath $cmakeExe)) {
        $zip = Join-Path $Root 'downloads\cmake.zip'
        Get-RemoteFile "https://github.com/Kitware/CMake/releases/download/v$CmakeVersion/cmake-$CmakeVersion-windows-x86_64.zip" $zip
        Write-Step "Extracting CMake to $Root"
        Expand-ZipFile $zip $Root
    } else {
        Write-Step "CMake already present: $cmakeDir"
    }
    Add-PathEntry (Join-Path $cmakeDir 'bin') $Scope

    $ninjaDir = Join-Path $Root 'ninja'
    $ninjaExe = Join-Path $ninjaDir 'ninja.exe'
    if (-not (Test-Path -LiteralPath $ninjaExe)) {
        $zip = Join-Path $Root 'downloads\ninja.zip'
        Get-RemoteFile "https://github.com/ninja-build/ninja/releases/download/v$NinjaVersion/ninja-win.zip" $zip
        Write-Step "Extracting Ninja to $ninjaDir"
        Expand-ZipFile $zip $ninjaDir
    } else {
        Write-Step "Ninja already present: $ninjaDir"
    }
    Add-PathEntry $ninjaDir $Scope
    return @{ Cmake = $cmakeExe; Ninja = $ninjaExe }
}

function Ensure-Vcpkg([string]$Dir, [string]$Scope) {
    $vcpkgExe = Join-Path $Dir 'vcpkg.exe'
    $toolchain = Join-Path $Dir 'scripts\buildsystems\vcpkg.cmake'
    if (-not (Test-Path -LiteralPath $toolchain)) {
        $git = Get-Command git -ErrorAction SilentlyContinue
        if (-not $git) { throw 'git.exe not found; install Git for Windows first.' }
        if (Test-Path -LiteralPath (Join-Path $Dir '.git')) {
            Write-Step "vcpkg repo exists but toolchain missing; running bootstrap"
        } else {
            if (Test-Path -LiteralPath $Dir) {
                Write-Step "vcpkg directory exists without repo: $Dir"
            } else {
                Ensure-Directory (Split-Path -Parent $Dir)
            }
            Write-Step "Cloning vcpkg into $Dir"
            & $git.Source clone --depth 1 https://github.com/microsoft/vcpkg.git $Dir
            if ($LASTEXITCODE -ne 0) { throw "git clone vcpkg failed ($LASTEXITCODE)" }
        }
    } else {
        Write-Step "vcpkg already present: $Dir"
    }
    if (-not (Test-Path -LiteralPath $vcpkgExe)) {
        $bootstrap = Join-Path $Dir 'bootstrap-vcpkg.bat'
        Write-Step "Bootstrapping vcpkg"
        Push-Location $Dir
        try {
            & cmd.exe /c "`"$bootstrap`" -disableMetrics"
            if ($LASTEXITCODE -ne 0) { throw "vcpkg bootstrap failed ($LASTEXITCODE)" }
        } finally {
            Pop-Location
        }
    }
    if (-not (Test-Path -LiteralPath $toolchain)) {
        throw "vcpkg toolchain not found after bootstrap: $toolchain"
    }
    [Environment]::SetEnvironmentVariable('VCPKG_ROOT', $Dir, $Scope)
    $env:VCPKG_ROOT = $Dir
    Write-Step "VCPKG_ROOT=$Dir ($Scope)"
}

function Ensure-Git([string]$Scope) {
    $git = Get-Command git -ErrorAction SilentlyContinue
    if ($git) {
        Write-Step "Git already present: $($git.Source)"
        return
    }
    $winget = Get-Command winget -ErrorAction SilentlyContinue
    if ($winget) {
        Write-Step "Installing Git via winget"
        & $winget.Source install --id Git.Git -e --source winget --silent --accept-package-agreements --accept-source-agreements
        if ($LASTEXITCODE -ne 0) { throw "winget Git install failed ($LASTEXITCODE)" }
        return
    }
    throw 'git.exe not found and winget unavailable; install Git for Windows manually.'
}

function Write-PortableVcvarsShim([string]$MsvcRoot) {
    # vcpkg's Visual Studio detection needs VC\Auxiliary\Build\vcvarsall.bat +
    # vcvars64.bat and finds the toolset through VC\Tools\MSVC\<version>.
    # msvc-kit extracts a layout without those wrapper scripts, so create
    # minimal ones that export the same environment as msvc-env.ps1.
    $vcRoot = Join-Path $MsvcRoot 'VC'
    $toolsRoot = Join-Path $vcRoot 'Tools\MSVC'
    $verDir = Get-ChildItem -LiteralPath $toolsRoot -Directory -ErrorAction SilentlyContinue |
        Sort-Object Name -Descending | Select-Object -First 1
    if (-not $verDir) { throw "No MSVC toolset directory under $toolsRoot" }
    $ver = $verDir.Name
    $sdkRoot = Join-Path $MsvcRoot 'Windows Kits\10'
    $sdkVerDir = Get-ChildItem -LiteralPath (Join-Path $sdkRoot 'Include') -Directory -ErrorAction SilentlyContinue |
        Sort-Object Name -Descending | Select-Object -First 1
    if (-not $sdkVerDir) { throw "No Windows SDK include directory under $sdkRoot\Include" }
    $sdkVer = $sdkVerDir.Name

    $msvcInc = Join-Path $MsvcRoot "VC\Tools\MSVC\$ver\include"
    $msvcLib = Join-Path $MsvcRoot "VC\Tools\MSVC\$ver\lib\x64"
    $msvcBin = Join-Path $MsvcRoot "VC\Tools\MSVC\$ver\bin\Hostx64\x64"
    $sdkInc = Join-Path $sdkRoot "Include\$sdkVer"
    $sdkLib = Join-Path $sdkRoot "Lib\$sdkVer"
    $sdkBin = Join-Path $sdkRoot "bin\$sdkVer\x64"

    $batDir = Join-Path $vcRoot 'Auxiliary\Build'
    Ensure-Directory $batDir
    $bat = @"
@echo off
set "VCINSTALLDIR=$MsvcRoot\VC\"
set "VCToolsInstallDir=$MsvcRoot\VC\Tools\MSVC\$ver\"
set "VCToolsVersion=$ver"
set "WindowsSdkDir=$sdkRoot\"
set "WindowsSDKVersion=$sdkVer\"
set "UniversalCRTSdkDir=$sdkRoot\"
set "UCRTVersion=$sdkVer"
set "WindowsSDKLibVersion=$sdkVer\"
set "VSCMD_ARG_TGT_ARCH=x64"
set "VSCMD_ARG_HOST_ARCH=x64"
set "Platform=x64"
set "INCLUDE=$msvcInc;$sdkInc\ucrt;$sdkInc\shared;$sdkInc\um;$sdkInc\winrt;$sdkInc\cppwinrt;%INCLUDE%"
set "LIB=$msvcLib;$sdkLib\ucrt\x64;$sdkLib\um\x64;%LIB%"
set "LIBPATH=$msvcLib;$sdkLib\ucrt\x64;$sdkLib\um\x64;%LIBPATH%"
set "PATH=$msvcBin;$sdkBin;%PATH%"
"@
    Set-Content -LiteralPath (Join-Path $batDir 'vcvarsall.bat') -Value $bat -Encoding ASCII
    Set-Content -LiteralPath (Join-Path $batDir 'Microsoft.VCToolsVersion.default.txt') -Value $ver -Encoding ASCII
    $v64 = "@echo off`r`ncall `"%~dp0vcvarsall.bat`" amd64 %*`r`n"
    Set-Content -LiteralPath (Join-Path $batDir 'vcvars64.bat') -Value $v64 -Encoding ASCII
    Set-Content -LiteralPath (Join-Path $batDir 'vcvarsamd64.bat') -Value $v64 -Encoding ASCII
    Write-Step "Wrote vcpkg-compatible vcvars shim (MSVC $ver, SDK $sdkVer)"
}

function Find-VsBuildTools {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        $inst = & $vswhere -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
        if ($inst) { return ($inst | Select-Object -First 1) }
    }
    return $null
}

function Ensure-VsBuildTools([string]$Root) {
    $existing = Find-VsBuildTools
    if ($existing) {
        Write-Step "Visual Studio Build Tools already present: $existing"
        return
    }
    $installer = Join-Path $Root 'downloads\vs_buildtools.exe'
    Get-RemoteFile 'https://aka.ms/vs/17/release/vs_buildtools.exe' $installer -MinBytes 1000000
    Write-Step 'Installing Visual Studio Build Tools 2022 (VCTools workload). This takes 15-40 minutes...'
    $installerArgs = @(
        '--quiet', '--wait', '--norestart', '--nocache',
        '--add', 'Microsoft.VisualStudio.Workload.VCTools',
        '--includeRecommended'
    )
    $p = Start-Process -FilePath $installer -ArgumentList $installerArgs -Wait -PassThru
    $code = $p.ExitCode
    if (@(0, 3010, 1641) -notcontains $code) {
        throw "VS Build Tools installer exited with code $code"
    }
    $existing = Find-VsBuildTools
    if (-not $existing) { throw 'VS Build Tools install finished but vswhere cannot find VCTools.' }
    Write-Step "Visual Studio Build Tools installed: $existing"
}

# ---------------------------------------------------------------------------
$RepoRoot = Split-Path -Parent $PSScriptRoot
$isAdmin = Test-IsAdmin
Write-Step "Repo: $RepoRoot"
Write-Step "Elevated: $isAdmin"

if ($isAdmin) {
    if (-not $ToolsDir) { $ToolsDir = 'C:\tools' }
    if (-not $VcpkgDir) { $VcpkgDir = 'C:\vcpkg' }
    Ensure-Directory $ToolsDir
    Ensure-Directory (Join-Path $ToolsDir 'downloads')

    Ensure-Git 'Machine'
    if (-not $SkipMsvc) { Ensure-VsBuildTools $ToolsDir }
    Ensure-PortableCmakeNinja $ToolsDir 'Machine' | Out-Null
    if (-not $SkipVcpkg) { Ensure-Vcpkg $VcpkgDir 'Machine' }

    # Refresh PATH of the current process from Machine+User.
    $machinePath = [Environment]::GetEnvironmentVariable('Path', 'Machine')
    $userPath = [Environment]::GetEnvironmentVariable('Path', 'User')
    $env:Path = "$machinePath;$userPath"
    $env:VCPKG_ROOT = $VcpkgDir
    Write-Step 'Elevated bootstrap complete. Open a new shell, then run scripts\build.ps1 -Test'
    exit 0
}

# --- Non-elevated: portable user-mode MSVC toolchain -----------------------
if (-not $ToolsDir) { $ToolsDir = 'D:\tools' }
if (-not $VcpkgDir) { $VcpkgDir = Join-Path $ToolsDir 'vcpkg' }
$downloads = Join-Path $ToolsDir 'downloads'
$binDir = Join-Path $ToolsDir 'bin'
Ensure-Directory $ToolsDir
Ensure-Directory $downloads
Ensure-Directory $binDir

Ensure-Git 'User'

if (-not $SkipMsvc) {
    $msvcKit = Join-Path $binDir 'msvc-kit.exe'
    Get-RemoteFile "https://github.com/loonghao/msvc-kit/releases/download/v$MsvcKitVersion/msvc-kit-x86_64-windows.exe" $msvcKit -MinBytes 1000000
    $msvcRoot = Join-Path $ToolsDir 'msvc'
    $vcDir = Join-Path $msvcRoot 'VC\Tools\MSVC'
    $sdkInc = Join-Path $msvcRoot 'Windows Kits\10\Include'
    if ((Test-Path -LiteralPath $vcDir) -and (Test-Path -LiteralPath $sdkInc)) {
        Write-Step "Portable MSVC + Windows SDK already present: $msvcRoot"
    } else {
        Write-Step "Downloading MSVC v143 + Windows SDK 10.0.26100 via msvc-kit into $msvcRoot (takes 10-30 minutes)..."
        & $msvcKit download --vs-channel 2022 --target $msvcRoot --arch x64 --parallel-downloads 4
        if ($LASTEXITCODE -ne 0) { throw "msvc-kit download failed ($LASTEXITCODE)" }
    }
    if (-not ((Test-Path -LiteralPath $vcDir) -and (Test-Path -LiteralPath $sdkInc))) {
        throw "Portable MSVC install incomplete under $msvcRoot (expected VC\Tools\MSVC and Windows Kits\10\Include)."
    }
    Write-PortableVcvarsShim $msvcRoot
    $envScript = Join-Path $ToolsDir 'msvc-env.ps1'
    $lines = @(& $msvcKit setup --script --shell powershell --dir $msvcRoot)
    if ($LASTEXITCODE -ne 0) { throw "msvc-kit setup failed ($LASTEXITCODE)" }
    $lines += ''
    $lines += '# vcpkg Visual Studio detection for the portable layout'
    $lines += "`$env:VCPKG_VISUAL_STUDIO_PATH = '$msvcRoot'"
    $lines += "`$env:vs170comntools = '$msvcRoot\Common7\Tools\'"
    $lines | Set-Content -LiteralPath $envScript -Encoding ASCII
    Write-Step "Wrote MSVC environment script: $envScript"
}

$paths = Ensure-PortableCmakeNinja $ToolsDir 'User'
if (-not $SkipVcpkg) { Ensure-Vcpkg $VcpkgDir 'User' }

# Update current process PATH for verification.
$env:Path = "$($paths.Cmake | Split-Path -Parent);$($paths.Ninja | Split-Path -Parent);$env:Path"
if (Test-Path -LiteralPath (Join-Path $ToolsDir 'msvc-env.ps1')) {
    & (Join-Path $ToolsDir 'msvc-env.ps1')
}

Write-Step 'Portable bootstrap complete.'
Write-Step "VCPKG_ROOT=$VcpkgDir"
Write-Step 'Next: powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Test'
