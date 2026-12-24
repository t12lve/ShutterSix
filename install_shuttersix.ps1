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
      - ShutterSix_Stage.fxh    -> <GameDir>\reshade-shaders\Shaders\ (default ON, -SkipStage)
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
    [switch]$SkipStage,
    [switch]$SkipReShadeRuntime,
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

function Test-VodkaMarkers {
    param([string]$Dir)
    if (-not $Dir -or -not (Test-Path -LiteralPath $Dir -PathType Container)) { return $false }
    return (Test-Path -LiteralPath (Join-Path $Dir "vodka.exe")) -or
           (Test-Path -LiteralPath (Join-Path $Dir "vodka-launcher.exe")) -or
           (Test-Path -LiteralPath (Join-Path $Dir ".vodka-install.lock"))
}

function Test-ViseMarkers {
    param([string]$Dir)
    if (-not $Dir -or -not (Test-Path -LiteralPath $Dir -PathType Container)) { return $false }
    return (Test-Path -LiteralPath (Join-Path $Dir "vise_core.dll"))
}

function Detect-GameDir {
    # 1. Check uninstall registry keys
    $regRoots = @(
        "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*",
        "HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*",
        "HKLM:\Software\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*"
    )
    foreach ($root in $regRoots) {
        $items = Get-ItemProperty -Path $root -ErrorAction SilentlyContinue
        foreach ($item in $items) {
            $dn = [string]$item.DisplayName
            $loc = [string]$item.InstallLocation
            if ($loc -and ($dn -match "VODKA|VISE|Grand Theft Auto VI")) {
                $loc = $loc.TrimEnd('\', '/')
                if ((Test-VodkaMarkers $loc) -or (Test-ViseMarkers $loc)) {
                    return $loc
                }
            }
        }
    }

    # 2. Scan fixed drives up to 2 directory levels (skip system dirs)
    $skip = @(
        "windows", "program files", "program files (x86)", "programdata",
        "`$recycle.bin", "system volume information", "perflogs", "recovery",
        "users", "msocache", "intel", "amd", "nvidia", "`$winreagent", "documents and settings"
    )
    $drives = Get-PSDrive -PSProvider FileSystem | Where-Object { $_.Root -match '^[C-Z]:\\$' -and (Test-Path $_.Root) }
    foreach ($drv in $drives) {
        $level1 = Get-ChildItem -LiteralPath $drv.Root -Directory -ErrorAction SilentlyContinue
        foreach ($d1 in $level1) {
            if ($skip -contains $d1.Name.ToLowerInvariant()) { continue }
            if ((Test-VodkaMarkers $d1.FullName) -or (Test-ViseMarkers $d1.FullName)) {
                return $d1.FullName
            }
            $level2 = Get-ChildItem -LiteralPath $d1.FullName -Directory -ErrorAction SilentlyContinue
            foreach ($d2 in $level2) {
                if ($skip -contains $d2.Name.ToLowerInvariant()) { continue }
                if ((Test-VodkaMarkers $d2.FullName) -or (Test-ViseMarkers $d2.FullName)) {
                    return $d2.FullName
                }
            }
        }
    }

    # 3. Fallback common GTA VI paths
    $fallbacks = @(
        "C:\Program Files\Rockstar Games\Grand Theft Auto VI",
        "D:\Program Files\Rockstar Games\Grand Theft Auto VI",
        "C:\Program Files (x86)\Steam\steamapps\common\Grand Theft Auto VI",
        "D:\SteamLibrary\steamapps\common\Grand Theft Auto VI",
        "E:\SteamLibrary\steamapps\common\Grand Theft Auto VI",
        "C:\Program Files\Epic Games\GrandTheftAutoVI",
        "C:\Games\Grand Theft Auto VI",
        "D:\Games\Grand Theft Auto VI",
        "E:\Games\Grand Theft Auto VI"
    )
    foreach ($fb in $fallbacks) {
        if (Test-Path -LiteralPath $fb -PathType Container) { return $fb }
    }
    return ""
}

$isInteractive = [Environment]::UserInteractive -and -not $env:CI -and ($Host.Name -eq "ConsoleHost")

# Resolve GameDir if not provided
if (-not $GameDir) {
    $detected = Detect-GameDir
    if ($detected) {
        $GameDir = $detected
        Write-Host ("Auto-detected game install: {0}" -f $GameDir)
    } elseif ($DryRun) {
        $GameDir = "C:\Games\Grand Theft Auto VI"
    } elseif ($isInteractive) {
        $inputDir = Read-Host "Game directory path (folder containing vodka.exe or vise_core.dll)"
        if (-not $inputDir) {
            throw "Game directory is required."
        }
        $GameDir = $inputDir.Trim().Trim('"')
    } else {
        throw "No VODKA/VISE install detected. Specify -GameDir when running non-interactively."
    }
}

$GameDir = $GameDir.Trim().Trim('"').TrimEnd('\', '/')

# Normalize if user accidentally pointed at <GameRoot>\mods or <GameRoot>\plugins
$leafName = Split-Path -Leaf $GameDir
$normalizedNotice = ""
if ($leafName -and ($leafName.ToLowerInvariant() -eq "mods" -or $leafName.ToLowerInvariant() -eq "plugins")) {
    $parentDir = Split-Path -Parent $GameDir
    if ($parentDir) {
        $normalizedNotice = "Normalized '$GameDir' -> '$parentDir' (avoiding $leafName\$leafName\)"
        $GameDir = $parentDir
        if ($Mode -eq "Auto") {
            $Mode = if ($leafName.ToLowerInvariant() -eq "plugins") { "VISE" } else { "VODKA" }
        }
    }
}

if (-not $DryRun -and -not (Test-Path -LiteralPath $GameDir -PathType Container)) {
    throw "Game directory not found: $GameDir"
}

$resolvedMode = Detect-InstallMode -Dir $GameDir -RequestedMode $Mode
$asiSubDir = if ($resolvedMode -eq "VISE") { "plugins" } else { "mods" }
$asiDst = Join-Path (Join-Path $GameDir $asiSubDir) "ShutterSix.asi"
$pipeDst = Join-Path $GameDir "ShutterSix_Pipe.addon64"
$shaderDst = Join-Path (Join-Path $GameDir "reshade-shaders\Shaders") "ShutterSix_Optics.fx"
$stageFxDst = Join-Path (Join-Path $GameDir "reshade-shaders\Shaders") "ShutterSix_Stage.fxh"
$dxgiDst = Join-Path $GameDir "dxgi.dll"
$reShadeIniDst = Join-Path $GameDir "ReShade.ini"
$presetDst = Join-Path $GameDir "ShutterSix_Default.ini"

Write-Host ""
Write-Host "SHUTTERSIX INSTALLER"
Write-Host ("-" * 78)
if ($normalizedNotice) {
    Write-Host ("Notice     : {0}" -f $normalizedNotice)
}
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

    $removedStage = Remove-PathSafe -Path $stageFxDst -IsDryRun:$DryRun
    Write-Row "ShutterSix_Stage.fxh" ($(if ($removedStage) { "REMOVE" } else { "ABSENT" })) $stageFxDst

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
$stageFxSrc = Resolve-SourceFile @(
    (Join-Path $scriptRoot "shaders\ShutterSix_Stage.fxh"),
    (Join-Path $scriptRoot "reshade-shaders\Shaders\ShutterSix_Stage.fxh"),
    (Join-Path $scriptRoot "ShutterSix_Stage.fxh")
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

# 2a. Optional bundled ReShade 6.9.1 Add-on runtime + pre-configured preset
$rtDllSrc = Resolve-SourceFile @(
    (Join-Path $scriptRoot "third_party\reshade_runtime\ReShade64.dll"),
    (Join-Path $scriptRoot "reshade_runtime\ReShade64.dll")
)
$rtFxhSrc = Resolve-SourceFile @(
    (Join-Path $scriptRoot "third_party\reshade_runtime\ReShade.fxh"),
    (Join-Path $scriptRoot "reshade_runtime\ReShade.fxh")
)
$rtUiFxhSrc = Resolve-SourceFile @(
    (Join-Path $scriptRoot "third_party\reshade_runtime\ReShadeUI.fxh"),
    (Join-Path $scriptRoot "reshade_runtime\ReShadeUI.fxh")
)
$rtIniSrc = Resolve-SourceFile @(
    (Join-Path $scriptRoot "installer\reshade_preset\ReShade.ini"),
    (Join-Path $scriptRoot "reshade_preset\ReShade.ini")
)
$rtPresetSrc = Resolve-SourceFile @(
    (Join-Path $scriptRoot "installer\reshade_preset\ShutterSix_Default.ini"),
    (Join-Path $scriptRoot "reshade_preset\ShutterSix_Default.ini")
)

$reShadeDetected = Test-ReShadePresent -Dir $GameDir
if ($SkipReShadeRuntime) {
    Write-Row "ReShade 6.9.1 runtime" "SKIP" "(-SkipReShadeRuntime)"
} elseif ($rtDllSrc) {
    $hasExistingDxgi = (-not $DryRun) -and (Test-Path -LiteralPath $dxgiDst -PathType Leaf)
    if ($hasExistingDxgi -and -not (Test-Path -LiteralPath $reShadeIniDst) -and -not (Test-Path -LiteralPath (Join-Path $GameDir "reshade-shaders"))) {
        Write-Row "ReShade 6.9.1 (dxgi.dll)" "SKIP" "(existing non-ReShade dxgi.dll preserved)"
    } else {
        Copy-FileSafe -Source $rtDllSrc -Destination $dxgiDst -IsDryRun:$DryRun
        Write-Row "ReShade 6.9.1 (dxgi.dll)" ($(if ($DryRun) { "WOULD COPY" } else { "INSTALL" })) $dxgiDst
        $reShadeDetected = $true
    }
    if ($rtIniSrc -and ($DryRun -or -not (Test-Path -LiteralPath $reShadeIniDst))) {
        Copy-FileSafe -Source $rtIniSrc -Destination $reShadeIniDst -IsDryRun:$DryRun
        Write-Row "ReShade.ini" ($(if ($DryRun) { "WOULD COPY" } else { "INSTALL" })) $reShadeIniDst
    }
    if ($rtPresetSrc -and ($DryRun -or -not (Test-Path -LiteralPath $presetDst))) {
        Copy-FileSafe -Source $rtPresetSrc -Destination $presetDst -IsDryRun:$DryRun
        Write-Row "ShutterSix_Default.ini" ($(if ($DryRun) { "WOULD COPY" } else { "INSTALL" })) $presetDst
    }
    $shaderDirDst = Join-Path $GameDir "reshade-shaders\Shaders"
    if ($rtFxhSrc) { Copy-FileSafe -Source $rtFxhSrc -Destination (Join-Path $shaderDirDst "ReShade.fxh") -IsDryRun:$DryRun }
    if ($rtUiFxhSrc) { Copy-FileSafe -Source $rtUiFxhSrc -Destination (Join-Path $shaderDirDst "ReShadeUI.fxh") -IsDryRun:$DryRun }
}

# 2b. ReShade pipe addon + shader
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

    if ($SkipStage) {
        # Over a version that had it: the drawer shows the Stage tab as long as this file is there.
        $removedStage = Remove-PathSafe -Path $stageFxDst -IsDryRun:$DryRun
        Write-Row "ShutterSix_Stage.fxh" ($(if ($removedStage) { "REMOVE" } else { "SKIP" })) "(-SkipStage)"
    } elseif ($stageFxSrc) {
        Copy-FileSafe -Source $stageFxSrc -Destination $stageFxDst -IsDryRun:$DryRun
        Write-Row "ShutterSix_Stage.fxh" ($(if ($DryRun) { "WOULD COPY" } else { "INSTALL" })) $stageFxDst
    } else {
        Write-Row "ShutterSix_Stage.fxh" "PENDING" "(not present in package)"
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
