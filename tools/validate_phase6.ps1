param([string]$Zig = "$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe")
$ErrorActionPreference = 'Stop'

# The loader regenerates stage2.bin; several suites also refresh shared listings.
# Keep them serial and isolate dot-sourced EE interpreter state per process.
function Run-Suite([string]$Name, [string[]]$Options) {
    $script = Join-Path $PSScriptRoot "validate_$Name.ps1"
    & "$PSHOME\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File $script @Options
    if ($LASTEXITCODE) { throw "$Name failed with exit code $LASTEXITCODE" }
}

function Test-OptionalCapture([string]$optionalCaptureDir, [string]$Zig) {
    $optionalCapture = Split-Path -Leaf $optionalCaptureDir
    if (Test-Path -LiteralPath $optionalCaptureDir) {
        if (!(Test-Path -LiteralPath $optionalCaptureDir -PathType Container)) {
            throw "Optional capture $optionalCapture must be a directory"
        }
        foreach ($required in 'scene.csv','records.jsonl','descriptor_heads.jsonl') {
            $requiredPath = Join-Path $optionalCaptureDir $required
            if (-not (Test-Path -LiteralPath $requiredPath -PathType Leaf)) {
                throw "Optional capture $optionalCapture is missing $required"
            }
            if ((Get-Item -LiteralPath $requiredPath).Length -eq 0) {
                throw "Optional capture $optionalCapture has empty $required"
            }
        }

        $descriptorHeads = Join-Path $optionalCaptureDir 'descriptor_heads.jsonl'
        & py -3 -B tools/check_descriptor_alignment.py $optionalCaptureDir
        if ($LASTEXITCODE) { throw 'Optional capture descriptor alignment failed' }
        & py -3 -B tools/check_capture_timing.py $optionalCaptureDir
        if ($LASTEXITCODE) { throw 'Optional capture timing audit failed' }
        & py -3 -B tools/check_record_remaps.py $optionalCaptureDir
        if ($LASTEXITCODE) { throw 'Optional capture remap audit failed' }
        & py -3 -B tools/check_descriptor_heads.py --require-observed $descriptorHeads
        if ($LASTEXITCODE) { throw 'Optional capture descriptor-head audit failed' }
        Run-Suite api_parity @('-Zig',$Zig,'-Capture',$optionalCaptureDir)
        Write-Output "PASS optional manual capture $optionalCapture"
    } else {
        Write-Output "SKIP optional manual capture $optionalCapture ($optionalCaptureDir absent)"
    }
}

if ($MyInvocation.InvocationName -eq '.') { return }

Push-Location "$PSScriptRoot\.."
$previousZig = $env:ZIG
try {
    # Python body replay and its offline tests build the same C adapter.
    $env:ZIG = $Zig
    Run-Suite stage2 @()
    Run-Suite assets @('-Zig',$Zig,'-PrivateBoot')
    Run-Suite native @('-Zig',$Zig)
    Run-Suite partial_body @('-Arm64')
    Run-Suite runtime @('-Zig',$Zig,'-PrivateBoot')
    Run-Suite host_smoke @('-Zig',$Zig)
    & py -3 -B tools/check_capture_timing.py
    if ($LASTEXITCODE) { throw 'Capture timing audit failed' }
    & py -3 -B tools/check_record_remaps.py
    if ($LASTEXITCODE) { throw 'Record remap audit failed' }
    & py -3 -B tools/check_pair_consumer.py
    if ($LASTEXITCODE) { throw '0031A814/0031A898 pair-consumer replay failed' }
    & py -3 -B tools/check_impact_dispatch.py
    if ($LASTEXITCODE) { throw 'Query publication and dispatch audit failed' }
    foreach ($check in 'holder_dispatch','motion_impact') {
        & py -3 -B "tools/check_$check.py"
        if ($LASTEXITCODE) { throw "$check failed" }
    }
    $bodyCapture = Join-Path $PWD 'analysis\body-s7kb96z1'
    if (Test-Path -LiteralPath $bodyCapture) {
        & py -3 -B tools/check_body_state.py --verify-pool --arm64 $bodyCapture
        if ($LASTEXITCODE) { throw 'Pool constructor replay failed' }
    } else {
        Write-Output "SKIP optional pool constructor replay ($bodyCapture absent)"
    }
    $motionCapture = Join-Path $PWD 'analysis\physics-djsmsu7u'
    if (Test-Path -LiteralPath $motionCapture) {
        # Original failed rows 37/38 and the partial call 94..96 remain excluded.
        & py -3 -B tools/check_physics_capture.py $motionCapture --stops 1 36
        if ($LASTEXITCODE) { throw 'Loading binding verification failed' }
        & py -3 -B tools/check_motion_capture.py $motionCapture --stops 39 93 --arm64
        if ($LASTEXITCODE) { throw 'Embedded motion comparison failed' }
    } else {
        Write-Output "SKIP optional embedded motion replay ($motionCapture absent)"
    }
    $focused = Join-Path $PWD 'analysis\physics-isx4h8q1'
    if (Test-Path -LiteralPath $focused) {
        & py -3 -B tools/check_physics_capture.py $focused
        if ($LASTEXITCODE) { throw 'Focused debugger comparison failed' }
        & py -3 -B tools/check_motion_capture.py $focused --arm64
        if ($LASTEXITCODE) { throw 'Independent motion replay failed' }
    } else {
        Write-Output "SKIP optional focused motion replay ($focused absent)"
    }
    $replacement = Join-Path $PWD 'analysis\physics-3r62a2lx'
    if (Test-Path -LiteralPath $replacement) {
        & py -3 -B tools/check_physics_capture.py $replacement --stops 1 10 --walks
        if ($LASTEXITCODE) { throw 'Owner replacement comparison failed' }
    } else {
        Write-Output "SKIP optional owner replacement comparison ($replacement absent)"
    }
    foreach ($sample in 'manual-ab1g39yx','manual-kbd7cnao','manual-w7tvoj7n') {
        Run-Suite api_parity @('-Zig',$Zig,'-Capture',"analysis\$sample")
    }
    Test-OptionalCapture (Join-Path $PWD 'analysis\manual-tvyihc1q') $Zig

    & py -3 -B -m unittest discover -s tests
    if ($LASTEXITCODE) { throw 'Offline validator tests failed' }
    # validate_native already builds and runs the geometry differential suite.
    Write-Output 'PASS current headless subsystem regressions (local executable and private captures required)'
} finally {
    $env:ZIG = $previousZig
    Pop-Location
}
