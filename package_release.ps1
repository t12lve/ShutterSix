<#
.SYNOPSIS
    Packages ShutterSix Release archives into dist/:
      - ShutterSix-<version>-Full-With-ShutterSixPLUS.zip
      - ShutterSix-<version>-Core.zip
      - ShutterSix-Companion-v<version>.exe, when the companion app is built (also inside the installer)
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

# Remove older versioned installers/archives so dist\ only keeps the latest release
Get-ChildItem -LiteralPath $dist -File -ErrorAction SilentlyContinue |
    Where-Object {
        $_.Name -like "ShutterSix-Setup-v*.exe" -or
        $_.Name -like "ShutterSix-v*-Core.zip" -or
        $_.Name -like "ShutterSix-v*-Full-With-ShutterSixPLUS.zip"
    } |
    Remove-Item -Force -ErrorAction SilentlyContinue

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

    # Offline guides & ShutterSIX MCP server
    $docsDir = Join-Path $root "docs"
    $stageDocsDir = Join-Path $StageDir "ShutterSix_Docs"
    New-Item -ItemType Directory -Path $stageDocsDir -Force | Out-Null
    foreach ($docName in @("GUIDE.html", "MCP_GUIDE_EN.md", "MCP_GUIDE_FR.md")) {
        $docSrc = Join-Path $docsDir $docName
        if (Test-Path -LiteralPath $docSrc -PathType Leaf) {
            Copy-Item -LiteralPath $docSrc -Destination (Join-Path $stageDocsDir $docName) -Force
        }
    }
    $stageDocsMediaDir = Join-Path $stageDocsDir "media"
    New-Item -ItemType Directory -Path $stageDocsMediaDir -Force | Out-Null
    foreach ($imgName in @("mcp-onecall-portrait.jpg", "mcp-studio-lights-3x.jpg", "stdln-nr-sunset-portrait-2x.jpg", "stdln-nr-split-compare.jpg")) {
        $imgSrc = Join-Path $docsDir ("media\" + $imgName)
        if (Test-Path -LiteralPath $imgSrc -PathType Leaf) {
            Copy-Item -LiteralPath $imgSrc -Destination (Join-Path $stageDocsMediaDir $imgName) -Force
        }
    }

    $mcpSrcDir = Join-Path $root "tools\shuttersix-mcp"
    if (Test-Path -LiteralPath $mcpSrcDir -PathType Container) {
        $stageMcpDir = Join-Path $StageDir "ShutterSix_MCP"
        New-Item -ItemType Directory -Path $stageMcpDir -Force | Out-Null
        Get-ChildItem -LiteralPath $mcpSrcDir -File | Where-Object { $_.Extension -in @(".py", ".txt", ".toml") } | ForEach-Object {
            Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $stageMcpDir $_.Name) -Force
        }
        $mcpCfgSrc = Join-Path $mcpSrcDir "configs"
        if (Test-Path -LiteralPath $mcpCfgSrc -PathType Container) {
            $stageMcpCfg = Join-Path $stageMcpDir "configs"
            New-Item -ItemType Directory -Path $stageMcpCfg -Force | Out-Null
            Get-ChildItem -LiteralPath $mcpCfgSrc -File | ForEach-Object {
                Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $stageMcpCfg $_.Name) -Force
            }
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

# Optional Inno Setup 6 classic Windows wizard (.exe)
$isccCandidates = @(
    "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
    "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
)
$isccPath = $isccCandidates | Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Leaf) } | Select-Object -First 1
if (-not $isccPath) {
    $cmd = Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if ($cmd) { $isccPath = $cmd.Source }
}

# Companion app, when it is built (cargo build --release --locked in companion\)
$companionBuilt = Join-Path $root "companion\target\release\shuttersix-companion.exe"
$companionExe = $null
$isccDefines = @()
if (Test-Path -LiteralPath $companionBuilt -PathType Leaf) {
    if ((Get-Content -LiteralPath (Join-Path $root "companion\Cargo.toml") -Raw) -notmatch '(?m)^version\s*=\s*"([^"]+)"') {
        throw "No version found in companion\Cargo.toml"
    }
    $companionExe = Join-Path $dist ("ShutterSix-Companion-v" + $Matches[1] + ".exe")
    Get-ChildItem -LiteralPath $dist -File -Filter "ShutterSix-Companion-v*.exe" | Remove-Item -Force
    Copy-Item -LiteralPath $companionBuilt -Destination $companionExe -Force
    $isccDefines += "/DCompanionExe=$companionBuilt"
} else {
    Write-Warning "Companion app not built: the installer will not contain it ($companionBuilt)."
}

$setupExe = $null
$issScript = Join-Path $root "installer\ShutterSix.iss"
if ($isccPath -and (Test-Path -LiteralPath $issScript -PathType Leaf)) {
    $plainVer = $Version.TrimStart("v")
    Write-Host "Building classic installer via $isccPath (v$plainVer)..."
    & $isccPath "/DAppVersion=$plainVer" @isccDefines $issScript
    if ($LASTEXITCODE -ne 0) {
        throw "ISCC.exe failed with exit code $LASTEXITCODE"
    }
    $candidateExe = Join-Path $dist "ShutterSix-Setup-v$plainVer.exe"
    if (Test-Path -LiteralPath $candidateExe -PathType Leaf) {
        $setupExe = $candidateExe
    }
} else {
    Write-Host "Note: Inno Setup 6 (ISCC.exe) not found; skipped .exe installer build."
}

$sumsTargets = @($fullZip, $coreZip)
if ($setupExe) { $sumsTargets += $setupExe }
if ($companionExe) { $sumsTargets += $companionExe }
$sumsTargets += $licenseFile

$sumsPath = Join-Path $dist "SHA256SUMS.txt"
$sumsTargets | ForEach-Object {
    "{0}  {1}" -f (Get-FileHash -LiteralPath $_ -Algorithm SHA256).Hash.ToLower(), (Split-Path $_ -Leaf)
} | Set-Content -Encoding ascii -LiteralPath $sumsPath

Write-Host "Created $fullZip"
Write-Host "Created $coreZip"
if ($setupExe) { Write-Host "Created $setupExe" }
if ($companionExe) { Write-Host "Created $companionExe" }
Get-Content -LiteralPath $sumsPath | ForEach-Object { Write-Host $_ }
