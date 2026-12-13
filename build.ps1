param(
    [string]$Compiler = ""
)

$ErrorActionPreference = "Stop"

if (-not $Compiler) {
    if (Get-Command g++ -ErrorAction SilentlyContinue) {
        $Compiler = "g++"
    } elseif (Get-Command clang++ -ErrorAction SilentlyContinue) {
        $Compiler = "clang++"
    } else {
        throw "No C++ compiler found in PATH (expected g++ or clang++)."
    }
}

$BuildDir = Join-Path $PSScriptRoot "build"
if (-not (Test-Path $BuildDir)) {
    New-Item -ItemType Directory -Path $BuildDir | Out-Null
}

$Sources = @(
    "src\main.cpp",
    "src\json_lite.cpp",
    "src\profile.cpp",
    "src\win_process.cpp",
    "src\scanner.cpp",
    "src\net_monitor.cpp",
    "src\ct_codec.cpp",
    "src\exporters.cpp"
) | ForEach-Object { Join-Path $PSScriptRoot $_ }

$OutExe = Join-Path $BuildDir "offsync.exe"
$DummySrc = Join-Path $PSScriptRoot "tests\dummy_target.cpp"
$DummyExe = Join-Path $BuildDir "dummy_target.exe"

Write-Host "Building offsync.exe with $Compiler..."
& $Compiler -std=c++17 -O2 -Wall -Wextra -Werror -I (Join-Path $PSScriptRoot "include") @Sources -o $OutExe -liphlpapi -lws2_32
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "Building dummy_target.exe with $Compiler..."
& $Compiler -std=c++17 -O2 -Wall -Wextra -Werror $DummySrc -o $DummyExe -lws2_32
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "Build succeeded: $OutExe"
