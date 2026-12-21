<#
.SYNOPSIS
    Packages ShutterSix Release archives into dist/:
      - ShutterSix-<version>-Full-With-ShutterSixPLUS.zip
      - ShutterSix-<version>-Core.zip
      - SHA256SUMS.txt
#>
param(
    [string]$Version = ""
)

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot

if (-not $Version) {
    $versionHeader = Join-Path $root "build\gen\version.h"
    if (-not (Test-Path -LiteralPath $versionHeader -PathType Leaf)) {
        throw "No version header found at $versionHeader (configure the build first or pass -Version)."
    }
    $headerText = Get-Content -LiteralPath $versionHeader -Raw
    if ($headerText -match 'SHUTTERSIX_VERSION_STRING\s+"([^"]+)"') {
        $Version = "v" + $Matches[1]
    } elseif ($headerText -match 'VICECAM_VERSION_STRING\s+"([^"]+)"') {
        $Version = "v" + $Matches[1]
    } else {
        throw "No version string found in $versionHeader"
    }
}

$coreBinary = Join-Path $root "build\Release\ShutterSix.asi"
$pipeBinary = Join-Path $root "build\Release\ShutterSix_Pipe.addon64"
$shaderFile = Join-Path $root "shaders\ShutterSix_Optics.fx"
$starterDir = Join-Path $root "assets\luts\starter"
$plusDir = Join-Path $root "assets\luts\ShutterSixPLUS"
$installer = Join-Path $root "install_shuttersix.ps1"
$licenseFile = Join-Path $root "LICENSE"
$noticesFile = Join-Path $root "THIRD_PARTY_NOTICES.md"

$required = @($coreBinary, $shaderFile, $installer, $licenseFile, $noticesFile)
foreach ($req in $required) {
    if (-not (Test-Path -LiteralPath $req -PathType Leaf)) {
        throw "Missing required file: $req"
    }
}
if (-not (Test-Path -LiteralPath $starterDir -PathType Container)) {
    throw "Missing required starter LUT directory: $starterDir"
}
if (-not (Test-Path -LiteralPath $plusDir -PathType Container)) {
    throw "Missing required ShutterSixPLUS LUT directory: $plusDir"
}

$dist = Join-Path $root "dist"
New-Item -ItemType Directory -Path $dist -Force | Out-Null

function Copy-StageTree {
    param(
        [string]$StageDir,
        [switch]$IncludeShutterSixPlus
    )
    if (Test-Path -LiteralPath $StageDir) {
        Remove-Item -LiteralPath $StageDir -Recurse -Force
    }
    New-Item -ItemType Directory -Path $StageDir -Force | Out-Null

    # Core files
    Copy-Item -LiteralPath $coreBinary -Destination (Join-Path $StageDir "ShutterSix.asi") -Force
    if (Test-Path -LiteralPath $pipeBinary -PathType Leaf) {
        Copy-Item -LiteralPath $pipeBinary -Destination (Join-Path $StageDir "ShutterSix_Pipe.addon64") -Force
    }
    Copy-Item -LiteralPath $installer -Destination (Join-Path $StageDir "install_shuttersix.ps1") -Force
    Copy-Item -LiteralPath $licenseFile -Destination (Join-Path $StageDir "LICENSE") -Force
    Copy-Item -LiteralPath $noticesFile -Destination (Join-Path $StageDir "THIRD_PARTY_NOTICES.md") -Force

    # Shader
    $stageShaderDir = Join-Path $StageDir "shaders"
    New-Item -ItemType Directory -Path $stageShaderDir -Force | Out-Null
    Copy-Item -LiteralPath $shaderFile -Destination (Join-Path $stageShaderDir "ShutterSix_Optics.fx") -Force

    # Starter LUTs (5 calibrated .cube files)
    $stageStarterDir = Join-Path $StageDir "assets\luts\starter"
    New-Item -ItemType Directory -Path $stageStarterDir -Force | Out-Null
    Get-ChildItem -LiteralPath $starterDir -Filter "*.cube" -File | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $stageStarterDir $_.Name) -Force
    }

    # Optional ShutterSixPLUS pack (40 curated .cube files + manifest.json)
    if ($IncludeShutterSixPlus) {
        $stagePlusDir = Join-Path $StageDir "assets\luts\ShutterSixPLUS"
        New-Item -ItemType Directory -Path $stagePlusDir -Force | Out-Null
        Get-ChildItem -LiteralPath $plusDir -File | ForEach-Object {
            Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $stagePlusDir $_.Name) -Force
        }
    }
}

$stageRoot = Join-Path $dist "_stage"
$stageCore = Join-Path $stageRoot "core"
$stageFull = Join-Path $stageRoot "full"

$coreZip = Join-Path $dist "ShutterSix-$Version-Core.zip"
$fullZip = Join-Path $dist "ShutterSix-$Version-Full-With-ShutterSixPLUS.zip"

try {
    Copy-StageTree -StageDir $stageCore
    if (Test-Path -LiteralPath $coreZip) { Remove-Item -LiteralPath $coreZip -Force }
    Compress-Archive -Path (Join-Path $stageCore "*") -DestinationPath $coreZip -Force

    Copy-StageTree -StageDir $stageFull -IncludeShutterSixPlus
    if (Test-Path -LiteralPath $fullZip) { Remove-Item -LiteralPath $fullZip -Force }
    Compress-Archive -Path (Join-Path $stageFull "*") -DestinationPath $fullZip -Force
} finally {
    if (Test-Path -LiteralPath $stageRoot) {
        Remove-Item -LiteralPath $stageRoot -Recurse -Force
    }
}

$sumsPath = Join-Path $dist "SHA256SUMS.txt"
@($fullZip, $coreZip, $licenseFile) | ForEach-Object {
    "{0}  {1}" -f (Get-FileHash -LiteralPath $_ -Algorithm SHA256).Hash.ToLower(), (Split-Path $_ -Leaf)
} | Set-Content -Encoding ascii -LiteralPath $sumsPath

Write-Host "Created $fullZip"
Write-Host "Created $coreZip"
Get-Content -LiteralPath $sumsPath | ForEach-Object { Write-Host $_ }
