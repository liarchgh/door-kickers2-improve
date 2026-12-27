[CmdletBinding()]
param(
    [string]$GameDir = $env:DK2_GAME_DIR,
    [string]$SymtestPath = $env:DK2_SYMTEST,
    [switch]$SkipDryRun
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$dllPath = Join-Path $root "build\tactical_planning_suite.dll"

if (-not (Test-Path $dllPath)) {
    throw "DLL not built yet: $dllPath. Run .\tools\build.ps1 first."
}

$running = Get-Process -Name "DoorKickers2", "DoorKickers2_sandbox" -ErrorAction SilentlyContinue
if ($running) {
    throw "Close Door Kickers 2 first (it locks the DLL)."
}

if (-not $SkipDryRun -and -not [string]::IsNullOrWhiteSpace($GameDir) -and -not [string]::IsNullOrWhiteSpace($SymtestPath)) {
    & $SymtestPath $GameDir $dllPath
    if ($LASTEXITCODE -ne 0) { throw "symtest dry run failed ($LASTEXITCODE)" }
}

$targetDir = Join-Path $env:LOCALAPPDATA "KillHouseGames\DoorKickers2\mods_upload\tactical_planning_suite"
$nativeDir = Join-Path $targetDir "native"
New-Item -ItemType Directory -Force -Path $targetDir, $nativeDir | Out-Null

Copy-Item (Join-Path $root "mod\*") -Destination $targetDir -Recurse -Force
Copy-Item $dllPath -Destination (Join-Path $nativeDir "tactical_planning_suite.dll") -Force

Write-Host "[install] Installed to $targetDir"
