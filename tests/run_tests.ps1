$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $PSScriptRoot
$BuildDir = Join-Path $Root "build"
$Offsync = Join-Path $BuildDir "offsync.exe"
$Dummy = Join-Path $BuildDir "dummy_target.exe"
$TmpDir = Join-Path $BuildDir "test_artifacts"

if (-not (Test-Path $Offsync) -or -not (Test-Path $Dummy)) {
    throw "Binaries not built. Run .\build.ps1 first."
}

if (Test-Path $TmpDir) { Remove-Item -Recurse -Force $TmpDir }
New-Item -ItemType Directory -Path $TmpDir | Out-Null

function Assert-True($Condition, $Message) {
    if (-not $Condition) {
        throw "ASSERTION FAILED: $Message"
    }
}

Write-Host "[1/7] Checking zero comments in C++ source files..."
$CppFiles = Get-ChildItem -Path (Join-Path $Root "include"), (Join-Path $Root "src"), (Join-Path $Root "tests") -Include *.hpp,*.cpp -Recurse
foreach ($f in $CppFiles) {
    $lines = Get-Content -Path $f.FullName
    for ($i = 0; $i -lt $lines.Count; $i++) {
        $line = $lines[$i]
        $stripped = [regex]::Replace($line, '"(?:\\.|[^"\\])*"', '""')
        if ($stripped -match '//' -or $stripped -match '/\*' -or $stripped -match '\*/') {
            throw "Comment detected in $($f.FullName):$($i + 1): $line"
        }
    }
}
Write-Host "      OK ($($CppFiles.Count) files verified comment-free)"

$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $Dummy
$psi.Arguments = "--duration 20000"
$psi.UseShellExecute = $false
$psi.RedirectStandardOutput = $true
$psi.RedirectStandardError = $true
$psi.CreateNoWindow = $true

$proc = New-Object System.Diagnostics.Process
$proc.StartInfo = $psi
[void]$proc.Start()

try {
    $readyLine = $proc.StandardOutput.ReadLine()
    Assert-True ($readyLine -match "READY PID=(\d+) PORT=(\d+) ROOT_RVA=(0x[0-9A-Fa-f]+)") "Unexpected dummy_target output: $readyLine"
    $targetPid = [int]$Matches[1]
    $targetPort = [int]$Matches[2]
    $rootRva = $Matches[3]
    Write-Host "[2/7] dummy_target running (PID=$targetPid, PORT=$targetPort, ROOT_RVA=$rootRva)"

    $initProfile = Join-Path $TmpDir "init_profile.json"
    & $Offsync init --process $targetPid --out $initProfile --net | Out-Null
    Assert-True ($LASTEXITCODE -eq 0) "offsync init failed"
    Assert-True (Test-Path $initProfile) "init_profile.json not created"
    $initJson = Get-Content $initProfile -Raw | ConvertFrom-Json
    Assert-True ($initJson.process -ieq "dummy_target.exe") "init process mismatch: $($initJson.process)"
    Write-Host "[3/7] offsync init --process verified"

    $testProfilePath = Join-Path $TmpDir "test_profile.json"
    @"
{
  "process": "dummy_target.exe",
  "module": "dummy_target.exe",
  "entries": [
    {
      "name": "player_hp_aob",
      "description": "Player HP via AOB",
      "kind": "aob",
      "pattern": "51 51 F3 19 84 2B 77 C1 09 E2 4D 6A 91 3C B8 55",
      "add_offset": "0x10",
      "offsets": ["0x18", "0x20"],
      "type": "int32"
    },
    {
      "name": "player_speed_rip",
      "description": "Player Speed via RIP-relative AOB",
      "kind": "aob_rip",
      "pattern": "48 8B 05 ? ? ? ? 90 DE AD C0 DE 55 AA 77 33",
      "opcode_offset": 3,
      "instruction_length": 7,
      "offsets": ["0x18", "0x24"],
      "type": "float"
    },
    {
      "name": "player_tag_chain",
      "description": "Player Tag via Pointer Chain",
      "kind": "pointer_chain",
      "base_rva": "$rootRva",
      "offsets": ["0x18", "0x28"],
      "type": "string",
      "length": 16
    }
  ]
}
"@ | Set-Content -Path $testProfilePath -Encoding UTF8

    $outCt = Join-Path $TmpDir "out.ct"
    $outHpp = Join-Path $TmpDir "offsets.hpp"
    $outJson = Join-Path $TmpDir "snapshot.json"

    & $Offsync sync --profile $testProfilePath --pid $targetPid --out-ct $outCt --out-hpp $outHpp --out-json $outJson --net --strict
    Assert-True ($LASTEXITCODE -eq 0) "offsync sync --strict failed with code $LASTEXITCODE"

    $snap = Get-Content $outJson -Raw | ConvertFrom-Json
    Assert-True ($snap.entries.Count -eq 3) "Expected 3 resolved entries"
    Assert-True ($snap.entries[0].ok -and $snap.entries[0].value -eq "1337") "AOB hp mismatch: $($snap.entries[0].value)"
    Assert-True ($snap.entries[1].ok -and $snap.entries[1].value -eq "9.5") "RIP speed mismatch: $($snap.entries[1].value)"
    Assert-True ($snap.entries[2].ok -and $snap.entries[2].value -eq "OFFSYNC_OK") "Pointer chain tag mismatch: $($snap.entries[2].value)"
    Assert-True ($snap.entries[0].base_rva -ieq $rootRva) "AOB base_rva mismatch: $($snap.entries[0].base_rva) vs $rootRva"
    Assert-True ($snap.entries[1].base_rva -ieq $rootRva) "RIP base_rva mismatch: $($snap.entries[1].base_rva) vs $rootRva"

    $foundPort = $snap.network | Where-Object { $_.protocol -eq "TCP4" -and $_.local_port -eq $targetPort -and $_.state -eq "LISTEN" }
    Assert-True ($null -ne $foundPort) "Expected TCP4 LISTEN on port $targetPort in snapshot.network"
    Write-Host "[4/7] offsync sync (AOB, AOB_RIP, pointer_chain, network) verified"

    $hppTestCpp = Join-Path $TmpDir "check_hpp.cpp"
    @"
#include "offsets.hpp"
#include <iostream>
int main() {
    static_assert(offsync::dummy_target_exe::player_hp_aob_rva != 0);
    static_assert(offsync::dummy_target_exe::player_hp_aob_offsets.size() == 2);
    static_assert(offsync::dummy_target_exe::player_hp_aob_offsets[0] == 0x18);
    static_assert(offsync::dummy_target_exe::player_hp_aob_offsets[1] == 0x20);
    return 0;
}
"@ | Set-Content -Path $hppTestCpp -Encoding UTF8
    $compiler = if (Get-Command g++ -ErrorAction SilentlyContinue) { "g++" } else { "clang++" }
    & $compiler -std=c++17 -Wall -Wextra -Werror -I $TmpDir $hppTestCpp -o (Join-Path $TmpDir "check_hpp.exe")
    Assert-True ($LASTEXITCODE -eq 0) "Generated offsets.hpp failed to compile"
    Write-Host "[5/7] Generated offsets.hpp compiled cleanly"

    $roundtripProfile = Join-Path $TmpDir "from_ct.json"
    & $Offsync init --from-ct $outCt --out $roundtripProfile | Out-Null
    Assert-True ($LASTEXITCODE -eq 0) "init --from-ct failed"
    $rtJsonOut = Join-Path $TmpDir "rt_snapshot.json"
    & $Offsync sync --profile $roundtripProfile --pid $targetPid --out-json $rtJsonOut --strict | Out-Null
    Assert-True ($LASTEXITCODE -eq 0) "sync on imported .CT profile failed"
    $rtSnap = Get-Content $rtJsonOut -Raw | ConvertFrom-Json
    Assert-True ($rtSnap.entries.Count -eq 3) "Imported .CT expected 3 entries"
    Assert-True ($rtSnap.entries[0].value -eq "1337" -and $rtSnap.entries[1].value -eq "9.5" -and $rtSnap.entries[2].value -eq "OFFSYNC_OK") "Imported .CT roundtrip values mismatch"

    $baselinePath = Join-Path $TmpDir "baseline.json"
    $baselineObj = Get-Content $outJson -Raw | ConvertFrom-Json
    $baselineObj.entries[0].base_rva = "0x100"
    $baselineObj | ConvertTo-Json -Depth 6 | Set-Content -Path $baselinePath -Encoding UTF8
    $diffJsonOut = Join-Path $TmpDir "diff_snapshot.json"
    & $Offsync sync --profile $testProfilePath --pid $targetPid --diff $baselinePath --out-json $diffJsonOut --strict | Out-Null
    Assert-True ($LASTEXITCODE -eq 0) "sync --diff failed"
    $diffSnap = Get-Content $diffJsonOut -Raw | ConvertFrom-Json
    Assert-True ($diffSnap.diff[0].status -eq "CHANGED") "Expected CHANGED diff status for entry 0"
    Assert-True ($diffSnap.diff[1].status -eq "UNCHANGED") "Expected UNCHANGED diff status for entry 1"
    Write-Host "[6/7] .CT round-trip import/export and --diff verified"
} finally {
    if (-not $proc.HasExited) {
        $proc.Kill()
        $proc.WaitForExit()
    }
}

$psi2 = New-Object System.Diagnostics.ProcessStartInfo
$psi2.FileName = $Dummy
$psi2.Arguments = "--mutate --duration 5000"
$psi2.UseShellExecute = $false
$psi2.RedirectStandardOutput = $true
$psi2.RedirectStandardError = $true
$psi2.CreateNoWindow = $true
$proc2 = New-Object System.Diagnostics.Process
$proc2.StartInfo = $psi2
[void]$proc2.Start()

try {
    $readyLine2 = $proc2.StandardOutput.ReadLine()
    Assert-True ($readyLine2 -match "READY PID=(\d+) PORT=(\d+) ROOT_RVA=(0x[0-9A-Fa-f]+)") "Unexpected mutate dummy output"
    $watchPid = [int]$Matches[1]
    $watchOut = & $Offsync watch --profile (Join-Path $TmpDir "test_profile.json") --pid $watchPid --interval 150 --cycles 5 --net
    Assert-True ($LASTEXITCODE -eq 0) "offsync watch failed"
    $watchText = $watchOut -join "`n"
    Assert-True ($watchText -match "1337 -> 2026") "Expected live memory mutation log in watch output:`n$watchText"
    Write-Host "[7/7] offsync watch live mutation detection verified"
} finally {
    if (-not $proc2.HasExited) {
        $proc2.Kill()
        $proc2.WaitForExit()
    }
}

Write-Host "`nALL TESTS PASSED!"
