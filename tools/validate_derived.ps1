$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\trace_game_loop.ps1"
if (!$exe) { $exe = "$PSScriptRoot\..\analysis\update-test.exe" }

function DPut([int]$address,[uint32]$value) {
    [BitConverter]::GetBytes($value).CopyTo($ram,$address)
}
function DFloatAt([int]$address,[single]$value) {
    [BitConverter]::GetBytes($value).CopyTo($ram,$address)
}
function DBits([uint32]$address) {
    '{0:X8}' -f [BitConverter]::ToUInt32($ram,$address)
}
function Init-Derived([int]$body,[int]$linearCount,[int]$angularCount) {
    $coupling = [single[]]@(0.1,0.13,0.16,0.19,0.22,0.25,0.28,0.31,0.34)
    $angularTerms = [single[]]@(0.2,0.22,0.24,0.26,0.28,0.30,0.32,0.34,0.36)
    $tensorTerms = [single[]]@(0.3,0.31,0.32,0.33,0.34,0.35,0.36,0.37,0.38)
    for ($i=0; $i -lt 0x220; $i+=4) { DPut ($body+$i) 0x3E000000 }
    DPut ($body+0x1a0) 1
    DPut ($body+0x1a4) 0
    DPut ($body+0x1a8) 0
    DPut ($body+0x1ac) 0x50c868
    DPut ($body+0x1c8) ([uint32]($linearCount -band 0xffffffffL))
    DPut ($body+0x1cc) ([uint32]($angularCount -band 0xffffffffL))
    DFloatAt ($body+0x04) 0.5
    DFloatAt ($body+0x08) 1.0
    DFloatAt ($body+0x0c) 2.0
    DFloatAt ($body+0x10) 3.0
    DFloatAt ($body+0x14) 1.0
    DFloatAt ($body+0x18) 0.5
    DFloatAt ($body+0x1c) 0.25
    DFloatAt ($body+0x20) 100
    DFloatAt ($body+0x24) 100
    foreach ($k in 0..2) {
        DFloatAt ($body+0x40+4*$k) (1.25+$k)
        DFloatAt ($body+0x4c+4*$k) (0.25+$k)
        DFloatAt ($body+0x84+4*$k) (4+$k)
        DFloatAt ($body+0xc0+4*$k) (0.5+$k)
    }
    $basis = @(1,0,0,0,1,0,0,0,1)
    foreach ($k in 0..8) {
        DFloatAt ($body+0x60+4*$k) $basis[$k]
        DFloatAt ($body+0x110+4*$k) $coupling[$k]
        DFloatAt ($body+0x140+4*$k) $angularTerms[$k]
        DFloatAt ($body+0x170+4*$k) $tensorTerms[$k]
    }
    foreach ($k in 0..5) {
        DFloatAt ($body+0x28+4*$k) (1+$k)
        DFloatAt ($body+0x90+4*$k) (0.5+$k)
        DFloatAt ($body+0xa8+4*$k) (0.25+$k)
    }
    DFloatAt ($body+0x1b0) 0.5
    DFloatAt ($body+0x1b4) -0.25
    DFloatAt ($body+0x1b8) 0.75
    DFloatAt ($body+0x1bc) -0.4
    DFloatAt ($body+0x1c0) 0.6
    DFloatAt ($body+0x1c4) 0.2
}
function Derived-Line([string]$prefix,[int]$body) {
    $line=$prefix
    foreach ($off in 0x28,0x2c,0x30,0x34,0x38,0x3c,0x40,0x44,0x48,0x4c,0x50,0x54) {
        $line += ' ' + (DBits ($body+$off))
    }
    return $line
}
function Invoke-Derived([int]$variant,[int]$linearCount,[int]$angularCount,[switch]$Complete) {
    $script:ram = New-Object byte[] 0x800000
    [Array]::Copy($image,0,$ram,0x100000,$image.Length)
    $body=0x2000
    Init-Derived $body $linearCount $angularCount
    if ($variant -ne 1) { DPut ($body+0x1a0) 0 }
    if ($variant -eq 2) {
        $basis=@(0.6,0.8,0,-0.8,0.6,0,0,0,1)
        foreach ($k in 0..8) { DFloatAt ($body+0x60+4*$k) $basis[$k] }
    }
    $r=New-Object long[] 32
    $f=New-Object single[] 32
    $r[4]=$body; $r[29]=0x7ff000; $f[12]=0.03125
    if ($Complete) {
        DPut ($body+0x1ac) 0x513d10
        DFloatAt ($body+0x24) 0.5
        foreach ($k in 0..2) { DFloatAt ($body+0xcc+4*$k) (($k+1)/32768.0) }
        $f[12]=1.0/4096
        $delta=@('00000000','00000000','00000000')
        $calls=@()
    }
    $pc=0x49bb30; $next=$pc+4
    $service=0
    $acc=[single]0; $condition=$false; $hi=0; $low=0
    for ($i=0; $i -lt 8000 -and $pc; $i++) {
        if ($pc -in 0x3efd88,0x3f0048,0x3ee8e8,0x3f0120,0x49b6c8) {
            if (!$Complete) { $service=$pc; break }
            if ($r[4] -ne $body) { throw 'Incorrect derived receiver' }
            $calls+=$pc
            if ($pc -eq 0x3ee8e8) {
                if ($r[5] -ne $r[29] -or $r[31] -ne 0x49c590) { throw 'Wrong rotation link' }
                $delta=@(foreach ($k in 0..2) { DBits ($r[5]+4*$k) })
            }
        }
        if ($pc -eq 0x49c2b0 -or $pc -eq 0x49c2c4) {
            $w=Word $pc
            $s=$r[($w -shr 21) -band 31]
            $imm=[int]($w -band 65535)
            if ($imm -ge 32768) { $imm-=65536 }
            $after=$next+4
            if ($s -le 0) { $after=$pc+4+4*$imm }
            else { $next+=4; $after+=4 }
            $pc=$next; $next=$after
            continue
        }
        if ($pc -eq 0x4bda70) {
            if ($Complete) { throw 'Unexpected callback' }
            $pc=$r[31]; $next=$pc+4
        } else {
            . $stepInstruction
        }
    }
    if ($Complete) {
        $order = if ($angularCount -gt 0) { @(0x3efd88,0x3ee8e8,0x3f0120) } else { @(0x3f0120) }
        if ($pc -or $r[29] -ne 0x7ff000 -or ($calls -join ',') -ne ($order -join ',')) {
            throw 'Unexpected angular service sequence or unbalanced stack'
        }
        $words = @(foreach ($k in 0..115) { DBits ($body+4*$k) })
        return (@($variant,$angularCount)+$delta+$words) -join ' '
    }
    if (!$service) { throw ('Derived trace did not reach a service for {0}/{1}' -f $linearCount,$angularCount) }
    Derived-Line ('{0} {1} {2} {3:X8}' -f $variant,$linearCount,$angularCount,$service) $body
}

$expected = @()
foreach ($variant in 0..2) {
    foreach ($linear in -1..3) {
        foreach ($angular in -1..3) {
            $expected += Invoke-Derived $variant $linear $angular
        }
    }
}
$actual=@(& $exe $bin derived)
if ($LASTEXITCODE) { throw "Native derived test failed: $LASTEXITCODE" }
if ($actual.Count -ne 75 -or $expected.Count -ne 75) { throw 'Incomplete derived trace' }
for ($i=0; $i -lt 75; $i++) {
    if ($expected[$i] -cne $actual[$i]) {
        throw "Derived trace mismatch: MIPS [$($expected[$i])] native [$($actual[$i])]"
    }
}
Write-Output 'PASS 75 derived fixtures: ordinary, solver and rotated ordinary; momentum, velocity and first service match'

$actual=@(& $exe $bin angular)
if ($LASTEXITCODE -or $actual.Count -ne 10) { throw 'Incomplete native angular replay' }
$ordinal=0
foreach ($variant in 0..1) {
    foreach ($angular in -1..3) {
        $expected=Invoke-Derived $variant 0 $angular -Complete
        if ($expected -cne $actual[$ordinal]) {
            $ee=$expected.Split(' ')
            $native=$actual[$ordinal].Split(' ')
            for ($k=0; $k -lt $ee.Count; $k++) {
                if ($ee[$k] -cne $native[$k]) {
                    throw "Angular mismatch $variant/$angular at field $k (body starts at 5): EE $($ee[$k]) native $($native[$k])"
                }
            }
            throw 'Angular length mismatch'
        }
        $ordinal++
    }
}
Write-Output 'PASS 10 angular continuations: projected displacement and 116 body words through reset'
