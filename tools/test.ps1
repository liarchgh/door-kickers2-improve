[CmdletBinding()]
param(
    [ValidateSet("Release", "RelWithDebInfo", "Debug")]
    [string]$Config = "Release"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $root "build"

& (Join-Path $PSScriptRoot "build.ps1") -Config $Config
if ($LASTEXITCODE -ne 0) { throw "Build failed before running tests" }

Write-Host "[test] Running CTest suite..."
& ctest --test-dir $buildDir --output-on-failure
if ($LASTEXITCODE -ne 0) { throw "Unit tests failed ($LASTEXITCODE)" }
Write-Host "[test] All unit tests PASSED."
