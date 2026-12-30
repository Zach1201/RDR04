param([string]$Zig = "$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe")
$ErrorActionPreference = 'Stop'

# The loader regenerates stage2.bin; several suites also refresh shared listings.
# Keep them serial and isolate dot-sourced EE interpreter state per process.
function Run-Suite([string]$Name, [string[]]$Options) {
    $script = Join-Path $PSScriptRoot "validate_$Name.ps1"
    & "$PSHOME\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File $script @Options
    if ($LASTEXITCODE) { throw "$Name failed with exit code $LASTEXITCODE" }
}

Push-Location "$PSScriptRoot\.."
try {
    Run-Suite stage2 @()
    foreach ($suite in 'assets','native','runtime') {
        Run-Suite $suite @('-Zig',$Zig)
    }
    & py -3 -B tools/check_capture_timing.py
    if ($LASTEXITCODE) { throw 'Capture timing audit failed' }
    & py -3 -B tools/check_record_remaps.py
    if ($LASTEXITCODE) { throw 'Record remap audit failed' }
    & py -3 -B tools/check_impact_dispatch.py
    if ($LASTEXITCODE) { throw 'Query publication and dispatch audit failed' }
    foreach ($sample in 'manual-ab1g39yx','manual-kbd7cnao','manual-w7tvoj7n') {
        Run-Suite api_parity @('-Zig',$Zig,'-Capture',"analysis\$sample")
    }
    & py -3 -B -m unittest discover -s tests
    if ($LASTEXITCODE) { throw 'Offline validator tests failed' }
    # validate_native already builds and runs the geometry differential suite.
    Write-Output 'PASS current headless subsystem regressions (local executable and private captures required)'
} finally {
    Pop-Location
}
