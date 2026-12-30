# Invoked after validate_lifecycle.ps1 with the EE interpreter and Run-Method.
function Release-Case($tag,$group,$position,$external,$link,$free,$cursor,$reuse) {
    [Array]::Clear($ram,0,65536)
    $ram[0x100]=[byte]$reuse
    Half 0x8002 4
    Half 0x8004 10
    Put 0x8008 0x9000
    Put 0x800c 0x9100
    Half 0x8024 6
    Put 0x8034 0xa000
    Half 0x8038 4
    Put 0x8044 0xc000
    Put 0x8084 0x5071c8
    Put 0x8088 0x9200
    $groups=if ($reuse -eq 6) { 84 } else { 8 }
    Half 0x80dc $groups
    Put 0x80e0 0x9300
    $ram[0x9007]=$tag
    Half 0x910e 1
    foreach ($j in 0..5) { Half (0x9200+2*$j) $j }
    foreach ($j in 6..9) { Half (0x9200+2*$j) 65535 }
    foreach ($j in 0..($groups-1)) {
        Half (0x9300+10*$j) 65535
        Half (0x9306+10*$j) 65535
    }
    Half 0x9302 65535
    if ($free) {
        Half 0x9300 4
        Put 0xab00 0xffff0005L
        Put 0xadc0 0x0004ffff
        Half 0x9302 2
        Put 0xc018 0xffffffffL
    }
    $head=0x9300+10*$group
    if ($tag -eq 5) { $head+=6; $counter=0x808c }
    elseif ($group -eq 1) { $counter=0x8098 }
    else { $counter=0x8026 }
    $ids=switch ($position) {
        'only' { 1 }
        'first' { 1;2 }
        'middle' { 0;1;2 }
        'last' { 2;1 }
    }
    Half $counter $ids.Count
    Half $head $ids[0]
    foreach ($j in 0xa2c0..0xa57f) { $ram[$j]=0x5a }
    for ($j=0; $j -lt $ids.Count; $j++) {
        $at=0xa000+704*$ids[$j]
        Half $at 65535
        Half ($at+2) 65535
        if ($j+1 -lt $ids.Count) { Half $at $ids[$j+1] }
        if ($j) { Half ($at+2) $ids[$j-1] }
        Half ($at+16) $group
    }
    $holder=if ($external) { 0x8500 } else { 0xa2e0 }
    Put 0xa2d4 $holder
    Put $holder 0x8400
    Half ($holder+4) 7
    Put 0x8400 0x507150
    Half 0x8408 7
    Half 0x8440 9
    Put 0xa370 0
    if ($link) {
        Put 0xa370 0xc00c
        Put 0xc00c 0xffffffffL
        Put 0xc010 0xabcdffffL
        Put 0xc014 0x8400
    }
    Put 0x8070 $tag
    Put 0x8074 0xa2c0
    if ($cursor -eq 'different-tag') { Put 0x8070 2 }
    if ($cursor -eq 'different-record') { Put 0x8074 0xa580 }
    if ($reuse -ge 2) {
        # A separately bound holder for the same object. Supply a regular
        # grid destination, an occupied group 1, or a secondary destination.
        Put 0x8600 0x8400
        Half 0x8604 65535
        Put 0x868c 0x507508
        Put 0x8404 0x8700
        Put 0x870c 0x8800
        Put 0x8090 0x9800
        Put 0x8094 0x9900
        FloatAt 0x8410 1
        FloatAt 0x8420 1
        FloatAt 0x8430 1
        FloatAt 0x8434 12
        FloatAt 0x843c 2
        FloatAt 0x8838 2
        FloatAt 0x80bc 19
        FloatAt 0x80c4 19
        Half 0x80ca 1
        Half 0x80ce 1
        FloatAt 0x80d0 10
        FloatAt 0x80d4 0.1
        if ($reuse -eq 3) {
            Half 0x930a 3
            Put 0xa840 0xffffffffL
            Half 0xa850 1
            Half 0x8098 1
        }
        if ($reuse -eq 4) { $ram[0x8001]=1; FloatAt 0x8838 7 }
        if ($reuse -eq 5) { FloatAt 0x8434 30; FloatAt 0x80d8 4 }
        if ($reuse -eq 6) {
            # Reproduce the observed group numbers with synthetic inputs.
            # No pose, key, dimensions or call order inferred from the capture.
            FloatAt 0x80bc 89
            FloatAt 0x80c4 89
            Half 0x80ca 8
            Half 0x80ce 8
            FloatAt 0x8434 42
            FloatAt 0x843c 42
            Put 0xa2ec 0xa380
            Put 0xa36c 0x507508
            Put 0xa52c 0x50c868
        }
    }
    $releaseInput.Write($ram,0,65536)
    Run-Method 0x2b9dc8 0x8000 7
    if ([BitConverter]::ToUInt16($ram,0x9300) -ne 1 -or $ram[0x9007] -ne 6 -or
        [BitConverter]::ToUInt16($ram,0x920c) -ne 7) { throw 'EE record or key not returned' }
    if ($reuse -eq 1) { Run-Method 0x2b9b08 0x8000 }
    if ($reuse -ge 2) {
        if ($reuse -eq 2) { [IO.File]::WriteAllBytes("$dir\register-input.bin",$ram[0..65535]) }
        $newKey=Run-Method 0x2bb738 0x8000 0x8600 ([int]($reuse -eq 3)) -ReturnV0
        $want=if ($reuse -in 3,5) { 1 } elseif ($reuse -eq 6) { 43 } else { 5 }
        if ($newKey -ne 7 -or [BitConverter]::ToUInt32($ram,0xa2d4) -ne 0x8600 -or
            [BitConverter]::ToUInt16($ram,0xa2d0) -ne $want) { throw "EE re-registration case $reuse" }
    }
    $releaseExpected.Write($ram,0,65536)
}

$releaseInput=New-Object IO.MemoryStream
$releaseExpected=New-Object IO.MemoryStream
Release-Case 1 3 only   0 0 0 same 0
Release-Case 1 3 first  1 1 1 same 0
Release-Case 1 4 middle 0 1 1 same 0
Release-Case 1 1 last   1 0 0 different-tag 0
Release-Case 5 3 only   1 1 0 same 0
Release-Case 5 4 middle 0 0 1 different-record 0
Release-Case 5 5 last   1 1 1 same 0
Release-Case 1 3 middle 0 1 1 same 1
Release-Case 5 4 first  1 1 0 different-tag 1
Release-Case 1 3 only   0 1 1 same 2
Release-Case 1 3 middle 0 1 1 same 3
Release-Case 1 4 first  0 1 0 same 4
Release-Case 5 4 last   0 1 1 different-tag 5
Release-Case 1 33 only  0 1 1 same 6
[IO.File]::WriteAllBytes("$dir\release-input.bin",$releaseInput.ToArray())
[IO.File]::WriteAllBytes("$dir\release-reference.bin",$releaseExpected.ToArray())
$entryBase=$releaseInput.ToArray()
$releaseInput.Dispose()
$releaseExpected.Dispose()

# Execute one iteration starting with the manager, registry and object in
# synthetic memory. Only the allocation at 00219E70 is supplied by the host.
function Entry-Case($mode) {
    [Array]::Copy($entryBase,$entryBase.Length-65536,$ram,0,65536)
    $ram[0x102]=1
    $tick=if ($mode -eq 'wrap') { 0xffffffffL } else { 15070 }
    Put 0x4f7d34 0x6200
    Put 0x4f7e0c $tick
    Put 0x4f80ac 0x8000
    Put 0x110 0x6200
    Put 0x114 $tick
    Put 0x118 0x8000
    Put 0x11c 0x8600
    Put 0x60c0 0x6100
    Half 0x60c4 2
    Put 0x6150 0x1234
    Put 0x6154 0x5678
    Put 0x6158 0x9abc
    Put 0x6234 0x6300
    Half 0x6238 3
    # First name sorts below, second matches, third duplicates the match.
    foreach ($j in 0..2) {
        Put (0x6300+4*$j) (0x6400+0x100*$j)
        Put (0x6404+0x100*$j) (0x6700+0x20*$j)
        Put (0x64c4+0x100*$j) 65535
        Put (0x6700+0x20*$j) 0x636261
    }
    Put 0x6700 0x626261
    Put 0x6180 0x636261
    Put 0x65c4 7
    $ram[0x65c8]=1
    $ram[0x844a]=1
    foreach ($j in 0x8600..0x868f) { $ram[$j]=0x5a }
    [Array]::Copy($ram,0x8410,$ram,0x6060,48)
    FloatAt 0x8434 32
    FloatAt 0x843c 32
    if ($mode -eq 'missing') { Put 0x6180 0x616161 }
    if ($mode -eq 'sentinel') { Put 0x65c4 65535 }
    if ($mode -eq 'pose') { $ram[0x65c8]=0 }
    if ($mode -eq 'wrap') {
        $ram[0x8807]=1
        $ram[0x9900]=2
        Half 0x808e 1
        Half 0x9800 1
    }
    if ($mode -eq 'secondary') {
        $ram[0x9007]=5
        Put 0x8070 5
        Half 0x944a 65535
        Half 0x9450 1
        Half 0x8026 0
        Half 0x808c 1
        $ram[0x8001]=1
    }
    if ($mode -eq 'outside') { FloatAt 0x6084 200 }
    $hasParent=$mode -in 'node','node-alt','fallback'
    $ram[0x4f6f08]=[byte]($mode -eq 'node-alt')
    if ($hasParent) {
        Put 0x60b0 0x6800
        Put 0x6810 0x6900
        Put 0x6814 0x6a00
        Put 0x615c 0x1234
        Put 0x6160 0x646362
        $ram[0x6900]=2
        Put 0x6908 0x6b00
        Put 0x6b00 0x646363
        if ($mode -ne 'fallback') { Put 0x6bb0 0x646362 }
        Half 0x6c1c 1
        Put 0x6a08 0x6d00
        [Array]::Copy($ram,0x6060,$ram,0x6d30,48)
        if ($mode -ne 'fallback') { FloatAt 0x6084 9 }
    }
    $entryInput.Write($ram,0,65536)
    $r=New-Object long[] 32
    $f=New-Object single[] 32
    $r[18]=0x6000; $r[20]=1; $r[29]=0x7ff000
    $pc=0x46e9ec; $next=$pc+4
    $calls=New-Object 'System.Collections.Generic.List[string]'
    $stop=if ($mode -in 'missing','sentinel') { 0x46eb88 } else { 0x46eba4 }
    for ($i=0; $i -lt 4000 -and $pc -ne $stop; $i++) {
        if ($pc -in 0x248980,0x140370,0x25f6a8,0x2b7f20,0x2488f0,0x2b3268,0x2b2ea0,0x2b9dc8,0x219e70,
                    0x2b69d8,0x2b6a40,0x2b3110,0x2bb738,0x2b9b08,0x2b7030) {
            $calls.Add(('{0:X8}' -f $pc))
        }
        if ($pc -eq 0x219e70) {
            if ($r[4] -ne 144 -or $r[31] -ne 0x46eb3c) { throw 'Unexpected holder allocation' }
            $r[2]=0x8600; $pc=$r[31]; $next=$pc+4
        } elseif ($pc -ge 0x283e30 -and $pc -le 0x283e7c) { . $stepVector }
        else { . $stepInstruction }
    }
    $order='00248980'
    if ($hasParent) { $order+=' 00140370 0025F6A8' }
    if ($mode -notin 'missing','sentinel') {
        $order+=' 002B7F20 002488F0'
        if ($mode -ne 'pose') {
            $order+=' 002B3268 002B7F20 002B2EA0 002B9DC8 00219E70 002B69D8 002B6A40 002B3110 002BB738 002B9B08'
        }
    }
    if ($pc -ne $stop -or $r[29] -ne 0x7ff000 -or ($calls -join ' ') -ne $order) {
        throw ('Entry {0} stopped at {1:X8}, calls: {2}' -f $mode,$pc,($calls -join ' '))
    }
    if ($stop -eq 0x46eb88) {
        if ([BitConverter]::ToUInt32($ram,0x6150) -ne 65535) { throw 'EE sentinel missing' }
        for ($i=0; $i -lt 7; $i++) { . $stepInstruction }
        if ($pc -ne $stop) { throw 'Unexpected EE sentinel branch' }
    }
    $entryExpected.Write($ram,0,65536)
}
$entryInput=New-Object IO.MemoryStream
$entryExpected=New-Object IO.MemoryStream
foreach ($mode in 'replace','wrap','outside','secondary','pose','missing','sentinel','node','node-alt','fallback') {
    Entry-Case $mode
}
[IO.File]::WriteAllBytes("$dir\entry-input.bin",$entryInput.ToArray())
[IO.File]::WriteAllBytes("$dir\entry-reference.bin",$entryExpected.ToArray())
$placementBase=$entryInput.ToArray()
$entryInput.Dispose()
$entryExpected.Dispose()
. "$PSScriptRoot\validate_placement.ps1"
Push-Location "$PSScriptRoot\.."
try {
    $recordFlags=@('-std=c11','-O2','-Wall','-Wextra','-Werror','-ffp-contract=off',
                   '-shared','native/lifecycle.c','native/grid.c','native/update.c','tools/record_test.c')
    & $Zig cc @recordFlags -o analysis/record-test.dll
    if ($LASTEXITCODE) { throw 'Windows record fixture failed to build' }
    & $Zig cc @recordFlags -target aarch64-linux-android -ffreestanding -fPIC -nostdlib `
        '-Wl,--no-undefined' '-Wl,-z,max-page-size=16384' -o analysis/librecord-check.so
    if ($LASTEXITCODE) { throw 'Android record fixture failed to link' }
    py -3 -B tools/check_records.py
    if ($LASTEXITCODE) { throw 'Record differential failed' }
} finally { Pop-Location }
