$ErrorActionPreference = 'Stop'
$dir = (Resolve-Path "$PSScriptRoot\..\analysis").Path
$bin = Join-Path $dir 'stage2.bin'
if ((Get-FileHash $bin).Hash -ne 'D1756FECA6C1C4574AFC28B40A718EF68963C40A8B2AD019E880BC8F4ABCFC91') {
    throw 'Unexpected stage 2 image; run validate_stage2.ps1 first'
}
$image = [IO.File]::ReadAllBytes($bin)
function Word([int]$pc) { [BitConverter]::ToUInt32($image, $pc - 0x100000) }
function Listing($name, $start, $end) {
    & "$PSScriptRoot\decode_mips_stub.ps1" -Executable $bin -FileOffset ($start - 0x100000) `
        -Length ($end - $start) -VirtualAddress $start -Output "$dir\$name.txt" | Out-Null
}
Listing runtime-init 0x3d0708 0x3d0780
Listing runtime-syscall 0x3cb4a0 0x3cb4b0
Listing main 0x1991d0 0x1992b0
Listing bootstrap 0x100240 0x100308
Listing app 0x100308 0x100608
Listing loop 0x1014d0 0x1019b0
Listing update 0x236568 0x236b28
Listing exit 0x235eb0 0x235f60
Listing context 0x236b28 0x237128
Listing inputs 0x142210 0x143740
Listing clock 0x25f960 0x25fc28
Listing pad-read 0x3c8ba0 0x3c8d08
Listing nodes 0x182690 0x182830
Listing node-init 0x237128 0x237188
Listing registry 0x228690 0x2286c0
Listing register-first 0x228f28 0x228f5c
Listing register-second 0x2299ec 0x229a10
Listing attach 0x22c860 0x22c8a4
Listing ui-tick 0x118000 0x118160
Listing delegate-setup 0x228ec8 0x228f5c
Listing registered 0x4c50d0 0x4c510c
Listing delegate 0x2b2f48 0x2b307c
Listing record-final 0x2b9070 0x2b908c
Listing record-step 0x2bc400 0x2bc450
Listing grid 0x2b84a0 0x2b8700
Listing relink 0x2ba3e0 0x2ba814
Listing grid-header 0x4c2178 0x4c218c
Listing floor 0x1440e0 0x144138
Listing object-init 0x2b2db0 0x2b2e48
Listing object-step 0x2b2ec0 0x2b2f48
Listing holder-init 0x2b69d8 0x2b6ab8
Listing record-init 0x2bb590 0x2bb700
Listing record-recycle 0x2b9dc8 0x2ba198
Listing record-before-release 0x2bdf58 0x2be0d8
Listing record-object-slots 0x4bda08 0x4bda48
Listing record-key-stack 0x2b9c58 0x2b9cc0
Listing record-unlink 0x2ba2e8 0x2ba4d8
Listing record-register 0x2bb738 0x2bb860
Listing record-register-group1 0x2bba40 0x2bbb18
Listing record-registration-service 0x2bb100 0x2bb158
Listing record-pool-take 0x2b9a98 0x2b9b78
Listing record-wrappers 0x2b3080 0x2b32b0
Listing record-object-lookup 0x2b7f20 0x2b7fd8
Listing record-object-state 0x2b2e60 0x2b2ec0
Listing record-holder-lookup 0x2b7e10 0x2b7e68
Listing record-park 0x2bbdc8 0x2bbf20
Listing record-park-secondary 0x2bbb18 0x2bbbf0
Listing record-restore 0x2bbf20 0x2bc0b8
Listing record-owner 0x46d5e0 0x46d7b8
Listing record-owner-restore-caller 0x4542e8 0x4543b0
Listing record-gameplay-table 0x452360 0x4523d8
Listing record-owner-context 0x454168 0x454480
Listing record-owner-60 0x46d7b8 0x46d930
Listing record-owner-ctor 0x190908 0x190a28
Listing record-owner-service 0x191520 0x1915d0
Listing record-owner-links 0x39a158 0x39a198
Listing record-owner-matrix 0x147730 0x1477c8
Listing record-owner-combine 0x144850 0x1448e8
Listing record-owner-tick 0x46d958 0x46da00
Listing record-owner-base 0x253f58 0x253ff8
Listing record-gameplay-construction 0x4520c8 0x452100
Listing record-owner-48-caller 0x22c7e0 0x22c848
Listing record-owner-48-lookup 0x248ad0 0x248b48
Listing record-owner-population 0x453924 0x453a84
Listing record-owner-resolve 0x248820 0x248840
Listing record-owner-lookup 0x2486d0 0x248778
Listing record-owner-accessors 0x4d8800 0x4d8850
Listing record-owner-callback-ctor 0x25b078 0x25b098
Listing record-owner-callback 0x46da00 0x46ddd0
Listing record-owner-dispatch 0x4534c4 0x453524
Listing record-owner-gameplay-source 0x4566d8 0x456978
Listing record-owner-gameplay 0x456f94 0x457014
Listing record-owner-gameplay-alt 0x457368 0x4573e4
Listing record-state-caller 0x3967a0 0x396820
Listing record-state-caller2 0x322b90 0x322bd0
Listing record-conversion 0x2be5b8 0x2be758
Listing record-conversion-by-key 0x2bec80 0x2bece8
Listing record-entry-replace 0x46e940 0x46ebe0
Listing record-entry-lookup 0x2488f0 0x248a40
Listing record-entry-caller 0x462c50 0x462d20
Listing record-entry-compare 0x25f768 0x25f7b0
Listing record-entry-pose-lookup 0x140370 0x1404e4
Listing record-entry-pose-copy 0x25f6a8 0x25f6e4
Listing holder-bind 0x2b6a80 0x2b7024
Listing timed-holder 0x2b7030 0x2b7250
Listing body-init 0x3ed3b8 0x3ed420
Listing body-step 0x3edd08 0x3ede40
Listing body-integrate 0x3ede40 0x3ee020
Listing body-partial 0x3ee270 0x3ee3e0
Listing submit 0x150388 0x1503a8
Listing queue 0x151540 0x15158c

# Check encoded JAL edges independently of the text disassembler.
$edges = [ordered]@{
    0x1001a4=0x3d0708; 0x1001ac=0x3cb4a0; 0x1001e4=0x199218
    0x199294=0x100250; 0x1002d8=0x1991d0; 0x1991d8=0x100308
    0x1005a8=0x1014d0; 0x1005c8=0x1018a0; 0x1005dc=0x101958
    0x1018c0=0x236568; 0x1018d4=0x227da0; 0x1018e0=0x103a50
    0x1018e8=0x1832b8; 0x2366c0=0x235eb0; 0x2366e0=0x235f00; 0x23671c=0x235f00
    0x236598=0x25f960; 0x2365a8=0x142218; 0x142230=0x143658
    0x1436c8=0x143388; 0x14370c=0x143388; 0x1433a4=0x142e68
    0x1433b8=0x1431b0; 0x143204=0x3c8ba0; 0x236708=0x236b58
    0x237114=0x2370b0; 0x236cb0=0x118000
    0x2b3230=0x2b3268; 0x2b327c=0x2b7f20; 0x2b3284=0x2b2ea0
    0x2b3290=0x2b9dc8; 0x2b3118=0x2bb738; 0x462cc4=0x46e940
    0x46ea70=0x2b7f20; 0x46eafc=0x2488f0; 0x46eb34=0x219e70
    0x46eb3c=0x2b69d8; 0x46eb54=0x2b6a40
    0x46ea0c=0x248980; 0x248938=0x25f768; 0x2489d0=0x25f768
    0x46ea38=0x140370; 0x1403e8=0x25f6a8; 0x14043c=0x25f6a8; 0x1404a4=0x25f768
    0x2b3164=0x2b7f20; 0x2b316c=0x2b2ea0; 0x2b3178=0x2bbdc8
    0x2b31b4=0x2b7f20; 0x2b31bc=0x2b2e98; 0x2b31cc=0x2bbf20
    0x2bbe24=0x2bba40; 0x2bbe54=0x2bbb18; 0x2bbf88=0x2ba3e0
    0x2bbfbc=0x2ba2e8; 0x2bbfc8=0x2ba4d8; 0x46d6a4=0x248980
    0x46d6c4=0x2b7f20; 0x46d6d4=0x2488f0; 0x46d708=0x2b7e10
    0x46d720=0x2b6a40; 0x46d75c=0x2b2e60; 0x46d62c=0x46d780
    0x454390=0x46d780; 0x322bac=0x2b2e68; 0x3967c4=0x2b2e68
    0x46d7dc=0x219e70; 0x46d7e4=0x190908; 0x46d86c=0x147730
    0x46d87c=0x144850; 0x46d888=0x1909a0; 0x46d8c4=0x39a158
    0x46d5fc=0x191520; 0x46d624=0x2b2e60; 0x46d9ec=0x253f58
    0x253fdc=0x150388; 0x150394=0x151540
    0x4520e4=0x452360; 0x22c838=0x248ad0; 0x453a14=0x248820
    0x248828=0x2486d0; 0x248720=0x25f768; 0x4d881c=0x219e70
    0x4d8830=0x25b078; 0x46ddac=0x2b2e60; 0x456fd0=0x191008
    0x456ff4=0x190a28; 0x4573a8=0x191008; 0x4573c8=0x190a28
    0x458ac8=0x4566d8
    0x45680c=0x3eed68; 0x456918=0x3eed68; 0x456924=0x3ee270
    0x456e20=0x3edd08; 0x468cf4=0x3edd08; 0x468d84=0x3edd08
}
foreach ($slot in @(
    @(0x50e2a4,0x4589f8), @(0x50e2e0,0x454168), @(0x50ea8c,0x46d958),
    @(0x50ea90,0x46d5e0), @(0x50eaa4,0x46d650), @(0x50eae0,0x46d7b8),
    @(0x50e2a8,0x453378), @(0x50e2dc,0x453580), @(0x50ead8,0x4d8808),
    @(0x50eadc,0x4d8800)
)) {
    if ((Word $slot[0]) -ne $slot[1]) { throw ('Unexpected table word at {0:X8}' -f $slot[0]) }
}
foreach ($edge in $edges.GetEnumerator()) {
    if ((Word $edge.Key) -ne (0x0c000000 -bor ($edge.Value -shr 2))) {
        throw ('Unexpected call at {0:X8}' -f $edge.Key)
    }
}

# Dot-source this small instruction subset to advance the caller's pc/next.
$stepInstruction = {
    $w = Word $pc
    $s = $r[($w -shr 21) -band 31]
    $t = ($w -shr 16) -band 31
    $d = ($w -shr 11) -band 31
    $imm = [int]($w -band 65535)
    if ($imm -ge 32768) { $imm -= 65536 }
    $addr = $s+$imm
    $after = $next+4
    switch ($w -shr 26) {
        0 {
            switch ($w -band 63) {
                0 { $r[$d] = $r[$t] -shl (($w -shr 6) -band 31) }
                2 { $r[$d] = ($r[$t] -band 0xffffffffL) -shr (($w -shr 6) -band 31) }
                3 { $r[$d] = $r[$t] -shr (($w -shr 6) -band 31) }
                4 { $r[$d] = $r[$t] -shl ($s -band 31) }
                8 { $after = $s }
                9 { $r[$d] = $pc+8; $after = $s }
                10 { if (!$r[$t]) { $r[$d] = $s } }
                16 { $r[$d] = $hi }
                18 { $r[$d] = $low }
                19 { $low = ($s -shl 32) -shr 32 }
                24 {
                    $left = ($s -shl 32) -shr 32
                    $right = ($r[$t] -shl 32) -shr 32
                    $product = $left * $right
                    $hi = $product -shr 32
                    $low = $product -band 0xffffffffL
                    if ($low -gt 0x7fffffff) { $low -= 0x100000000L }
                    $r[$d] = $low
                }
                { $_ -in 33,45 } { $r[$d] = $s+$r[$t] }
                35 { $r[$d] = $s-$r[$t] }
                36 { $r[$d] = $s -band $r[$t] }
                37 { $r[$d] = $s -bor $r[$t] }
                38 { $r[$d] = $s -bxor $r[$t] }
                39 { $r[$d] = -bnot ($s -bor $r[$t]) }
                42 { $r[$d] = [int]($s -lt $r[$t]) }
                43 { $r[$d] = [int](($s -band 0xffffffffL) -lt ($r[$t] -band 0xffffffffL)) }
                60 { $r[$d] = $r[$t] -shl (32+(($w -shr 6) -band 31)) }
                62 { $r[$d] = ($r[$t] -shr (32+(($w -shr 6) -band 31))) -band (0xffffffffL -shr (($w -shr 6) -band 31)) }
                63 { $r[$d] = $r[$t] -shr (32+(($w -shr 6) -band 31)) }
                default { throw "Unsupported SPECIAL at $pc" }
            }
        }
        1 {
            if ($t -ne 1) { throw "Unsupported REGIMM at $pc" }
            if ($s -ge 0) { $after = $pc+4+4*$imm }
        }
        3 { $r[31] = $pc+8; $after = ($w -band 0x3ffffff) -shl 2 }
        6 { if ($s -le 0) { $after = $pc+4+4*$imm } }
        { $_ -in 4,5,20,21 } {
            if (($s -eq $r[$t]) -eq ($_ -in 4,20)) { $after = $pc+4+4*$imm }
            elseif ($_ -ge 20) { $next += 4; $after += 4 }
        }
        9 { $r[$t] = $addr }
        10 { $r[$t] = [int]($s -lt $imm) }
        11 { $r[$t] = [int](($s -band 0xffffffffL) -lt ($imm -band 0xffffffffL)) }
        12 { $r[$t] = $s -band ($w -band 65535) }
        13 { $r[$t] = $s -bor ($w -band 65535) }
        14 { $r[$t] = $s -bxor ($w -band 65535) }
        15 { $r[$t] = $imm -shl 16 }
        17 {
            $fmt = ($w -shr 21) -band 31
            $fd = ($w -shr 6) -band 31
            if ($fmt -eq 8) {
                if ($condition -eq [bool]($t -band 1)) { $after = $pc+4+4*$imm }
                elseif ($t -band 2) { $next += 4; $after += 4 }
            } elseif ($fmt -eq 0) {
                $r[$t] = [BitConverter]::ToInt32([BitConverter]::GetBytes($f[$d]),0)
            } elseif ($fmt -eq 4) {
                $f[$d] = [BitConverter]::ToSingle([BitConverter]::GetBytes([int]$r[$t]),0)
            } elseif ($fmt -eq 20 -and ($w -band 63) -eq 32) {
                $f[$fd] = [BitConverter]::ToInt32([BitConverter]::GetBytes($f[$d]),0)
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 36) {
                $f[$fd] = [BitConverter]::ToSingle([BitConverter]::GetBytes([int][Math]::Truncate($f[$d])),0)
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 50) {
                $condition = $f[$d] -eq $f[$t]
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 54) {
                $condition = $f[$d] -le $f[$t]
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 0) {
                $f[$fd] = $f[$d] + $f[$t]
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 1) {
                $f[$fd] = $f[$d] - $f[$t]
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 2) {
                $f[$fd] = $f[$d] * $f[$t]
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 52) {
                $condition = $f[$d] -lt $f[$t]
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 3) {
                $f[$fd] = [single]($f[$d] / $f[$t])
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 6) {
                $f[$fd] = $f[$d]
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 5) {
                $f[$fd] = [Math]::Abs($f[$d])
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 7) {
                $f[$fd] = -$f[$d]
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 4) {
                $f[$fd] = [Math]::Sqrt($f[$t])
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 22) {
                $f[$fd] = $f[$d] / [single][Math]::Sqrt($f[$t])
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 26) {
                $acc = [single]($f[$d]*$f[$t])
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 30) {
                $acc = [single]($acc + [single]($f[$d]*$f[$t]))
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 28) {
                $f[$fd] = $acc + [single]($f[$d]*$f[$t])
            } elseif ($fmt -eq 16 -and ($w -band 63) -eq 29) {
                $f[$fd] = $acc - [single]($f[$d]*$f[$t])
            } else { throw "Unsupported COP1 at $pc" }
        }
        28 {
            # EE MADD, bounded positive vertex offsets used by 001A2720.
            if (($w -band 63) -ne 0 -or $pc -notin 0x1a2814,0x1a2884 -or
                $hi -ne 0 -or $low -lt 0 -or $s -lt 0 -or $s -gt 65535 -or
                $r[$t] -ne 12 -or $low+$s*12 -gt 0x7fffffff) { throw "Unsupported MMI at $pc" }
            $low += $s*12
            $r[$d] = $low
        }
        33 { $r[$t] = [BitConverter]::ToInt16($ram,$addr) }
        # EE LW sign-extends the low word; BLEZ/BLEZL compare signed counts.
        35 { $r[$t] = [BitConverter]::ToInt32($ram,$addr) }
        36 { $r[$t] = $ram[$addr] }
        37 { $r[$t] = [BitConverter]::ToUInt16($ram,$addr) }
        40 { $ram[$addr] = $r[$t] -band 255 }
        41 { [BitConverter]::GetBytes([uint16]($r[$t] -band 65535)).CopyTo($ram,[int]$addr) }
        43 { [BitConverter]::GetBytes([uint32]($r[$t] -band 0xffffffffL)).CopyTo($ram,[int]$addr) }
        49 { $f[$t] = [BitConverter]::ToSingle($ram,$addr) }
        55 { $r[$t] = [BitConverter]::ToInt64($ram,$addr) }
        57 { [BitConverter]::GetBytes($f[$t]).CopyTo($ram,[int]$addr) }
        63 { [BitConverter]::GetBytes($r[$t]).CopyTo($ram,[int]$addr) }
        default { throw ('Unsupported instruction at {0:X8}' -f $pc) }
    }
    $r[0] = 0
    $pc = $next; $next = $after
}

# Execute the outer loop and the leaf exit check. The tick hook substitutes
# one call to the real leaf for the entire update tree. No system calls.
function Test-Loop([int]$initial, [int[]]$samples, [int]$expected) {
    $ram = New-Object byte[] 0x800000
    [Array]::Copy($image,0,$ram,0x100000,$image.Length)
    $ram[0x4f7c7d] = $initial
    $r = New-Object long[] 32
    # s1 established in the delay slot of BLEZ at 0x1004d0, preserved by ABI.
    $r[17] = ((Word 0x1004d4) -band 65535) -shl 16
    $pc = 0x1005a8
    $next = $pc + 4
    $ticks = $init = $shutdown = 0
    for ($step=0; $step -lt 512 -and $pc -ne 0x1005e4; $step++) {
        if ($pc -eq 0x1014d0 -or $pc -eq 0x101958) {
            if ($pc -eq 0x1014d0) { $init++ } else { $shutdown++ }
            $pc = $r[31]; $next = $pc+4
            continue
        }
        if ($pc -eq 0x1018a0) {
            if ($ticks -ge $samples.Length) { throw 'Unexpected extra tick' }
            # Selected bank index at 0x79e010 stays zero.
            $ram[0x79e119] = $ram[0x79e019]
            $ram[0x79e019] = $samples[$ticks]
            $ticks++
            $pc = 0x235eb0; $next = $pc+4
        }
        . $stepInstruction
    }
    if ($pc -ne 0x1005e4 -or $ticks -ne $expected -or $init -ne 1 -or $shutdown -ne 1 `
        -or $ram[0x4f7c7d] -ne 1 -or [BitConverter]::ToUInt32($ram,0x4fab8c) -ne 2) {
        throw "Loop check failed: pc=$pc ticks=$ticks"
    }
    "PASS initial=$initial samples=[$($samples -join ',')] ticks=$ticks shutdown=$shutdown"
}
if ($image[0x3f7c7d] -ne 0) { throw 'Unexpected initial exit flag' }
"Verified $($edges.Count) static calls. Testing isolated loop with simulated subsystem calls:"
Test-Loop 1 @() 0
Test-Loop 0 @(1) 1
Test-Loop 0 @(0,0,1) 3

# Substitute a libpad return and execute packet handling, skipping rumble.
function Test-Pad([int]$mode, [int]$copied, [int]$mask) {
    $ram = New-Object byte[] 0x800000
    $r = New-Object long[] 32
    $base = 0x73b780
    $r[16] = $base; $r[17] = 0x73be80; $r[18] = 0x740000
    $r[2] = [int]($mode -ne 0)
    [byte[]]$packet = @(0,$mode,0xfe,0xbf) + (4..19)
    $packet.CopyTo($ram,0x73be80)
    $ram[$base+0x17c] = 0x55
    $pc = 0x14320c; $next = $pc+4
    for ($i=0; $i -lt 180 -and $pc -ne 0x143370; $i++) {
        if ($pc -in 0x1432c4,0x1432c8) { $pc = 0x143354; $next = $pc+4 }
        . $stepInstruction
    }
    if ($pc -ne 0x143370 -or [BitConverter]::ToUInt32($ram,$base+0x17c) -ne $mask `
        -or [BitConverter]::ToUInt32($ram,$base+0x188) -ne (0x55 * [int]($mode -ne 0))) {
        throw "Pad mask/history failure for $mode"
    }
    for ($j=0; $j -lt 20; $j++) {
        $expected = if ($j -lt $copied) { $packet[$j] } elseif (!$mode -and $j -in 2,3) { 255 } else { 0 }
        if ($ram[$base+0x140+$j] -ne $expected) { throw "Pad mode $mode byte $j" }
    }
    'PASS pad mode {0:X2} copied={1} mask={2:X4}' -f $mode,$copied,$mask
}
Test-Pad 0 0 0
Test-Pad 0x41 4 0x140
Test-Pad 0x73 8 0x140
Test-Pad 0x79 20 0x140

$table = ((Word 0x2370dc) -band 65535) * 65536 + ((Word 0x2370e4) -band 65535)
$slot = (Word 0x236a00) -band 65535
if ((Word 0x501708) -ne 0x237108 -or (Word ($table+$slot)) -ne 0x236a38 `
    -or (Word 0x518560) -ne 0x1423a4 -or (Word 0x518578) -ne 0x1424d0) { throw 'Dispatch mismatch' }
'PASS context table {0:X8} slot +{1:X} -> 00236A38; input types 0 and 6 distinct' -f $table,$slot
$bits = ((Word 0x236948) -band 65535) * 65536 + ((Word 0x23694c) -band 65535)
$scale = [BitConverter]::ToSingle([BitConverter]::GetBytes([int]$bits),0)
if ($bits -ne 0x31690453 -or (Word 0x25f9b8) -ne (Word 0x236948) `
    -or (Word 0x25f9bc) -ne (Word 0x23694c) -or [Math]::Abs($scale*294912000-1) -gt 1e-6) {
    throw 'Unexpected EE timing scale'
}
'PASS both clock conversions use approximately 1/294912000 seconds per tick'

if (Test-Path -LiteralPath "$dir\cadence-o2q6yicr") {
    & py -3 -B "$PSScriptRoot\check_loop_cadence.py"
    if ($LASTEXITCODE) { throw 'Private NTSC loop timing replay failed' }
} else {
    'SKIP live timing replay (private cadence-o2q6yicr absent)'
}

# Search aligned instructions by low halfword. This is intentionally a
# candidate list: computed pointers and bulk writes need runtime tracing.
$raw = [Text.Encoding]::GetEncoding(28591).GetString($image)
$hits = foreach ($m in [regex]::Matches($raw,'(?=[\x10\x18\x19]\xe0|[\x18\x19]\xe1)')) {
    if ($m.Index % 4) { continue }
    $site = $m.Index + 0x100000
    $word = Word $site
    if (($word -shr 26) -in 9,13,25,31,40,41,42,43,44,45,46,57,62,63) {
        '{0:X8} {1:X8}' -f $site,$word
    }
}
$hits | Set-Content -Encoding ascii "$dir\bank-candidates.txt"
"Saved $($hits.Count) candidate address calculations/stores for bank review"
