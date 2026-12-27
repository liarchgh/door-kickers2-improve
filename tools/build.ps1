[CmdletBinding()]
param(
    [ValidateSet("Release", "RelWithDebInfo", "Debug")]
    [string]$Config = "Release",
    [switch]$SkipTests,
    [switch]$RunSymtest,
    [string]$GameDir = $env:DK2_GAME_DIR,
    [string]$SymtestPath = $env:DK2_SYMTEST
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $root "build"

$cmakeArgs = @(
    "-S", $root,
    "-B", $buildDir,
    "-G", "Ninja",
    "-DCMAKE_BUILD_TYPE=$Config",
    "-DTPS_BUILD_TESTS=$(if ($SkipTests) { 'OFF' } else { 'ON' })"
)

# Prefer MinGW-w64 GCC/G++ when available on PATH
if ((Get-Command g++ -ErrorAction SilentlyContinue) -and (Get-Command gcc -ErrorAction SilentlyContinue)) {
    $cmakeArgs += "-DCMAKE_C_COMPILER=gcc"
    $cmakeArgs += "-DCMAKE_CXX_COMPILER=g++"
}

Write-Host "[build] Configuring ($Config)..."
& cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)" }

Write-Host "[build] Building tactical_planning_suite..."
& cmake --build $buildDir --config $Config
if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)" }

$dllPath = Join-Path $buildDir "tactical_planning_suite.dll"
if (-not (Test-Path $dllPath)) {
    throw "Expected output DLL not found: $dllPath"
}
Write-Host "[build] OK: $dllPath ($((Get-Item $dllPath).Length) bytes)"

if ($RunSymtest) {
    if ([string]::IsNullOrWhiteSpace($GameDir) -or [string]::IsNullOrWhiteSpace($SymtestPath)) {
        throw "Provide -GameDir and -SymtestPath (or set DK2_GAME_DIR and DK2_SYMTEST) to run symtest."
    }
    Write-Host "[symtest] Running real PDB dry-run..."
    & $SymtestPath $GameDir $dllPath
    if ($LASTEXITCODE -ne 0) { throw "symtest dry-run failed ($LASTEXITCODE)" }
    Write-Host "[symtest] PASS (exit 0)"
}
