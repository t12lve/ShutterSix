<#
.SYNOPSIS
    Installs or uninstalls ShutterSix (and optional ShutterSixPLUS LUT pack).

.DESCRIPTION
    Zero-telemetry, offline installer for ShutterSix (PowerShell 5.1+).
    Supports interactive prompts and non-interactive switches.

    Installs:
      - ShutterSix.asi          -> <GameDir>\mods\ (VODKA) or <GameDir>\plugins\ (VISE)
      - ShutterSix_Pipe.addon64 -> <GameDir>\ (when ReShade detected or requested)
      - ShutterSix_Optics.fx    -> <GameDir>\reshade-shaders\Shaders\
      - Starter LUTs (5 .cube)  -> %LOCALAPPDATA%\ShutterSix\luts\starter\
      - ShutterSixPLUS (40)     -> %LOCALAPPDATA%\ShutterSix\luts\ShutterSixPLUS\ (default ON)
#>
[CmdletBinding()]
param(
    [string]$GameDir = "",
    [ValidateSet("Auto", "VODKA", "VISE")]
    [string]$Mode = "Auto",
    [switch]$SkipShutterSixPlus,
    [switch]$SkipReShadePipe,
    [switch]$Uninstall,
    [switch]$DryRun
)

$ErrorActionPreference = "Stop"

$scriptRoot = $PSScriptRoot
$localAppData = $env:LOCALAPPDATA
if (-not $localAppData) {
    throw "LOCALAPPDATA environment variable is not set."
}
$lutBaseDir = Join-Path $localAppData "ShutterSix\luts"
$starterDst = Join-Path $lutBaseDir "starter"
$plusDst = Join-Path $lutBaseDir "ShutterSixPLUS"

function Write-Row {
    param(
        [string]$Component,
        [string]$Action,
        [string]$Target
    )
    Write-Host ("{0,-24}  {1,-11}  {2}" -f $Component, $Action, $Target)
}

function Resolve-SourceFile {
    param([string[]]$Candidates)
    foreach ($c in $Candidates) {
        if ($c -and (Test-Path -LiteralPath $c -PathType Leaf)) {
            return (Resolve-Path -LiteralPath $c).Path
        }
    }
    return $null
}

function Resolve-SourceDir {
    param([string[]]$Candidates)
    foreach ($c in $Candidates) {
        if ($c -and (Test-Path -LiteralPath $c -PathType Container)) {
            return (Resolve-Path -LiteralPath $c).Path
        }
    }
    return $null
}

function Test-ReShadePresent {
    param([string]$Dir)
    if (-not $Dir -or -not (Test-Path -LiteralPath $Dir -PathType Container)) {
        return $false
    }
    $markers = @(
        (Join-Path $Dir "ReShade.ini"),
        (Join-Path $Dir "ReShade64.dll"),
        (Join-Path $Dir "dxgi.dll"),
        (Join-Path $Dir "reshade-shaders")
    )
    foreach ($m in $markers) {
        if (Test-Path -LiteralPath $m) {
            return $true
        }
    }
    return $false
}

function Detect-InstallMode {
    param(
        [string]$Dir,
        [string]$RequestedMode
    )
    if ($RequestedMode -ne "Auto") {
        return $RequestedMode
    }
    if ($Dir -and (Test-Path -LiteralPath $Dir -PathType Container)) {
        if ((Test-Path -LiteralPath (Join-Path $Dir "plugins")) -or
            (Test-Path -LiteralPath (Join-Path $Dir "vise_core.dll"))) {
            return "VISE"
        }
        if (Test-Path -LiteralPath (Join-Path $Dir "mods")) {
            return "VODKA"
        }
    }
    return "VODKA"
}

function Copy-FileSafe {
    param(
        [string]$Source,
        [string]$Destination,
        [switch]$IsDryRun
    )
    $parent = Split-Path -Parent $Destination
    if ($IsDryRun) {
        return
    }
    if (-not (Test-Path -LiteralPath $parent)) {
        New-Item -ItemType Directory -Path $parent -Force | Out-Null
    }
    Copy-Item -LiteralPath $Source -Destination $Destination -Force
}

function Remove-PathSafe {
    param(
        [string]$Path,
        [switch]$IsDryRun,
        [switch]$Recurse
    )
    if (-not (Test-Path -LiteralPath $Path)) {
        return $false
    }
    if (-not $IsDryRun) {
        if ($Recurse) {
            Remove-Item -LiteralPath $Path -Recurse -Force
        } else {
            Remove-Item -LiteralPath $Path -Force
        }
    }
    return $true
}

$isInteractive = [Environment]::UserInteractive -and -not $env:CI -and ($Host.Name -eq "ConsoleHost")

# Resolve GameDir if not provided
if (-not $GameDir) {
    if ($DryRun) {
        $GameDir = "C:\Games\GTA_VI"
    } elseif ($isInteractive) {
        $inputDir = Read-Host "Game directory path (contains game executable)"
        if (-not $inputDir) {
            throw "Game directory is required."
        }
        $GameDir = $inputDir.Trim().Trim('"')
    } else {
        throw "Specify -GameDir when running non-interactively."
    }
}

$GameDir = $GameDir.Trim().Trim('"')
if (-not $DryRun -and -not (Test-Path -LiteralPath $GameDir -PathType Container)) {
    throw "Game directory not found: $GameDir"
}

$resolvedMode = Detect-InstallMode -Dir $GameDir -RequestedMode $Mode
$asiSubDir = if ($resolvedMode -eq "VISE") { "plugins" } else { "mods" }
$asiDst = Join-Path (Join-Path $GameDir $asiSubDir) "ShutterSix.asi"
$pipeDst = Join-Path $GameDir "ShutterSix_Pipe.addon64"
$shaderDst = Join-Path (Join-Path $GameDir "reshade-shaders\Shaders") "ShutterSix_Optics.fx"

Write-Host ""
Write-Host "SHUTTERSIX INSTALLER"
Write-Host ("-" * 78)
Write-Host ("Mode       : {0} ({1}\)" -f $resolvedMode, $asiSubDir)
Write-Host ("Game Dir   : {0}" -f $GameDir)
Write-Host ("LUT Base   : {0}" -f $lutBaseDir)
if ($DryRun) {
    Write-Host "Dry Run    : YES (no files will be modified)"
}
Write-Host ("-" * 78)
Write-Row -Component "COMPONENT" -Action "ACTION" -Target "DESTINATION"
Write-Host ("-" * 78)

if ($Uninstall) {
    $removedAsi = Remove-PathSafe -Path $asiDst -IsDryRun:$DryRun
    Write-Row "ShutterSix.asi" ($(if ($removedAsi) { "REMOVE" } else { "ABSENT" })) $asiDst

    # Check alternate slot too in case user switched VODKA <-> VISE
    $altSubDir = if ($asiSubDir -eq "plugins") { "mods" } else { "plugins" }
    $altAsiDst = Join-Path (Join-Path $GameDir $altSubDir) "ShutterSix.asi"
    if (Remove-PathSafe -Path $altAsiDst -IsDryRun:$DryRun) {
        Write-Row "ShutterSix.asi (alt)" "REMOVE" $altAsiDst
    }

    $removedPipe = Remove-PathSafe -Path $pipeDst -IsDryRun:$DryRun
    Write-Row "ShutterSix_Pipe.addon64" ($(if ($removedPipe) { "REMOVE" } else { "ABSENT" })) $pipeDst

    $removedShader = Remove-PathSafe -Path $shaderDst -IsDryRun:$DryRun
    Write-Row "ShutterSix_Optics.fx" ($(if ($removedShader) { "REMOVE" } else { "ABSENT" })) $shaderDst

    $removedStarter = Remove-PathSafe -Path $starterDst -IsDryRun:$DryRun -Recurse
    Write-Row "Starter LUTs (5)" ($(if ($removedStarter) { "REMOVE" } else { "ABSENT" })) $starterDst

    $removedPlus = Remove-PathSafe -Path $plusDst -IsDryRun:$DryRun -Recurse
    Write-Row "ShutterSixPLUS (40)" ($(if ($removedPlus) { "REMOVE" } else { "ABSENT" })) $plusDst

    Write-Host ("-" * 78)
    Write-Host "Uninstall complete."
    Write-Host ""
    exit 0
}

# Decide ShutterSixPLUS inclusion (default ON)
$installPlus = -not $SkipShutterSixPlus
if (-not $PSBoundParameters.ContainsKey("SkipShutterSixPlus") -and -not $DryRun -and $isInteractive) {
    $answer = Read-Host "Include ShutterSixPLUS (40 curated GTA VI LUTs - Free Forever)? [Y/n]"
    if ($answer -match "^[nN]") {
        $installPlus = $false
    }
}

# Locate packaged or build-tree sources
$asiSrc = Resolve-SourceFile @(
    (Join-Path $scriptRoot "ShutterSix.asi"),
    (Join-Path $scriptRoot "build\Release\ShutterSix.asi")
)
$pipeSrc = Resolve-SourceFile @(
    (Join-Path $scriptRoot "ShutterSix_Pipe.addon64"),
    (Join-Path $scriptRoot "build\Release\ShutterSix_Pipe.addon64")
)
$shaderSrc = Resolve-SourceFile @(
    (Join-Path $scriptRoot "shaders\ShutterSix_Optics.fx"),
    (Join-Path $scriptRoot "reshade-shaders\Shaders\ShutterSix_Optics.fx"),
    (Join-Path $scriptRoot "ShutterSix_Optics.fx")
)
$starterSrc = Resolve-SourceDir @(
    (Join-Path $scriptRoot "assets\luts\starter"),
    (Join-Path $scriptRoot "luts\starter")
)
$plusSrc = Resolve-SourceDir @(
    (Join-Path $scriptRoot "assets\luts\ShutterSixPLUS"),
    (Join-Path $scriptRoot "luts\ShutterSixPLUS")
)

# 1. Core ASI
if ($asiSrc) {
    Copy-FileSafe -Source $asiSrc -Destination $asiDst -IsDryRun:$DryRun
    Write-Row "ShutterSix.asi" ($(if ($DryRun) { "WOULD COPY" } else { "INSTALL" })) $asiDst
} elseif ($DryRun) {
    Write-Row "ShutterSix.asi" "MISSING" "(build Release or run from release zip)"
} else {
    throw "ShutterSix.asi not found. Run from a release archive or build Release first."
}

# 2. ReShade pipe addon + shader
$reShadeDetected = Test-ReShadePresent -Dir $GameDir
$shouldInstallPipe = (-not $SkipReShadePipe) -and ($reShadeDetected -or $DryRun -or ($null -ne $pipeSrc -and $PSBoundParameters.ContainsKey("Mode")))

if ($SkipReShadePipe) {
    Write-Row "ShutterSix_Pipe.addon64" "SKIP" "(-SkipReShadePipe)"
    Write-Row "ShutterSix_Optics.fx" "SKIP" "(-SkipReShadePipe)"
} elseif (-not $reShadeDetected -and -not $DryRun) {
    Write-Row "ShutterSix_Pipe.addon64" "SKIP" "(ReShade not detected in game dir)"
    Write-Row "ShutterSix_Optics.fx" "SKIP" "(ReShade not detected in game dir)"
} else {
    if ($pipeSrc) {
        Copy-FileSafe -Source $pipeSrc -Destination $pipeDst -IsDryRun:$DryRun
        Write-Row "ShutterSix_Pipe.addon64" ($(if ($DryRun) { "WOULD COPY" } else { "INSTALL" })) $pipeDst
    } else {
        Write-Row "ShutterSix_Pipe.addon64" "PENDING" "(not present in package)"
    }

    if ($shaderSrc) {
        Copy-FileSafe -Source $shaderSrc -Destination $shaderDst -IsDryRun:$DryRun
        Write-Row "ShutterSix_Optics.fx" ($(if ($DryRun) { "WOULD COPY" } else { "INSTALL" })) $shaderDst
    } else {
        Write-Row "ShutterSix_Optics.fx" "PENDING" "(not present in package)"
    }
}

# 3. Starter LUTs (always installed)
if ($starterSrc) {
    $starterFiles = Get-ChildItem -LiteralPath $starterSrc -Filter "*.cube" -File
    if (-not $DryRun) {
        New-Item -ItemType Directory -Path $starterDst -Force | Out-Null
        foreach ($f in $starterFiles) {
            Copy-Item -LiteralPath $f.FullName -Destination (Join-Path $starterDst $f.Name) -Force
        }
    }
    Write-Row ("Starter LUTs ({0})" -f $starterFiles.Count) ($(if ($DryRun) { "WOULD COPY" } else { "INSTALL" })) $starterDst
} else {
    Write-Row "Starter LUTs (5)" "PENDING" "(assets\luts\starter not found)"
}

# 4. ShutterSixPLUS optional pack (default ON, Free Forever)
if (-not $installPlus) {
    Write-Row "ShutterSixPLUS (40)" "SKIP" "(-SkipShutterSixPlus / declined)"
} elseif ($plusSrc) {
    $plusCubeFiles = Get-ChildItem -LiteralPath $plusSrc -Filter "*.cube" -File
    $plusManifest = Join-Path $plusSrc "manifest.json"
    if (-not $DryRun) {
        New-Item -ItemType Directory -Path $plusDst -Force | Out-Null
        foreach ($f in $plusCubeFiles) {
            Copy-Item -LiteralPath $f.FullName -Destination (Join-Path $plusDst $f.Name) -Force
        }
        if (Test-Path -LiteralPath $plusManifest -PathType Leaf) {
            Copy-Item -LiteralPath $plusManifest -Destination (Join-Path $plusDst "manifest.json") -Force
        }
    }
    Write-Row ("ShutterSixPLUS ({0})" -f $plusCubeFiles.Count) ($(if ($DryRun) { "WOULD COPY" } else { "INSTALL" })) $plusDst
} else {
    Write-Row "ShutterSixPLUS (40)" "ABSENT" "(not bundled in Core package)"
}

Write-Host ("-" * 78)
Write-Host ($(if ($DryRun) { "Dry run complete." } else { "Installation complete." }))
Write-Host ""
