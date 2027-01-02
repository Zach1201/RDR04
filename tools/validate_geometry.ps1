param([string]$Zig="$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe")
$ErrorActionPreference='Stop'
if (!$stepInstruction -or !$image) { . "$PSScriptRoot\trace_game_loop.ps1" }
Push-Location "$PSScriptRoot\.."
try {
$flags=@('-O2','-Wall','-Wextra','-Werror','-std=c11','-ffp-contract=off',
         '-fno-stack-protector',
          '-shared','native/geometry.c','native/scene.c','native/grid.c','native/vector.c','native/pose.c',
          'native/update.c','tools/geometry_test.c','tools/owner_chain_test.c')
    & $Zig cc @flags -o analysis/geometry-test.dll
    if ($LASTEXITCODE) { throw 'Windows geometry fixture failed to build' }
    & $Zig cc @flags -target aarch64-linux-android -ffreestanding -fPIC -nostdlib `
        '-Wl,--no-undefined' '-Wl,-z,max-page-size=16384' `
        '-Wl,--version-script=tools/geometry-probes.vers' -o analysis/libgeometry-check.so
    if ($LASTEXITCODE) { throw 'Android geometry fixture failed to link' }
    # check_geometry.py runs the slab comparison through both target bridges.
    foreach ($probe in 'caller','captures') {
        & py -3 -B "$PSScriptRoot\check_traversal_$probe.py"
        if ($LASTEXITCODE) { throw "Traversal $probe check failed" }
    }

    foreach ($probe in 'indices','loop') {
        & py -3 -B "$PSScriptRoot\check_broadphase_$probe.py"
        if ($LASTEXITCODE) { throw "Broadphase $probe check failed" }
    }
    $ram = New-Object byte[] 0x10000
    function F32([int]$address,[single]$value) {
        [BitConverter]::GetBytes($value).CopyTo($ram,$address)
    }
    function Run-Block([int]$start,[int]$stop) {
        $pc=$start; $next=$pc+4
        for ($i=0; $i -lt 256 -and $pc -ne $stop; ++$i) { . $stepInstruction }
        if ($pc -ne $stop) { throw 'Geometry instruction budget exhausted' }
    }
    function Point-Case([single]$x,[single]$y,[single]$z) {
        $r=New-Object long[] 32
        $f=New-Object single[] 32
        F32 0x3000 $x
        F32 0x3004 $y
        F32 0x3008 $z
        $r[4]=0x1000; $r[5]=0x3000
        Run-Block 0x2b1438 0
        if ($r[2]) { Run-Block 0x2b1ce0 0 }
        @{point=@($x,$y,$z); leaf=$r[2]}
    }
    foreach ($axis in 0..2) {
        F32 (0x1000+4*$axis) -2
        F32 (0x100c+4*$axis) 2
    }
    [BitConverter]::GetBytes([int]0x2000).CopyTo($ram,0x1018)
    $points=@(
        foreach ($n in 0..7) {
            Point-Case (2*($n -band 1)-1) (($n -band 2)-1) (($n -shr 2)*2-1)
        }
        Point-Case 0 0 0
        Point-Case -2 2 0
        Point-Case 2 -2 2
        Point-Case -3 0 0
        Point-Case 0 3 0
        Point-Case 0 0 -3
    )
    # Execute the post-vector acceptance and interpolation through the
    # first unaligned copy. Read its calculated source vector and scalars.
    function Face-Case($code,[single]$limit,[single]$fraction) {
        $r=New-Object long[] 32
        $f=New-Object single[] 32
        $r[4]=$code; $r[18]=0x5000; $r[29]=0x6000; $f[20]=$limit
        F32 0x6064 -0.75
        F32 0x6068 $fraction
        $start=@(1,-2,4); $end=@(5,6,-8)
        foreach ($axis in 0..2) {
            F32 (0x5004+4*$axis) $start[$axis]
            F32 (0x6010+4*$axis) ($end[$axis]-$start[$axis])
        }
        $pc=0x1a28a4; $next=$pc+4
        for ($i=0; $i -lt 64 -and $pc -notin 0x1a291c,0x1a2958; ++$i) { . $stepInstruction }
        if ($pc -notin 0x1a291c,0x1a2958) { throw 'Unexpected face stop' }
        $result=@()
        if ($pc -eq 0x1a291c) {
            $result=@(foreach ($axis in 0..2) { [BitConverter]::ToSingle($ram,0x6030+4*$axis) })
            $result+=@($f[6],$f[5],$r[3])
        }
        @{code=$code; limit=$limit; t=$fraction; result=$result; start=$start; end=$end}
    }
    $faces=@(
        foreach ($code in 0,1,2,3,5,9,10) { Face-Case $code 2 0.25 }
        Face-Case 0 0.25 0.25
        Face-Case 0 0.125 0.25
        Face-Case 0 1 1
        Face-Case 0 0 0
    )
    function Indexed-Case($first,$second,$fourth) {
        $r=New-Object long[] 32
        $f=New-Object single[] 32
        $r[4]=0x1000; $r[5]=0x2000; $r[6]=0x5000; $r[7]=0x4000
        $r[29]=0x60e0; $f[12]=0.5
        foreach ($axis in 0..2) {
            F32 (0x1000+4*$axis) (@(0,1,0)[$axis])
            F32 (0x5004+4*$axis) (@(1,-2,4)[$axis])
            F32 (0x5010+4*$axis) (@(5,6,-8)[$axis])
        }
        foreach ($k in 0..3) {
            [BitConverter]::GetBytes([uint16](@(3,0,2,$fourth)[$k])).CopyTo($ram,(0x1010+2*$k))
        }
        $pc=0x1a2720; $next=$pc+4; $addresses=@()
        for ($i=0; $i -lt 200 -and $pc -notin 0x1a291c,0x1a2958; ++$i) {
            if ($pc -eq 0x14d6e0) {
                if (!$addresses.Count) { $r[2]=$first; F32 0x6064 -0.75; F32 0x6068 0.25 }
                else { $r[2]=$second; F32 0x6064 -0.5; F32 0x6068 0.5 }
                $addresses+=$r[8..10]
                $pc=$r[31]; $next=$pc+4
            } else { . $stepInstruction }
        }
        if ($pc -notin 0x1a291c,0x1a2958) { throw 'Indexed face did not terminate' }
        $result=@()
        if ($pc -eq 0x1a291c) {
            $result=@(foreach ($axis in 0..2) { [BitConverter]::ToSingle($ram,0x6030+4*$axis) })
            $result+=@(0,1,0,$f[6],$f[5],$r[3])
        }
        @{codes=@($first,$second); fourth=$fourth; addresses=$addresses; result=$result}
    }
    $indexed=@(
        foreach ($code in 0,1,2,3,5,9,10) { Indexed-Case $code 0 4 }
        Indexed-Case 5 0 0
        foreach ($code in 1,2,3,5,9,10) { Indexed-Case 9 $code 4 }
    )
    @{points=$points;faces=$faces;indexed=$indexed} | ConvertTo-Json -Depth 6 | Set-Content -Encoding Ascii analysis/geometry-reference.json
    py -3 -B tools/check_geometry.py
    if ($LASTEXITCODE) { throw 'Geometry differential failed' }
} finally { Pop-Location }
