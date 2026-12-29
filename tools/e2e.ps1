#Requires -Version 5.1
<#
.SYNOPSIS
  One-click host-side runner for Door Kickers 2 in-game E2E scenarios.
#>
[CmdletBinding()]
param(
    [string]$GameDir = $env:DK2_GAME_DIR,
    [ValidateSet("smoke", "v125")]
    [string]$Scenario = "v125",
    [string]$OutDir = "",
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"
$PSNativeCommandUseErrorActionPreference = $false

$root = Split-Path -Parent $PSScriptRoot
$driverPath = Join-Path $root "tools\e2e_driver.py"
$buildScript = Join-Path $root "tools\build.ps1"
$installScript = Join-Path $root "tools\install.ps1"
$harnessDll = Join-Path $root "build\tps_e2e_harness.dll"
$harnessModXml = Join-Path $root "tests\e2e\mod.xml"
$harnessModDir = ""
if (-not [string]::IsNullOrWhiteSpace($env:LOCALAPPDATA)) {
    $harnessModDir = Join-Path $env:LOCALAPPDATA "KillHouseGames\DoorKickers2\mods_upload\tps_e2e_harness"
}
$driverExitCode = 1

function Find-DoorKickers2Dir {
    $steamRoots = New-Object "System.Collections.Generic.List[string]"
    foreach ($regPath in @(
        "HKCU:\Software\Valve\Steam",
        "HKLM:\SOFTWARE\WOW6432Node\Valve\Steam",
        "HKLM:\SOFTWARE\Valve\Steam"
    )) {
        try {
            $props = Get-ItemProperty -Path $regPath -ErrorAction Stop
            foreach ($propName in @("SteamPath", "InstallPath")) {
                $value = $props.$propName
                if (-not [string]::IsNullOrWhiteSpace($value)) {
                    $normalized = ([string]$value).Replace("/", "\").TrimEnd("\")
                    if (-not [string]::IsNullOrWhiteSpace($normalized) -and -not $steamRoots.Contains($normalized)) {
                        $steamRoots.Add($normalized)
                    }
                }
            }
        } catch {
        }
    }

    $libraries = New-Object "System.Collections.Generic.List[string]"
    foreach ($steamRoot in $steamRoots) {
        if (-not $libraries.Contains($steamRoot)) {
            $libraries.Add($steamRoot)
        }
        $vdf = Join-Path $steamRoot "steamapps\libraryfolders.vdf"
        if (-not (Test-Path -LiteralPath $vdf -PathType Leaf)) {
            continue
        }
        try {
            $content = Get-Content -LiteralPath $vdf -Raw -Encoding UTF8 -ErrorAction Stop
            $vdfMatches = [regex]::Matches($content, '"path"\s+"([^"]+)"')
            foreach ($match in $vdfMatches) {
                $libraryPath = $match.Groups[1].Value.Replace("\\", "\").Replace("/", "\").TrimEnd("\")
                if (-not [string]::IsNullOrWhiteSpace($libraryPath) -and -not $libraries.Contains($libraryPath)) {
                    $libraries.Add($libraryPath)
                }
            }
        } catch {
        }
    }

    foreach ($library in $libraries) {
        foreach ($candidate in @(
            (Join-Path $library "steamapps\common\DoorKickers2"),
            $library
        )) {
            $sandboxExe = Join-Path $candidate "DoorKickers2_sandbox.exe"
            if (Test-Path -LiteralPath $sandboxExe -PathType Leaf) {
                return $candidate
            }
        }
    }
    return ""
}

try {
    if ([string]::IsNullOrWhiteSpace($GameDir)) {
        $GameDir = Find-DoorKickers2Dir
    }
    if ([string]::IsNullOrWhiteSpace($GameDir)) {
        throw "Door Kickers 2 was not found via Steam. Pass -GameDir <path> or set DK2_GAME_DIR."
    }
    $GameDir = $GameDir.Trim().Trim('"')
    if (-not (Test-Path -LiteralPath $GameDir -PathType Container)) {
        throw "Game directory does not exist: $GameDir. Pass -GameDir <path> or set DK2_GAME_DIR."
    }
    $GameDir = (Resolve-Path -LiteralPath $GameDir).Path
    if (-not (Test-Path -LiteralPath (Join-Path $GameDir "DoorKickers2_sandbox.exe") -PathType Leaf)) {
        throw "DoorKickers2_sandbox.exe was not found in -GameDir: $GameDir"
    }

    if (-not $SkipBuild) {
        Write-Host "[e2e] Building Release (TPS + E2E harness)..."
        $LASTEXITCODE = 0
        & $buildScript -Config Release
        $buildExit = $LASTEXITCODE
        if ($null -ne $buildExit -and $buildExit -ne 0) {
            throw "tools\build.ps1 failed with exit code $buildExit"
        }
        Write-Host "[e2e] Installing TPS..."
        $LASTEXITCODE = 0
        & $installScript -SkipDryRun
        $installExit = $LASTEXITCODE
        if ($null -ne $installExit -and $installExit -ne 0) {
            throw "tools\install.ps1 failed with exit code $installExit"
        }
    }

    if (-not (Test-Path -LiteralPath $harnessDll -PathType Leaf)) {
        throw "Missing build artifact build\tps_e2e_harness.dll. Run without -SkipBuild or build the harness target."
    }
    if (-not (Test-Path -LiteralPath $harnessModXml -PathType Leaf)) {
        throw "Missing harness mod manifest tests\e2e\mod.xml."
    }

    if ([string]::IsNullOrWhiteSpace($OutDir)) {
        $stamp = Get-Date -Format "yyyyMMdd_HHmmss"
        $OutDir = Join-Path $root "build\e2e_out\$stamp"
    }
    New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
    $OutDir = (Resolve-Path -LiteralPath $OutDir).Path

    if ([string]::IsNullOrWhiteSpace($env:LOCALAPPDATA)) {
        throw "LOCALAPPDATA is not set; cannot stage the temporary harness mod."
    }
    if (Test-Path -LiteralPath $harnessModDir) {
        Remove-Item -LiteralPath $harnessModDir -Recurse -Force
    }
    $nativeDir = Join-Path $harnessModDir "native"
    New-Item -ItemType Directory -Force -Path $nativeDir | Out-Null
    Copy-Item -LiteralPath $harnessModXml -Destination (Join-Path $harnessModDir "mod.xml") -Force
    Copy-Item -LiteralPath $harnessDll -Destination (Join-Path $nativeDir "tps_e2e_harness.dll") -Force
    Write-Host "[e2e] Staged temporary harness mod."

    $pythonCommand = Get-Command python -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $pythonCommand) {
        throw "Python 3 ('python') was not found on PATH."
    }
    $driverArgs = @(
        $driverPath,
        "--game-dir", $GameDir,
        "--harness-mod-dir", $harnessModDir,
        "--out-dir", $OutDir,
        "--scenario", $Scenario
    )
    Write-Host "[e2e] Running scenario '$Scenario'..."
    $LASTEXITCODE = 0
    & $pythonCommand.Source @driverArgs
    $driverExit = $LASTEXITCODE
    if ($null -eq $driverExit) {
        throw "The Python E2E driver did not return an exit code."
    }
    $driverExitCode = [int]$driverExit
    Write-Host "[e2e] Output directory: $OutDir"
} finally {
    if (-not [string]::IsNullOrWhiteSpace($harnessModDir) -and (Test-Path -LiteralPath $harnessModDir)) {
        $removed = $false
        for ($attempt = 0; $attempt -lt 5; $attempt++) {
            try {
                Remove-Item -LiteralPath $harnessModDir -Recurse -Force -ErrorAction Stop
                $removed = -not (Test-Path -LiteralPath $harnessModDir)
                if ($removed) {
                    break
                }
            } catch {
                Start-Sleep -Milliseconds 200
            }
        }
        if ($removed) {
            Write-Host "[e2e] Removed temporary harness mod."
        } else {
            Write-Warning "[e2e] Could not remove temporary harness mod folder: $harnessModDir"
            if ($driverExitCode -eq 0) {
                $driverExitCode = 1
            }
        }
    }
}

exit $driverExitCode
