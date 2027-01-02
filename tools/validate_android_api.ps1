param(
    [string]$Zig = "$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe",
    [string]$Output = "$PSScriptRoot\..\analysis\rdr-api-arm64.o"
)
$ErrorActionPreference = 'Stop'
if (!(Test-Path $Zig)) {
    throw 'Zig was not found. Pass -Zig C:\path\to\zig.exe (tested with Zig 0.14.1).'
}
$root = (Resolve-Path "$PSScriptRoot\..").Path
$sources = @(
    "$root\native\assets.c", "$root\native\geometry.c", "$root\native\grid.c",
    "$root\native\ee_memory.c", "$root\native\ee_cpu.c",
    "$root\native\inflate.c", "$root\native\lifecycle.c", "$root\native\pose.c",
    "$root\native\runtime.c", "$root\native\simulation.c", "$root\native\update.c",
    "$root\native\vector.c", "$root\native\scene.c", "$root\native\loader.c", "$root\native\android_api.c"
)
& $Zig cc -std=c11 -O2 -Wall -Wextra -Werror -ffp-contract=off `
    -target aarch64-linux-android -ffreestanding -fPIC -fno-stack-protector `
    -nostdlib -r "-I$root\native" @sources -o $Output
if ($LASTEXITCODE) { throw 'Android-target C ABI/core compilation failed.' }
$elf = [IO.File]::ReadAllBytes((Resolve-Path $Output))
if ([BitConverter]::ToUInt32($elf,0) -ne 0x464c457f -or $elf[4] -ne 2 -or
    $elf[5] -ne 1 -or [BitConverter]::ToUInt16($elf,16) -ne 1 -or
    [BitConverter]::ToUInt16($elf,18) -ne 183) {
    throw 'Expected a little-endian AArch64 ELF64 relocatable object.'
}
Write-Output 'PASS Android-target AArch64 C ABI/core ELF64 object (relocatable; NDK shared-library link not performed)'
