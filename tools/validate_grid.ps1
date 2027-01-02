# Invoked by validate_native.ps1. Share identical 64 KiB synthetic memory
# with the host build and the instruction interpreter. Stack is outside it.
function Half([int]$address,[uint16]$value) {
    [BitConverter]::GetBytes($value).CopyTo($ram,$address)
}
function FloatAt([int]$address,[single]$value) {
    [BitConverter]::GetBytes($value).CopyTo($ram,$address)
}
# Only the quadword and VU sequence inside 00283E28. Scalar prologue,
# output stores and return still execute in the shared interpreter.
$stepVector = {
    $w = Word $pc
    $vt = ($w -shr 16) -band 31
    $vs = ($w -shr 11) -band 31
    $vd = ($w -shr 6) -band 31
    $fn = $w -band 63
    switch ($w -shr 26) {
        30 {
            $base = ($r[4]+($w -band 65535)) -band -16
            if ($vt -eq 8) {
                $pair = New-Object byte[] 32
                $vf = New-Object single[] 128
                $vf[3] = 1
                $vac = New-Object single[] 4
            }
            [Array]::Copy($ram,[int]$base,$pair,16*($vt-8),16)
        }
        1 { $shiftBytes = ($r[4] -bxor ($w -band 15)) -band 15 }
        28 {
            if ($w -ne 0x71284ee8) { throw 'Expected QFSRV' }
            $q = New-Object byte[] 16
            [Array]::Copy($pair,[int]$shiftBytes,$q,0,16)
        }
        54 {
            $base = $r[5]+($w -band 65535)
            foreach ($lane in 0..3) { $vf[4*$vt+$lane] = [BitConverter]::ToSingle($ram,$base+4*$lane) }
        }
        18 {
            if ($w -eq 0x48a92000) {
                foreach ($lane in 0..3) { $vf[4*$vs+$lane] = [BitConverter]::ToSingle($q,4*$lane) }
                break
            }
            foreach ($lane in 0..2) {
                if (!($w -band (1 -shl (24-$lane)))) { continue }
                $a = $vf[4*$vs+$lane]
                $scalar = $vf[4*$vt+($fn -band 3)]
                if ($fn -le 3) { $vf[4*$vd+$lane] = $a+$scalar }
                elseif ($fn -eq 61 -and $vd -eq 12) { $vf[4*$vt+$lane] = $vf[4*$vs+$lane+1] }
                elseif ($fn -eq 63 -and $vd -eq 6) { $vac[$lane] = $a*$scalar }
                elseif ($fn -in 60,61 -and $vd -eq 2) { $vac[$lane] += [single]($a*$scalar) }
                elseif ($fn -eq 10) { $vf[4*$vd+$lane] = $vac[$lane]+[single]($a*$scalar) }
                else { throw "Unsupported vector operation at $pc" }
            }
        }
        62 { foreach ($lane in 0..3) { FloatAt ($r[29]+4*$lane) $vf[4*$vt+$lane] } }
        default { throw "Unsupported transform instruction at $pc" }
    }
    $pc = $next; $next += 4
}
function Grid-Case([single]$x,[single]$z,[int]$old,[int]$want,[string]$mode) {
    [Array]::Clear($ram,0,65536)
    Put 0x8084 0x5071c8
    Put 0x8034 0xa000
    Put 0x80e0 0x9000
    Half 0x80dc 12
    Half 0x8024 4
    foreach ($j in 0..11) {
        Half (0x9000+10*$j) 65535
        Half (0x9006+10*$j) 65535
    }
    Put 0x8008 0xb000
    Put 0x800c 0xb100
    Half 0x8004 8
    Put 0x8090 0xb200
    Put 0x8094 0xb300
    FloatAt 0x80bc 25
    FloatAt 0x80c4 25
    FloatAt 0x80d4 0.1
    Half 0x80ca 2
    Half 0x80ce 2
    Half (0x9000+10*$old) 1
    if ($old -eq 1) { Half 0x8098 1 } else { Half 0x8026 1 }
    Half 0xa2c0 65535
    Half 0xa2c2 65535
    Half 0xa2d0 $old
    Put 0xa2d4 0x8200
    Put 0x8200 0x8400
    Half 0x8204 7
    if ($mode -eq 'walk') {
        $ram[0x100] = if ($want -gt $old) { 2 } else { 1 }
        Put 0x8400 0x507150
        $ram[0x844a] = 1
        foreach ($k in 0..11) { FloatAt (0x8410+4*$k) ($k-6.25) }
    }
    FloatAt 0x8434 $x
    FloatAt 0x843c $z
    if ($mode -eq 'radius') {
        Put 0x8404 0x8600
        Put 0x860c 0x8800
        FloatAt 0x8838 2
        FloatAt 0x8410 1
        FloatAt 0x8420 1
        FloatAt 0x8430 1
        FloatAt 0x8820 4
        FloatAt 0x8828 -3
        FloatAt 0x8434 ($x-4)
        FloatAt 0x843c ($z+3)
    }
    if ($mode -eq 'secondary') { $ram[0x8001] = 1 }
    if ($mode -eq 'marked') { $ram[0xb300] = 2 }
    if ($mode -eq 'middle') {
        Half (0x9000+10*$old) 0
        Half 0xa000 1
        Half 0xa002 65535
        Half 0xa580 65535
        Half 0xa582 1
        Half 0xa2c2 0
        Half 0xa2c0 2
        Half 0x8026 3
    }
    if ($mode -in 'middle','secondary','occupied') {
        $head = 0x9000+10*$want
        if ($mode -eq 'secondary') { $head += 6 }
        Half $head 3
        Half 0xa842 65535
    }
    $initial.Write($ram,0,65536)
    $r = New-Object long[] 32
    $f = New-Object single[] 32
    $r[4] = 0x8000; $r[5] = 0xa2c0; $r[29] = 0x7ff000
    $pc = 0x2bc400; $next = $pc+4
    if ($mode -eq 'walk') { $pc = 0x2b2f48; $next = $pc+4 }
    for ($i=0; $i -lt 1800 -and $pc; $i++) {
        if ($pc -ge 0x283e30 -and $pc -le 0x283e7c) {
            . $stepVector
        } else { . $stepInstruction }
    }
    $got = [BitConverter]::ToUInt16($ram,0xa2d0)
    if ($pc -or $r[29] -ne 0x7ff000 -or $got -ne $want) {
        throw "Grid $mode ($x,$z) returned cell $got expected $want at PC $pc"
    }
    $reference.Write($ram,0,65536)
}

$initial = New-Object IO.MemoryStream
$reference = New-Object IO.MemoryStream
Grid-Case 0 0 3 3 unchanged
Grid-Case 10 20 3 8 middle
Grid-Case 25 25 3 11 occupied
Grid-Case 9.99 10 3 4 secondary
Grid-Case -1 0 3 1 occupied
Grid-Case 2 3 1 3 marked
Grid-Case 27 10 3 10 radius
Grid-Case 28 10 3 1 radius
Grid-Case -1 11 3 4 radius
Grid-Case 4 26 1 1 unchanged
Grid-Case 12 23 3 8 walk
Grid-Case 32 0 3 1 walk
function Transform-Case {
    [Array]::Clear($ram,0,65536)
    $ram[0x100] = 6
    $values = @(2,-1,3,4,0.5,-2,-3,7,1,6,-5,9)
    foreach ($k in 0..11) { FloatAt (0x8410+4*$k) $values[$k] }
    FloatAt 0x8824 2
    FloatAt 0x8828 -3
    FloatAt 0x882c 0.5
    $initial.Write($ram,0,65536)
    $r = New-Object long[] 32
    $f = New-Object single[] 32
    $r[4]=0x8804; $r[5]=0x8410; $r[6]=0x8900; $r[29]=0x7ff000
    $pc=0x283e28; $next=$pc+4
    for ($i=0; $i -lt 32 -and $pc; $i++) {
        if ($pc -ge 0x283e30 -and $pc -le 0x283e7c) { . $stepVector }
        else { . $stepInstruction }
    }
    if ($pc -or $r[29] -ne 0x7ff000 -or [BitConverter]::ToSingle($ram,0x8900) -ne -3.5 -or
        [BitConverter]::ToSingle($ram,0x8904) -ne -5 -or [BitConverter]::ToSingle($ram,0x8908) -ne 21.5) {
        throw 'Unexpected packed transform'
    }
    $reference.Write($ram,0,65536)
}
Transform-Case
function Body-Case([single]$offset, [string]$mode='ordinary') {
    [Array]::Clear($ram,0,65536)
    $ram[0x100] = 5
    FloatAt 0x104 0.03125
    FloatAt 0x4f7df0 0.03125
    $body = 0xa380
    $holder = 0xa2e0
    Put ($holder+0x8c) 0x507508
    Put ($holder+12) $body
    Put ($holder+16) ($body+96)
    Put ($body+0x1ac) 0x50c868
    FloatAt ($body+0x1a4) $offset
    $ram[$body+0x108] = 1
    FloatAt $body 2
    FloatAt ($body+4) 0.5
    FloatAt ($body+0x20) 100
    FloatAt ($body+0x24) 100
    foreach ($k in 0..2) {
        FloatAt ($body+8+4*$k) (1 -shl $k)
        FloatAt ($body+0x14+4*$k) (1.0/(1 -shl $k))
        FloatAt ($body+0xc0+4*$k) ($k-0.25)
        FloatAt ($body+0x84+4*$k) (10-$k)
    }
    $basis = @(0,1,0,-1,0,0,0,0,1)
    if ($mode -eq 'solver-rotated') { $basis = @(0.6,0.8,0,-0.8,0.6,0,0,0,1) }
    foreach ($k in 0..8) { FloatAt ($body+0x60+4*$k) $basis[$k] }
    foreach ($k in 0..35) { FloatAt ($body+0x110+4*$k) ($k+1) }
    if ($mode -eq 'capped') {
        FloatAt ($body+0x20) 0.5
        FloatAt ($body+0x24) 0.25
    }
    $maintenance = $mode -like 'periodic*'
    $alternative = $mode -like 'solver*'
    $seed = 0xdeadbeefL
    Put 0x12c $seed
    Put 0x770d30 $seed
    if ($maintenance) { Put ($body+0x1a8) 512 }
    if ($mode -eq 'periodic-zero') { [Array]::Clear($ram,($body+0x60),36) }
    if ($mode -eq 'periodic-tiny') { FloatAt ($body+0x6c) -0.0001 }
    if ($mode -eq 'boundary') { Put ($body+0x1a8) 511 }
    if ($mode -eq 'large') { FloatAt ($body+0xcc) 2.25 }
    if ($alternative) {
        $ram[$body+0x1a0] = 1
        foreach ($k in 0..2) {
            FloatAt ($body+0x40+4*$k) ($k+0.125)
            FloatAt ($body+0x4c+4*$k) ($k+0.25)
        }
        if ($mode -eq 'solver-rotated') {
            foreach ($k in 0..35) { FloatAt ($body+0x110+4*$k) ((($k*17)%23)-10.125) }
        }
        if ($mode -like 'solver-rank*') {
            [Array]::Clear($ram,($body+0x110),144)
            # Cancel the rotated diagonal inertia, then set the desired system.
            $system = switch ($mode) {
                'solver-rank2' { @(1,2,3,4,0,2,5,2,5) }
                'solver-rank2b' { @(0,0,0,0,2,1,0,3,-4) }
                'solver-rank2c' { @(4,0,3,0,0,0,1,0,2) }
                'solver-rank1' { @(1,2,-3,2,4,-6,3,6,-9) }
                'solver-rank1b' { @(0,1,0,0,2,0,0,-1,0) }
                'solver-rank0' { @(0,0,0,0,0,0,0,0,0) }
            }
            $tensor = @(2,0,0,0,1,0,0,0,4)
            foreach ($k in 0..8) { FloatAt ($body+0x170+4*$k) (64*($system[$k]-$tensor[$k])) }
        }
        if ($mode -eq 'solver-singular') {
            [Array]::Clear($ram,($body+0x110),36)
            FloatAt ($body+0x110) -128
        }
    }
    foreach ($k in 0..5) {
        if ($mode -ne 'small') {
            FloatAt ($body+0x28+4*$k) ($k+1)
            FloatAt ($body+0xa8+4*$k) ($k-2.25)
        }
        FloatAt ($body+0x90+4*$k) ($k-3)
        $pending = if ($mode -eq 'small') { 0.125 } else { $k+0.125 }
        FloatAt ($body+0xf0+4*$k) $pending
        FloatAt ($body+0xd8+4*$k) ($k+2)
    }
    # Native fixture begins at the body method, outside the holder wrapper.
    $initial.Write($ram,0,65536)
    $ram[$holder+0x8a] = 1
    $r = New-Object long[] 32
    $f = New-Object single[] 32
    $r[4] = $holder; $r[29] = 0x7ff000
    $pc = Word 0x507514; $next = $pc+4
    $calls = 0; $entered = 0; $solver = 0; $caps = 0
    $maintained = 0
    $rank = -1; $inverseRejected = $false
    for ($i=0; $i -lt 5000 -and $pc; $i++) {
        if ($pc -eq 0x3edd08) {
            if ($r[4] -ne $body -or $f[12] -ne 0.03125) { throw 'Body arguments differ' }
            $entered++
        }
        if ($pc -eq 0x3ede40) {
            $calls++
            Put 0x108 $r[4]
            FloatAt 0x10c $f[12]
            [Array]::Copy($ram,[int]($r[4]+0x90),$ram,0x110,24)
        }
        if ($pc -eq 0x4bda70) { Put 0x128 $pc }
        if ($pc -in 0x3f00bc,0x3efec4) { $caps++ }
        if ($pc -eq 0x3ee3e0) {
            $solver++
            if ($r[4] -ne $body -or $f[12] -ne 0.015625) { throw 'Solver arguments differ' }
        }
        if ($pc -eq 0x3ed778) { $maintained++ }
        if ($pc -eq 0x1475d0) { $inverseRejected = $true }
        if ($pc -eq 0x1485c0) { $rank = 0 }
        if ($pc -eq 0x148d3c) { $rank = 1 }
        if ($pc -eq 0x148ab4) { $rank = 2 }
        if ($pc -eq 0x14893c) { $rank = 3 }
        . $stepInstruction
    }
    [Array]::Copy($ram,0x770d30,$ram,0x12c,4)
    $expectedRank = if ($mode -match '^solver-rank(\d)') { [int]$Matches[1] } elseif ($alternative) { 3 } else { -1 }
    if ($rank -ne $expectedRank -or $inverseRejected -ne ($mode -eq 'solver-singular')) {
        throw "Unexpected solver path for $mode (rank=$rank, inverse rejected=$inverseRejected)"
    }
    if ($pc -or $entered -ne 1 -or $ram[$holder+0x8a] -or $r[29] -ne 0x7ff000 -or $calls -ne [int]($offset -lt 0.03125)) {
        throw "Unexpected holder timing path with offset $offset"
    }
    if ($solver -ne [int]$alternative -or $caps -ne (2*[int]($mode -eq 'capped')) -or
        [bool]$ram[0x128] -ne ($calls -and $mode -notin 'small','periodic-zero') -or
        $maintained -ne [int]$maintenance) {
        throw "Unexpected integration branches for $mode with offset $offset"
    }
    $reference.Write($ram,0,65536)
}
Body-Case 0.015625
Body-Case 0.015625 capped
Body-Case 0.015625 solver
Body-Case 0.015625 solver-rotated
Body-Case 0.015625 solver-singular
Body-Case 0.015625 solver-rank2
Body-Case 0.015625 solver-rank2b
Body-Case 0.015625 solver-rank2c
Body-Case 0.015625 solver-rank1
Body-Case 0.015625 solver-rank1b
Body-Case 0.015625 solver-rank0
Body-Case 0.015625 small
Body-Case 0.015625 periodic
Body-Case 0.015625 periodic-zero
Body-Case 0.015625 periodic-tiny
Body-Case 0.015625 boundary
Body-Case 0.015625 large
Body-Case 0.03125
Body-Case 0.0625
. "$PSScriptRoot\validate_lifecycle.ps1"
$inputFile = "$dir\grid-input.bin"
$outputFile = "$dir\grid-output.bin"
[IO.File]::WriteAllBytes($inputFile,$initial.ToArray())
& $exe $bin $inputFile $outputFile
if ($LASTEXITCODE) { throw "Native grid failed: $LASTEXITCODE" }
$native = [IO.File]::ReadAllBytes($outputFile)
$ref = $reference.ToArray()
if ($native.Length -ne $ref.Length) { throw 'Grid output size mismatch' }
for ($i=0; $i -lt $ref.Length; $i++) {
    if ($native[$i] -ne $ref[$i]) {
        throw ('Grid case {0}, address {1:X4}: C={2:X2} guest={3:X2}' -f (1+($i -shr 16)),($i -band 65535),$native[$i],$ref[$i])
    }
}
if ($ref.Length -ne 41*65536) { throw 'Expected 41 memory fixtures' }
Write-Output 'PASS 12 grid, 1 transform, 19 body, 4 lifecycle and 5 motion scheduler cases; synthetic memory matches'
