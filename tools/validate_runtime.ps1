param([string]$Zig="$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe",
      [switch]$HostOnly,[string]$DeviceSerial)
$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot\.."
try {
    $sources=@('native/update.c','native/grid.c','native/simulation.c','native/lifecycle.c','native/geometry.c','native/runtime.c','tools/replay.c')
    $flags=@('-std=c11','-O2','-Wall','-Wextra','-Werror','-ffp-contract=off')
    & $Zig cc @flags @sources -o analysis/replay.exe
    if ($LASTEXITCODE) { throw 'Windows replay compilation failed' }
    & $Zig cc @flags -target aarch64-linux-android -ffreestanding -fPIE -fno-stack-protector -nostdlib -r `
        @sources -o analysis/replay.o
    if ($LASTEXITCODE) { throw 'Android replay compilation failed' }
    & $Zig ld.lld -pie --no-dynamic-linker --no-undefined -z max-page-size=16384 analysis/replay.o -o analysis/replay-arm64
    if ($LASTEXITCODE) { throw 'Android replay link failed' }
    $opts=@()
    if ($HostOnly) { $opts+='--host-only' }
    if ($DeviceSerial) { $opts+=@('--device',$DeviceSerial) }
    py -3 tools/check_replay.py @opts
    if ($LASTEXITCODE) { throw 'Replay validation failed' }
    . tools/validate_query.ps1
    & "$PSScriptRoot\validate_scene_query.ps1" -Zig $Zig
} finally { Pop-Location }
