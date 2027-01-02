param([string]$Zig="$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe")
$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot\.."
try {
    $sources=@('native/update.c','native/grid.c','native/simulation.c','native/lifecycle.c',
               'native/geometry.c','native/scene.c','native/vector.c','native/runtime.c',
               'tests/runtime_scene.c')
    & $Zig cc -Inative -std=c11 -O2 -Wall -Wextra -Werror -ffp-contract=off `
        -target aarch64-linux-android -ffreestanding -fPIE -fno-stack-protector -nostdlib -r `
        @sources -o analysis/scheduled-scene.o
    if ($LASTEXITCODE) { throw 'Scheduled ARM64 scene compilation failed' }
    & $Zig ld.lld -pie --no-dynamic-linker --no-undefined -z max-page-size=16384 `
        analysis/scheduled-scene.o -o analysis/scheduled-scene-arm64
    if ($LASTEXITCODE) { throw 'Scheduled ARM64 scene link failed' }
    & py -3 -B -c "import sys; sys.path.insert(0,'tools'); from check_replay import OUT, emulate, parse_elf; emulate(parse_elf((OUT/'scheduled-scene-arm64').read_bytes()),b'')"
    if ($LASTEXITCODE) { throw 'Scheduled ARM64 scene execution failed' }
    Write-Output 'PASS emulated ARM64 ISO-free scheduled mesh, timing and impact gate'
} finally {
    Pop-Location
}
