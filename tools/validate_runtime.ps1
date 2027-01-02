param([string]$Zig="$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe",
       [switch]$HostOnly,[string]$DeviceSerial,[switch]$PrivateBoot)
$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot\.."
try {
    $sources=@('native/update.c','native/grid.c','native/simulation.c','native/lifecycle.c',
               'native/geometry.c','native/scene.c','native/vector.c','native/runtime.c','tools/replay.c')
    $flags=@('-std=c11','-O2','-Wall','-Wextra','-Werror','-ffp-contract=off')
    & $Zig cc @flags @sources -o analysis/replay.exe
    if ($LASTEXITCODE) { throw 'Windows replay compilation failed' }
    if (!$HostOnly) {
        & $Zig cc @flags -target aarch64-linux-android -ffreestanding -fPIE -fno-stack-protector -nostdlib -r `
            @sources -o analysis/replay.o
        if ($LASTEXITCODE) { throw 'Android replay compilation failed' }
        & $Zig ld.lld -pie --no-dynamic-linker --no-undefined -z max-page-size=16384 analysis/replay.o -o analysis/replay-arm64
        if ($LASTEXITCODE) { throw 'Android replay link failed' }
    }
    $opts=@()
    if ($HostOnly) { $opts+='--host-only' }
    if ($DeviceSerial) { $opts+=@('--device',$DeviceSerial) }
    py -3 tools/check_replay.py @opts
    if ($LASTEXITCODE) { throw 'Replay validation failed' }
    if ($PrivateBoot) {
        $sources[-1]='tools/boot_test.c'
        & $Zig cc @flags -Inative @sources native/loader.c native/assets.c native/inflate.c -o analysis/boot-test.exe
        if ($LASTEXITCODE) { throw 'Native boot comparison compilation failed' }
        & analysis/boot-test.exe 'Red Dead Revolver (USA).iso' analysis/stage2.bin
        if ($LASTEXITCODE) { throw 'Native boot comparison failed' }
        $eeSources=@('native/assets.c','native/inflate.c','native/loader.c',
                     'native/ee_memory.c','native/ee_cpu.c','tools/ee_boot_boundary_test.c')
        & $Zig cc @flags -Inative @eeSources -o analysis/ee-boot-boundary-test.exe
        if ($LASTEXITCODE) { throw 'Bounded EE boot integration compilation failed' }
        & analysis/ee-boot-boundary-test.exe 'Red Dead Revolver (USA).iso'
        if ($LASTEXITCODE) { throw 'Bounded EE boot integration failed' }
    }
    . tools/validate_query.ps1
    if ($HostOnly) {
        & "$PSScriptRoot\validate_scene_query.ps1" -Zig $Zig -HostOnly
    } else {
        & "$PSScriptRoot\validate_scheduled_scene.ps1" -Zig $Zig
        & "$PSScriptRoot\validate_scene_query.ps1" -Zig $Zig
    }
    & "$PSScriptRoot\validate_scene_broadphase.ps1"
} finally { Pop-Location }
