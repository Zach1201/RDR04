# Uses the entry fixture's record (group 33, key 7), registry and pose.
# The entry activation iteration supplies an allocation and matrix results.
function Run-OwnerSetup {
    $r=New-Object long[] 32
    $f=New-Object single[] 32
    $r[17]=0x6000; $r[29]=0x7ff000
    [Array]::Copy($ram,0x6180,$ram,0x7ff000,32)
    $pc=0x46d69c; $next=$pc+4
    # The null-object branch loads s0 in its delay slot and skips 0046D764.
    for ($i=0; $i -lt 2500 -and $pc -ne 0x46d768; $i++) {
        if ($pc -in 0x219e70,0x2b69d8,0x2b9dc8,0x2bb738,0x2b7030) {
            throw ('Unexpected owner setup call {0:X8}' -f $pc)
        }
        . $stepInstruction
    }
    if ($pc -ne 0x46d768 -or $r[29] -ne 0x7ff000) { throw 'Owner setup did not return' }
}

function Run-OwnerLink {
    # 004539EC..00453A40. Skip array growth and stop before freeing the name.
    $r=New-Object long[] 32
    $r[18]=0x3000; $r[19]=4; $r[22]=0x380; $r[23]=1; $r[29]=0x7ff000
    $pc=0x4539ec; $next=$pc+4
    $calls=New-Object 'System.Collections.Generic.List[string]'
    for ($i=0; $i -lt 1000 -and $pc -ne 0x453a44; $i++) {
        if ($pc -in 0x248820,0x2486d0,0x25f768,0x4d8808,0x219e70,0x25b078) {
            $calls.Add(('{0:X8}' -f $pc))
        }
        if ($pc -eq 0x219e70) {
            if ($r[4] -ne 20) { throw 'Wrong callback allocation size' }
            $r[2]=0x7400; $pc=$r[31]; $next=$pc+4
        } else { . $stepInstruction }
    }
    $expected='00248820,002486D0,0025F768,0025F768,004D8808,00219E70,0025B078'
    if ($pc -ne 0x453a44 -or $r[29] -ne 0x7ff000 -or ($calls -join ',') -cne $expected) {
        throw "Unexpected owner lookup order: $calls"
    }
}

function Run-EntryActivation {
    # Second owner in the second 0x380-byte entry. Begin after the first
    # iteration's loop-back delay slot, with s2=fp*0x380 and v1=[s3+D4].
    $r=New-Object long[] 32
    $f=New-Object single[] 32
    $r[3]=0x4000; $r[17]=1; $r[18]=0x380; $r[19]=0x3000
    $r[20]=1; $r[29]=0x7ff000; $r[30]=1
    $pc=0x454318; $next=$pc+4
    $calls=New-Object 'System.Collections.Generic.List[string]'
    for ($i=0; $i -lt 5000 -and $pc -ne 0x4543b0; $i++) {
        if ($pc -in 0x46d7b8,0x219e70,0x190908,0x147730,0x144850,0x1909a0,0x39a158,
                     0x454358,0x46d5e0,0x191520,0x46d780,0x2b3198,0x2b7030) {
            $calls.Add(('{0:X8}' -f $pc))
        }
        if ($pc -eq 0x46d7b8 -and ($r[4] -ne 0x6000 -or $r[5] -ne 0x5100)) {
            throw 'Unexpected owner or source matrix'
        }
        if ($pc -eq 0x219e70) {
            if ($r[4] -ne 128) { throw 'Unexpected owner allocation' }
            $r[2]=0x7200
        } elseif ($pc -eq 0x147730) {
            # The next call's entire output is provided, so the intermediate
            # scratch result isn't used. Check the original input copy.
            if ($r[4] -ne 0x7fefa0) { throw 'Unexpected owner matrix scratch' }
            for ($k=0; $k -lt 48; $k++) {
                if ($ram[0x5100+$k] -ne $ram[0x7fefa0+$k]) { throw 'Wrong pose copy' }
            }
        } elseif ($pc -eq 0x144850) {
            if ($r[4] -ne 0x6060 -or $r[5] -ne 0x6060 -or $r[6] -ne 0x7fefa0) {
                throw 'Unexpected pose operands'
            }
            [Array]::Copy($ram,0x5200,$ram,0x6060,48)
        } elseif ($pc -ge 0x283e30 -and $pc -le 0x283e7c) {
            . $stepVector
            continue
        } else {
            . $stepInstruction
            continue
        }
        $pc=$r[31]; $next=$pc+4
    }
    $order='0046D7B8,00219E70,00190908,00147730,00144850,001909A0,0039A158,00454358,'+
           '0046D5E0,00191520,0046D780,002B3198,0046D780,002B3198'
    if ($pc -ne 0x4543b0 -or $r[29] -ne 0x7ff000 -or ($calls -join ',') -cne $order) {
        throw "Unexpected activation sequence: $calls"
    }
}

function Run-OwnerMotion {
    # Compare both dispatch sites, stopping before either service executes.
    foreach ($start in 0x456fa4,0x457378) {
        $r=New-Object long[] 32
        $f=New-Object single[] 32
        $r[16]=1; $r[29]=0x7ff000
        if ($start -eq 0x456fa4) { $r[18]=0x4380 }
        else { $r[17]=0x4380; $r[18]=0x4f0000 }
        $pc=$start; $next=$pc+4
        for ($i=0; $i -lt 32 -and $pc -notin 0x191008,0x190a28; $i++) {
            . $stepInstruction
        }
        if ($pc -notin 0x191008,0x190a28 -or $r[4] -ne 0x7200) { throw 'Unexpected owner service' }
        $arg=if ($pc -eq 0x191008) { $r[5] }
             else { [BitConverter]::ToUInt32([BitConverter]::GetBytes($f[12]),0) }
        if ($start -eq 0x456fa4) {
            Put 0x130 $pc
            Put 0x134 $r[4]
            Put 0x138 $arg
        } elseif ($pc -ne [BitConverter]::ToUInt32($ram,0x130) -or
                  $arg -ne [BitConverter]::ToUInt32($ram,0x138)) { throw 'Owner services disagree' }
    }
}

function Placement-Case($mode,$action) {
    [Array]::Copy($placementBase,0,$ram,0,65536)
    $ram[0x102]=0; $ram[0x103]=$action
    Put 0x4f80ac 0x8000
    Put 0x4f7d34 0x6200
    Put 0x4f7e0c 15070
    Put 0x6000 0x50ea80
    Put 0x60c0 0
    Put 0x60c4 7
    Put 0x60c8 0x8400
    Put 0x6160 0x7400
    Put 0x6178 0x12345678
    $ram[0x6168]=1
    Put 0x8444 15070
    if ($mode -in 'park-middle','grid-same','restore-double','entry-middle') {
        # 0 -> 1 -> 2, forcing a real unlink even for same-cell insertion.
        Half 0x944a 0
        Half 0x8026 3
        Put 0xa000 0xffff0001L
        Half 0xa010 33
        Put 0xa2c0 2
        Put 0xa580 0x0001ffff
        Half 0xa590 33
    }
    if ($mode -in 'park-middle','park-again','outside') {
        Half 0x930a 3
        Put 0xa840 0xffffffffL
        Half 0xa850 1
        Half 0x8098 1
    }
    if ($mode -in 'park-again','restore','restore-alt','activate','activate-null','outside-again',
                  'activate-bound','entry-owner','entry-alt','entry-outside') {
        Run-Method 0x2b3150 0x8000 7
    }
    if ($mode -in 'restore','grid-other','secondary-grid','restore-alt') {
        FloatAt 0x8434 42
        FloatAt 0x843c 42
    }
    if ($mode -in 'secondary-grid','secondary-park') {
        $ram[0x9007]=5
        Half 0x944a 65535
        Half 0x9450 1
        Half 0x8026 0
        Half 0x808c 1
    }
    if ($mode -eq 'restore-alt') { $ram[0x8001]=1 }
    if ($mode -in 'outside','outside-again') { FloatAt 0x8434 200 }
    if ($mode -eq 'grid-other') {
        Half 0x94ae 3
        Put 0xa840 0xffffffffL
        Half 0xa850 43
        Half 0x8026 2
        $ram[0x9900]=2
        Half 0x808e 1
        Half 0x9800 1
        Put 0x8444 15069
    }
    if ($mode -eq 'activate-null') { Put 0x6160 0 }
    if ($mode -eq 'sentinel') { Put 0x60c4 65535; Put 0x60c8 0 }
    if ($mode -eq 'setup-off') { $ram[0x65c8]=0 }
    if ($mode -eq 'setup-miss') { Put 0x6180 0x646362 }
    if ($mode -eq 'setup-external') {
        Put 0xa2d4 0x8600
        Put 0x8600 0x8400
        Half 0x8604 7
        Put 0x868c 0x507198
    }
    if ($mode -in 'wrap','park-wrap') { Put 0x4f7e0c 0xffffffffL; Put 0x114 0xffffffffL }
    if ($mode -eq 'activate-bound' -or $action -in 8,11) {
        foreach ($j in 0x7200..0x727f) { $ram[$j]=0x5a }
        [Array]::Copy($ram,0x6060,$ram,0x5100,48)
        [Array]::Copy($ram,0x6060,$ram,0x5200,48)
        FloatAt 0x5224 51
        FloatAt 0x5228 -3
        Put 0x5208 0x80000000L
    }
    if ($mode -eq 'activate-bound') {
        Put 0x60c0 0x7200
        Put 0x7200 0x6060
        [Array]::Copy($ram,0x5200,$ram,0x7210,48)
        Put 0x725c 0x8400
    }
    if ($action -in 8,10,11) {
        Put 0x3000 0x50e298
        Put 0x30d4 0x4000
        Put 0x3118 2
        Put 0x4388 0x5100
        Put 0x440c 0x5000
        Half 0x4410 2
        Put 0x5004 0x6000
        Put 0x11c 0x7200
        FloatAt 0x6174 0.75
        FloatAt 0x6180 0.25
        foreach ($j in 0x60e0..0x610b) { $ram[$j]=0x5a }
        if ($mode -eq 'entry-alt') { $ram[0x8001]=1 }
        if ($mode -eq 'entry-outside') { FloatAt 0x8434 200 }
        if ($mode -eq 'entry-middle') {
            # The first restoration must prepend to another occupied group.
            FloatAt 0x8434 42
            FloatAt 0x843c 42
            Half 0x94ae 3
            Put 0xa840 0xffffffffL
            Half 0xa850 43
            Half 0x8026 4
        }
    }
    if ($action -in 10,11) {
        Put 0x4404 0x5300
        Half 0x4408 2
        Put 0x5304 0x5400
        Put 0x5400 0x636261
        Put 0x5004 0
        Put 0x624c 0x5500
        Half 0x6250 3
        Put 0x5500 0x5600
        Put 0x5504 0x6000
        Put 0x5508 0x5800
        Put 0x561c 0x626261
        Put 0x601c 0x636261
        Put 0x581c 0x636261
        Put 0x6160 0
        Put 0x6164 0
        Put 0x12c 0x7400
        foreach ($j in 0x7400..0x7413) { $ram[$j]=0x5a }
        if ($action -eq 11) { Run-Method 0x2b3150 0x8000 7 }
    }
    if ($action -in 9,11) {
        FloatAt 0x4f7df0 0.125
        FloatAt 0x120 0.125
        Put 0x79eea4 2
        Put 0x124 2
        Put 0x79eea8 0xd000
        Put 0x128 0xd000
        $ram[0x600c]=[byte]($action -eq 9 -and $mode -ne 'tick-disabled')
        Put 0x6014 1
        FloatAt 0x6018 0.375
        if ($mode -eq 'tick-empty') { Put 0x60c8 0 }
        if ($mode -eq 'tick-full') { Put 0xd658 200 }
        if ($mode -in 'tick-motion','tick-disabled') {
            Put 0x60b8 0x7300
            FloatAt 0x7300 2
            FloatAt 0x7304 -4
            FloatAt 0x7308 10
            FloatAt 0x730c 3
            Put 0xd658 199
        }
    }
    if ($action -eq 12) {
        # Reuse the end of link-activate-tick. Force only the alternate
        # fixture's +168 selector; the original callback is not executed.
        [Array]::Copy($linkedOwner,0,$ram,0,65536)
        $ram[0x103]=$action
        if ($mode -eq 'motion-delta') { $ram[0x6168]=1 }
        FloatAt 0x4f7df0 0.125
    }
    $placementInput.Write($ram,0,65536)
    switch ($action) {
        1 { Run-Method 0x2b3150 0x8000 7 }
        2 { Run-Method 0x2b3198 0x8000 7 }
        3 { Run-OwnerSetup }
        4 { Run-Method 0x46d780 0x6000 }
        5 { Run-Method 0x46d5e0 0x6000 }
        6 { Run-OwnerSetup; Run-Method 0x46d5e0 0x6000 }
        7 { Run-Method 0x46d5e0 0x6000; Run-Method 0x46d780 0x6000 }
        8 { Run-EntryActivation }
        9 { Run-Method 0x46d958 0x6000 }
        10 { Run-OwnerLink }
        # Host-selected sequence of three separate original instruction ranges.
        11 { Run-OwnerLink; Run-EntryActivation; Run-Method 0x46d958 0x6000 }
        12 { Run-OwnerMotion }
        default { throw "Unknown placement action $action" }
    }
    # Store only the predicate result in the reserved fixture header.
    $ram[0x104]=Run-Method 0x2b2e68 0x8400 -ReturnV0
    $placementExpected.Write($ram,0,65536)
    if ($mode -eq 'secondary-park') {
        if ($ram[0x9007] -ne 5 -or [BitConverter]::ToUInt16($ram,0x930a) -ne 1) {
            throw 'Unexpected secondary group-one publication'
        }
        # A naive second call leaves a stale primary head: tag 5 removes
        # from header +6 while the parked record was inserted at +0.
        Run-Method 0x2b3198 0x8000 7
        if ([BitConverter]::ToUInt16($ram,0x930a) -ne 1 -or
            [BitConverter]::ToUInt16($ram,0x944a) -ne 1) { throw 'Secondary guard evidence changed' }
    }
}

$placementInput=New-Object IO.MemoryStream
$placementExpected=New-Object IO.MemoryStream
Placement-Case park-middle 1
Placement-Case park-again 1
Placement-Case grid-same 2
Placement-Case grid-other 2
Placement-Case secondary-grid 2
Placement-Case outside 2
Placement-Case outside-again 2
Placement-Case setup 3
Placement-Case setup-external 3
Placement-Case setup-off 3
Placement-Case setup-miss 3
Placement-Case restore 4
Placement-Case restore-alt 4
Placement-Case sentinel 4
Placement-Case activate 5
Placement-Case activate-null 5
Placement-Case setup-activate 6
Placement-Case wrap 6
Placement-Case restore-double 7
Placement-Case secondary-park 1
Placement-Case park-wrap 1
Placement-Case activate-bound 5
Placement-Case entry-owner 8
Placement-Case entry-middle 8
Placement-Case entry-alt 8
Placement-Case entry-outside 8
Placement-Case tick 9
Placement-Case tick-motion 9
Placement-Case tick-empty 9
Placement-Case tick-disabled 9
Placement-Case tick-full 9
Placement-Case link 10
Placement-Case link-activate-tick 11
$linkedOwner=New-Object byte[] 65536
[Array]::Copy($ram,$linkedOwner,65536)
Placement-Case motion-pose 12
Placement-Case motion-delta 12
[IO.File]::WriteAllBytes("$dir\placement-input.bin",$placementInput.ToArray())
[IO.File]::WriteAllBytes("$dir\placement-reference.bin",$placementExpected.ToArray())
$placementInput.Dispose()
$placementExpected.Dispose()
