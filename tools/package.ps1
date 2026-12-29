[CmdletBinding()]
param(
    [string]$GameDir = $env:DK2_GAME_DIR,
    [string]$SymtestPath = $env:DK2_SYMTEST
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$distRoot = Join-Path $root "dist"
$pkgDir = Join-Path $distRoot "tactical_planning_suite"
$nativeDir = Join-Path $pkgDir "native"

& (Join-Path $PSScriptRoot "build.ps1") -Config Release -RunSymtest:(-not [string]::IsNullOrWhiteSpace($SymtestPath)) -GameDir $GameDir -SymtestPath $SymtestPath

if (Test-Path $pkgDir) { Remove-Item $pkgDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $pkgDir, $nativeDir | Out-Null

Copy-Item (Join-Path $root "mod\*") -Destination $pkgDir -Recurse -Force
if (Test-Path (Join-Path $root "LICENSE")) {
    Copy-Item (Join-Path $root "LICENSE") -Destination (Join-Path $pkgDir "LICENSE") -Force
}
Copy-Item (Join-Path $root "build\tactical_planning_suite.dll") -Destination (Join-Path $nativeDir "tactical_planning_suite.dll") -Force

$hash = (Get-FileHash (Join-Path $nativeDir "tactical_planning_suite.dll") -Algorithm SHA256).Hash
$hashFile = Join-Path $distRoot "tactical_planning_suite.sha256.txt"
"$hash  native/tactical_planning_suite.dll" | Set-Content -Path $hashFile -Encoding ascii

Write-Host "[package] Ready: $pkgDir"
Write-Host "[package] SHA256: $hash"
