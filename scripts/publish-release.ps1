#requires -Version 5.1
<#
.SYNOPSIS
    Build the Windows package, generate update.json and publish a GitHub Release.

.DESCRIPTION
    Requires the GitHub CLI (gh) to be installed and authenticated (`gh auth login`).
    The working tree must be clean and the current branch must already be pushed,
    unless -SkipGitChecks is passed.

    The release is created as a draft with both assets (zip + update.json) and
    only then published, so the in-app "latest release" manifest URL never points
    at a release that is missing its manifest or package.
#>
[CmdletBinding()]
param(
    [string]$Preset = 'windows-x64-release',
    [string]$AssetSource = 'D:\project\hail-hydra',
    [string]$Notes = '',
    [switch]$SkipGitChecks,
    [switch]$SkipBuild,
    [switch]$SkipSync
)

$ErrorActionPreference = 'Stop'
$RepoRoot = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $RepoRoot
$Dist = Join-Path $RepoRoot 'dist'
$ZipPath = Join-Path $Dist 'hail-hydra-cpp-windows-x64.zip'
$ManifestPath = Join-Path $Dist 'update.json'

function Write-Step([string]$Message) {
    Write-Host "[publish] $Message"
}

function Get-AppVersion {
    $text = Get-Content -LiteralPath (Join-Path $RepoRoot 'cmake\Version.cmake') -Raw
    $major = [regex]::Match($text, 'set\(HAIL_HYDRA_VERSION_MAJOR\s+(\d+)\)').Groups[1].Value
    $minor = [regex]::Match($text, 'set\(HAIL_HYDRA_VERSION_MINOR\s+(\d+)\)').Groups[1].Value
    $patch = [regex]::Match($text, 'set\(HAIL_HYDRA_VERSION_PATCH\s+(\d+)\)').Groups[1].Value
    if (-not $major -or -not $minor -or -not $patch) {
        throw 'Cannot read HAIL_HYDRA_VERSION_* from cmake\Version.cmake'
    }
    return "$major.$minor.$patch"
}

$version = Get-AppVersion
$tag = "v$version"
if (-not $Notes) {
    $Notes = "Hail Hydra C++ $version Windows x64 release.`n`nIncludes in-app updates from GitHub Releases."
}

foreach ($tool in @('git', 'gh')) {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        throw "$tool was not found in PATH."
    }
}
& gh auth status *> $null
if ($LASTEXITCODE -ne 0) {
    throw 'gh is not authenticated. Run: gh auth login'
}

$head = ''
if (-not $SkipGitChecks) {
    Write-Step 'Checking git state...'
    $dirty = & git status --porcelain
    if ($dirty) {
        throw 'Working tree is not clean. Commit and push changes first (or use -SkipGitChecks).'
    }
    $branch = (& git rev-parse --abbrev-ref HEAD).Trim()
    if ($LASTEXITCODE -ne 0 -or -not $branch -or $branch -eq 'HEAD') {
        throw 'Cannot determine the current git branch.'
    }
    & git fetch origin
    if ($LASTEXITCODE -ne 0) { throw 'git fetch origin failed.' }
    $head = (& git rev-parse HEAD).Trim()
    $remoteHead = (& git rev-parse "origin/$branch" 2>$null).Trim()
    if ($LASTEXITCODE -ne 0 -or $remoteHead -ne $head) {
        throw "Branch '$branch' has commits that are not pushed to origin. Push first."
    }
    $remoteTag = & git ls-remote --tags origin "refs/tags/$tag"
    if ($remoteTag) {
        throw "Tag $tag already exists on origin. Bump the version in cmake\Version.cmake."
    }
    $localTag = & git rev-parse -q --verify "refs/tags/$tag" 2>$null
    if ($LASTEXITCODE -eq 0 -and $localTag) {
        throw "Local tag $tag already exists. Bump the version in cmake\Version.cmake."
    }
} else {
    $head = (& git rev-parse HEAD).Trim()
}

$repo = (& gh repo view --json nameWithOwner -q .nameWithOwner).Trim()
if ($LASTEXITCODE -ne 0 -or -not $repo) { throw 'Cannot determine GitHub repository (gh repo view).' }

$prevEap = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
& gh release view $tag --repo $repo *> $null
$releaseExists = ($LASTEXITCODE -eq 0)
$ErrorActionPreference = $prevEap
if ($releaseExists) {
    throw "Release $tag already exists in $repo."
}

$packageArgs = @{
    Preset      = $Preset
    AssetSource = $AssetSource
    Notes       = $Notes
}
if ($SkipBuild) { $packageArgs.SkipBuild = $true }
if ($SkipSync) { $packageArgs.SkipSync = $true }
Write-Step "Packaging $version..."
& (Join-Path $PSScriptRoot 'package.ps1') @packageArgs
if ($LASTEXITCODE -ne 0) { throw "package.ps1 failed ($LASTEXITCODE)" }
foreach ($f in @($ZipPath, $ManifestPath)) {
    if (-not (Test-Path -LiteralPath $f)) { throw "Missing package output: $f" }
}
$manifest = Get-Content -LiteralPath $ManifestPath -Raw | ConvertFrom-Json
if ($manifest.version -ne $version -or $manifest.tag -ne $tag) {
    throw 'Generated update.json does not match the current version.'
}

if (-not $head) { $head = (& git rev-parse HEAD).Trim() }
Write-Step "Creating draft release $tag at $head..."
& gh release create $tag $ZipPath $ManifestPath --repo $repo --draft --target $head --title $version --notes $Notes
if ($LASTEXITCODE -ne 0) {
    throw "Failed to create draft release $tag. Nothing was published."
}

Write-Step 'Publishing release...'
& gh release edit $tag --repo $repo --draft=false
if ($LASTEXITCODE -ne 0) {
    throw "Release $tag is still a draft (publishing failed). Publish it manually on GitHub."
}
$url = (& gh release view $tag --repo $repo --json url -q .url).Trim()
Write-Step "Published $tag -> $url"
