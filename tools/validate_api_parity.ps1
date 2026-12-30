param([string]$Zig="$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe",
      [string]$Capture,
      [switch]$Extended)
$ErrorActionPreference='Stop'
$options = @()
if ($Extended) { $options += '--extended' }
if ($Capture) {
    $Capture = (Resolve-Path -LiteralPath $Capture).Path
    & py -3 -B "$PSScriptRoot\check_manual_capture.py" $Capture
    if ($LASTEXITCODE) { throw 'Capture validation failed' }
    $options += @('--capture', $Capture)
}
& "$PSScriptRoot\validate_host_smoke.ps1" -Zig $Zig
if ($LASTEXITCODE) { throw 'Host smoke failed' }
Push-Location "$PSScriptRoot\.."
try {
    $sources = @(Get-ChildItem native -Filter *.c -File | ForEach-Object FullName)
    & $Zig cc -std=c11 -O2 -Wall -Wextra -Werror -ffp-contract=off `
        -target aarch64-linux-android -ffreestanding -fPIC -fvisibility=hidden `
        -fno-stack-protector -nostdlib -shared '-Wl,--no-undefined' `
        '-Wl,-z,max-page-size=16384' @sources tests/arm64_fixture_heap.c `
        -o analysis/libapi-fixture.so
    if ($LASTEXITCODE) { throw 'Freestanding API fixture link failed' }
    py -3 -B tools/check_api_parity.py @options
    if ($LASTEXITCODE) { throw 'Public ABI differential failed' }
} finally { Pop-Location }
