# Differential constructor and multi-frame tests. Use nonzero padding to
# detect accidental whole-object clears and compare every byte after replay.
# This file is normally dot-sourced by validate_native.ps1; bootstrap that
# fixture when invoked directly so the documented validation command is usable.
if (!$ram -or !$exe -or !$stepInstruction -or !$image) {
    & "$PSScriptRoot\validate_native.ps1"
    if ($LASTEXITCODE) { throw 'Lifecycle fixture bootstrap through validate_native.ps1 failed.' }
    return
}
function Run-Method([int]$pc,[int]$a0,[int]$a1=0,[int]$a2=0,[switch]$ReturnV0) {
    $r=New-Object long[] 32
    $f=New-Object single[] 32
    $r[4]=$a0; $r[5]=$a1; $r[6]=$a2; $r[29]=0x7ff000
    $next=$pc+4
    for ($i=0; $i -lt 4000 -and $pc; $i++) {
        if ($pc -eq 0x3ede40) {
            Put 0x108 $r[4]
            FloatAt 0x10c $f[12]
            [Array]::Copy($ram,[int]($r[4]+0x90),$ram,0x110,24)
        }
        if ($pc -eq 0x4bda70) { Put 0x128 $pc }
        if ($pc -ge 0x283e30 -and $pc -le 0x283e7c) { . $stepVector }
        else { . $stepInstruction }
    }
    if ($pc -or $r[29] -ne 0x7ff000) { throw ('Lifecycle stopped at {0:X8}' -f $pc) }
    if ($ReturnV0) { return $r[2] }
}
function Life-Case([int]$shape,[int]$frames) {
    [Array]::Clear($ram,0,65536)
    $ram[0x100]=7; $ram[0x101]=$shape; $ram[0x102]=$frames
    FloatAt 0x4f7df0 0.015625
    foreach ($j in 0x8400..0x8483 + 0xa2e0..0xa52f) { $ram[$j]=0x5a }
    Put 0x8034 0xa000
    Put 0x80e0 0x9000
    Half 0x9000 1
    Half 0xa2c0 2
    Half 0xa2c2 65535
    Half 0xa582 1
    $pose=@(0,1,0,-1,0,0,0,0,1,3,4,5)
    foreach ($j in 0..11) { FloatAt (0x8410+4*$j) $pose[$j] }
    Put 0x860c 0x8800
    $ram[0x8807]=1
    FloatAt 0x882c 1.5
    FloatAt 0x8830 -0.5
    FloatAt 0x8834 0.25
    foreach ($j in 0..3) {
        [byte[]]$packet=@(0,@(0x41,0x73,0x79,0)[$j],(254-$j),191)+(4..19)
        $packet.CopyTo($ram,(0x200+20*$j))
    }
    $initial.Write($ram,0,65536)
    Run-Method 0x2b2db0 0x8400
    Run-Method 0x3ed3b8 0xa380
    Run-Method 0x2b9b08 0x8000
    foreach ($node in 0x6100,0x6200,0x6300) { Run-Method 0x1827c8 0x6000 $node }
    if ($shape) { Put 0x8404 0x8600 }
    Run-Method 0x2b69d8 0xa2e0
    Run-Method 0x2b6a40 0xa2e0 0x8400 0xa380
    FloatAt 0xa440 0.25
    FloatAt 0xa428 1
    FloatAt 0xa43c 0.5
    for ($j=0; $j -lt $frames; $j++) {
        $r=New-Object long[] 32
        $r[16]=0x7000; $r[17]=0x73be80; $r[18]=0x740000; $r[2]=[int]($j -ne 3)
        [Array]::Copy($ram,(0x200+20*$j),$ram,0x73be80,20)
        $pc=0x14320c; $next=$pc+4
        for ($i=0; $i -lt 180 -and $pc -ne 0x143370; $i++) {
            if ($pc -in 0x1432c4,0x1432c8) { $pc=0x143354; $next=$pc+4 }
            . $stepInstruction
        }
        if ($pc -ne 0x143370) { throw 'Pad replay exceeded instruction budget' }
        Run-Method 0x2b7030 0xa2e0
    }
    $reference.Write($ram,0,65536)
}
Life-Case 0 0
Life-Case 0 1
Life-Case 1 1
Life-Case 1 4

# Test the independent body scheduler, stopping at the first instruction
# after its physics region. Substitute only the spatial query/effect services.
function Motion-Case([int]$mode) {
    [Array]::Clear($ram,0,65536)
    $ram[0x100]=8; $ram[0x101]=$mode
    Put 0x4000 0x50e950
    Put 0x4350 ([int]($mode -ne 0))
    Put 0x4120 0x5000
    Half 0x4124 (3*[int]($mode -ge 3))
    $ram[0x437c]=[int]($mode -eq 1)
    FloatAt 0x4368 0.125
    FloatAt 0x436c 0.25
    FloatAt 0x4374 5
    FloatAt 0x4f7df0 0.015625
    Put 0x4f80ac 0x8000
    Put 0x8084 0x5071c8
    foreach ($j in 0..2) {
        $p=0x6000+0x300*$j
        Put (0x5000+4*$j) $p
        $ram[$p+0x280]=[int]($j -ne 1)
        FloatAt (0x280+4*$j) ($j+9)
        FloatAt ($p+0x24) ($j+4)
    }
    foreach ($p in 0x4130,0x6040,0x6340,0x6640) {
        Run-Method 0x3ed3b8 $p
        FloatAt ($p+0x60) 0
        FloatAt ($p+0x64) 1
        FloatAt ($p+0x6c) -1
        FloatAt ($p+0x70) 0
        foreach ($j in 0..2) {
            FloatAt ($p+0x40+4*$j) ($j+1.25)
            FloatAt ($p+0x4c+4*$j) ($j-0.125)
            FloatAt ($p+0x84+4*$j) (($p/256)+$j)
        }
    }
    $initial.Write($ram,0,65536)
    $r=New-Object long[] 32
    $f=New-Object single[] 32
    $r[19]=0x4000; $r[29]=0x7ff000
    $pc=0x468b6c; $next=$pc+4
    $left=3
    for ($i=0; $i -lt 6000 -and $pc -notin 0x468f54,0x4692f4; $i++) {
        if ($pc -eq 0x468d48 -or $pc -eq 0x468b84) { $left-- }
        if ($pc -eq 0x3ede40) {
            Put 0x108 $r[4]
            FloatAt 0x10c $f[12]
            [Array]::Copy($ram,[int]($r[4]+0x90),$ram,0x110,24)
        }
        if ($pc -eq 0x4bda70) { Put 0x128 $pc }
        if ($pc -eq 0x2bf168) {
            if ($r[4] -ne 0x8000 -or $r[8] -ne 0x110f -or $r[10] -ne 15) { throw 'Motion query arguments' }
            $idx=$ram[0x130]
            [Array]::Copy($ram,[int]($r[5]+4),$ram,(0x200+24*$idx),24)
            [Array]::Copy($ram,0x280,$ram,[int]($r[6]+4),12)
            $r[2]=[int]($mode -eq 4 -and !$idx)
            $ram[0x130]++
            $pc=$r[31]; $next=$pc+4
        } elseif ($pc -eq 0x340eb8) {
            [Array]::Copy($ram,[int]($r[29]+84),$ram,0x250,12)
            $pc=0x468e5c; $next=$pc+4
        } elseif ($pc -eq 0x3818f8) {
            [Array]::Copy($ram,[int]$r[4],$ram,0x240,12)
            $pc=$r[31]; $next=$pc+4
        } else { . $stepInstruction }
    }
    if ($i -ge 6000 -or $r[29] -ne 0x7ff000 -or $ram[0x130] -ne (2*[int]($mode -ge 3))) {
        throw "Motion mode $mode did not finish as expected"
    }
    Put 0x134 $left
    $reference.Write($ram,0,65536)
}
foreach ($mode in 0..4) { Motion-Case $mode }
