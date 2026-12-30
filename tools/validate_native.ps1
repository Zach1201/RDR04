param([string]$Zig = "$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe")
$ErrorActionPreference = 'Stop'
if (!(Test-Path $Zig)) { throw 'Pass -Zig with the path to zig.exe (tested with 0.14.1)' }
. "$PSScriptRoot\trace_game_loop.ps1"
$src = "$PSScriptRoot\..\native\update.c"
$grid = "$PSScriptRoot\..\native\grid.c"
$sim = "$PSScriptRoot\..\native\simulation.c"
$life = "$PSScriptRoot\..\native\lifecycle.c"
$geometry = "$PSScriptRoot\..\native\geometry.c"
$pose = "$PSScriptRoot\..\native\pose.c"
$vector = "$PSScriptRoot\..\native\vector.c"
$exe = "$dir\update-test.exe"
$obj = "$dir\update-arm64.o"
$flags = @('-std=c11','-O2','-Wall','-Wextra','-Werror','-ffp-contract=off',
           '-fno-stack-protector')
& $Zig cc @flags -target aarch64-linux-android -ffreestanding -fPIC -nostdlib -r $src $grid $sim $life $geometry $pose $vector -o $obj
if ($LASTEXITCODE) { throw 'ARM64 compilation failed' }
$elf = [IO.File]::ReadAllBytes($obj)
if ([BitConverter]::ToUInt32($elf,0) -ne 0x464c457f -or $elf[4] -ne 2 -or $elf[5] -ne 1 `
    -or [BitConverter]::ToUInt16($elf,16) -ne 1 -or [BitConverter]::ToUInt16($elf,18) -ne 183) {
    throw 'Expected an AArch64 ELF64 relocatable object'
}
$lib = "$dir\libupdate-check.so"
& $Zig cc -target aarch64-linux-android -nostdlib -shared '-Wl,--no-undefined' $obj -o $lib
if ($LASTEXITCODE) { throw 'Android ARM64 shared library link failed' }
$linked = [IO.File]::ReadAllBytes($lib)
if ([BitConverter]::ToUInt32($linked,0) -ne 0x464c457f -or $linked[4] -ne 2 -or $linked[5] -ne 1 `
    -or [BitConverter]::ToUInt16($linked,16) -ne 3 -or [BitConverter]::ToUInt16($linked,18) -ne 183) {
    throw 'Expected an AArch64 ELF64 shared library'
}
Write-Output 'PASS Android ARM64 shared library linked with no undefined symbols'
& $Zig cc @flags $src $grid $sim $life $geometry $pose $vector "$PSScriptRoot\update_test.c" -o $exe
if ($LASTEXITCODE) { throw 'Host compilation failed' }
$actual = @(& $exe $bin)
if ($LASTEXITCODE) { throw "Native test failed: $LASTEXITCODE" }

function Put([int]$address,[uint32]$value) {
    [BitConverter]::GetBytes($value).CopyTo($ram,$address)
}
function Node([int]$at,[int]$table,[int]$sibling,[byte]$enabled) {
    Put $at $table
    Put ($at+8) $sibling
    $ram[$at+12] = $enabled
}
function Trace-Nodes {
    $r = New-Object long[] 32
    $r[4] = 0x747e80; $r[29] = 0x7ff000
    Put 0x747e90 0x747eb0
    Node 0x747eb0 0x505458 0x6100 1
    Put 0x747ec0 0x6200
    Node 0x6200 0x505040 0x6300 1
    Node 0x6300 0 0x6400 0
    Node 0x6400 0x505c40 0 1
    Node 0x6100 0x505040 0 1
    $pc = 0x182718; $next = $pc+4
    for ($i=0; $i -lt 256 -and $pc; $i++) {
        if ($pc -in 0x4c50d0,0x24a0d0) {
            '{0:X8}:{1:X8}' -f $pc,$r[4]
            Put ($r[4]+8) 0
            $pc = $r[31]; $next = $pc+4
        } else { . $stepInstruction }
    }
    if ($pc -or $r[29] -ne 0x7ff000) { throw 'MIPS traversal failed to return' }
}
function Trace-Registered([int]$groups,[int]$count) {
    $r = New-Object long[] 32
    $f = New-Object single[] 32
    $r[4] = 0x7000; $r[29] = 0x7ff000
    Put 0x7014 1
    Put 0x7018 0x3f400000
    Put 0x701c 0x8000
    $table = ((Word 0x228edc) -band 65535)*65536 + ((Word 0x228ee4) -band 65535)
    if ((Word ($table+12)) -ne 0x2b2f48) { throw 'Unexpected delegated method' }
    Put 0x8084 $table
    Put 0x80dc $groups
    Put 0x80e0 0x8100
    Put 0x8114 0
    Put 0x811e 0xffff
    Put 0x8034 0xa000
    Put 0xa000 1
    Put 0xa014 0x8200
    Put 0x8200 0x8300
    Put 0x8300 0x8400
    Put 0x8438 0x9000
    Put 0xa2c0 2
    Put 0xa594 0x8210
    Put 0xa580 0xffff
    Put 0x79eea4 36
    Put 0x79eea8 0x10000
    $entry = 0x10654 + 8 + $count * 8
    Put 0x10658 $count
    Put $entry 0
    Put ($entry+4) 0
    $pc = 0x4c50d0; $next = $pc+4
    for ($i=0; $i -lt 512 -and $pc; $i++) {
        if ($pc -in 0x9000,0x2bc400) {
            $arg = $r[5]
            '{0:X8}:{1:X8}:{2:X8}' -f $pc,$r[4],$arg
            if ($pc -eq 0x9000) { Put $arg 0xffff }
            $pc = $r[31]; $next = $pc+4
        } else { . $stepInstruction }
    }
    if ($pc -or $r[29] -ne 0x7ff000) { throw 'Registered update failed to return' }
    '{0:X8}:{1:X8}:{2:X8}' -f [BitConverter]::ToUInt32($ram,0x10658),[BitConverter]::ToUInt32($ram,$entry),[BitConverter]::ToUInt32($ram,$entry+4)
}
function Trace-Clock([single]$dt) {
    $r = New-Object long[] 32
    $f = New-Object single[] 32
    $r[4] = 0x4f0000; $r[29] = 0x7ff000
    Put 0x4f7e0c ([uint32]::MaxValue)
    [BitConverter]::GetBytes($dt).CopyTo($ram,0x4f7df0)
    $pc = 0x25fbac; $next = $pc+4
    for ($i=0; $i -lt 40 -and $pc -ne 0x25fc18; $i++) { . $stepInstruction }
    if ($pc -ne 0x25fc18 -or [BitConverter]::ToUInt32($ram,0x4f7e0c)) { throw 'MIPS clock failed' }
    '{0:X8}:{1:X8}' -f [BitConverter]::ToUInt32($ram,0x4f7df0),[BitConverter]::ToUInt32($ram,0x4f7df8)
}
$ram = New-Object byte[] 0x800000
$image.CopyTo($ram,0x100000)
$lo = [BitConverter]::ToSingle($ram,0x4f7e08)
$hi = [BitConverter]::ToSingle($ram,0x4f7e04)
$expected = @(Trace-Nodes)
if ($expected.Count -ne 3) { throw 'Unexpected callback count' }
foreach ($dt in -1,0,$lo,0.015625,$hi,1) { $expected += Trace-Clock $dt }
$expected += @(Trace-Registered 4 0)
$expected += @(Trace-Registered 2 199)
$expected += @(Trace-Registered 2 200)
if (($expected -join ',') -cne ($actual -join ',')) {
    throw "Trace mismatch: MIPS [$expected] native [$actual]"
}
Write-Output "PASS Android ARM64 object; host C matched MIPS callback order and six clock cases ($lo..$hi)"
Write-Output 'PASS registered callback, record traversal and queue counts 0, 199, 200'
. "$PSScriptRoot\validate_grid.ps1"
. "$PSScriptRoot\validate_records.ps1"
. "$PSScriptRoot\validate_derived.ps1"
. "$PSScriptRoot\validate_services.ps1"
& "$PSScriptRoot\validate_geometry.ps1" -Zig $Zig
& "$PSScriptRoot\validate_pose.ps1" -Zig $Zig
& "$PSScriptRoot\validate_vector.ps1" -Zig $Zig
