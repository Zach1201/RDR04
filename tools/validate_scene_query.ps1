param([string]$Zig="$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe",
      [switch]$HostOnly)
$ErrorActionPreference='Stop'
if (!(Test-Path $Zig)) { throw 'Pass -Zig with the path to zig.exe (tested with 0.14.1)' }
Push-Location "$PSScriptRoot\.."
try {
    $flags=@('-std=c11','-O2','-Wall','-Wextra','-Werror','-ffp-contract=off',
             '-fno-stack-protector')
    if (!$HostOnly) {
    & $Zig cc @flags -target aarch64-linux-android -ffreestanding -fPIC -nostdlib `
        -c native/geometry.c -o analysis/geometry-arm64.o
    if ($LASTEXITCODE) { throw 'Android geometry compilation failed' }
    $obj=[IO.File]::ReadAllBytes("$PWD\analysis\geometry-arm64.o")
    if ([BitConverter]::ToUInt32($obj,0) -ne 0x464c457f -or $obj[4] -ne 2 -or $obj[5] -ne 1 `
        -or [BitConverter]::ToUInt16($obj,16) -ne 1 -or [BitConverter]::ToUInt16($obj,18) -ne 183) {
        throw 'Expected an AArch64 ELF64 relocatable object'
    }
    & $Zig cc -target aarch64-linux-android -nostdlib -shared '-Wl,--no-undefined' `
        '-Wl,-z,max-page-size=16384' analysis/geometry-arm64.o -o analysis/libgeometry-scene.so
    if ($LASTEXITCODE) { throw 'Android geometry library link failed' }
    $lib=[IO.File]::ReadAllBytes("$PWD\analysis\libgeometry-scene.so")
    if ([BitConverter]::ToUInt32($lib,0) -ne 0x464c457f -or $lib[4] -ne 2 -or $lib[5] -ne 1 `
        -or [BitConverter]::ToUInt16($lib,16) -ne 3 -or [BitConverter]::ToUInt16($lib,18) -ne 183) {
        throw 'Expected an AArch64 ELF64 shared library'
    }
    Write-Output 'PASS Android ARM64 scene query object linked with no undefined symbols'
    }
    & $Zig cc @flags native/geometry.c tools/scene_query_test.c -o analysis/scene-query-test.exe
    if ($LASTEXITCODE) { throw 'Scene query fixture failed to build' }
    & analysis/scene-query-test.exe
    if ($LASTEXITCODE) { throw "Scene query fixture failed: $LASTEXITCODE" }
    if (!$HostOnly) {
    & $Zig cc @flags -target aarch64-linux-android -ffreestanding -fPIC -nostdlib -shared `
        '-Wl,--no-undefined' '-Wl,-z,max-page-size=16384' -DARM_PROBE `
        tools/scene_query_test.c analysis/geometry-arm64.o -o analysis/libscene-probe.so
    if ($LASTEXITCODE) { throw 'Android scene probe failed to link' }
    py -3 -B tools/check_scene_query.py
    if ($LASTEXITCODE) { throw 'Scene query differential failed' }
    } else {
        Write-Output 'SKIP Android scene-query probe and Windows/ARM64 differential in host-only mode'
    }
} finally { Pop-Location }
