param([string]$Zig = "$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe")
$ErrorActionPreference = 'Stop'
if (!(Test-Path $Zig)) { throw 'Pass -Zig with the path to zig.exe (tested with 0.14.1)' }
$root = "$PSScriptRoot\.."
$flags = @('-std=c11','-O2','-Wall','-Wextra','-Werror','-ffp-contract=off')
$exe = "$env:TEMP\opencode\pose-test.exe"
$obj = "$env:TEMP\opencode\pose-arm64.o"

& $Zig cc @flags "$root\native\pose.c" "$PSScriptRoot\pose_test.c" -o $exe
if ($LASTEXITCODE) { throw 'Pose host compilation failed' }
& $exe
if ($LASTEXITCODE) { throw "Pose host test failed: $LASTEXITCODE" }

& $Zig cc @flags -target aarch64-linux-android -ffreestanding -fPIC -nostdlib -r `
    "$root\native\pose.c" -o $obj
if ($LASTEXITCODE) { throw 'Pose ARM64 compilation failed' }
$elf = [IO.File]::ReadAllBytes($obj)
if ([BitConverter]::ToUInt32($elf,0) -ne 0x464c457f -or $elf[4] -ne 2 -or
    $elf[5] -ne 1 -or [BitConverter]::ToUInt16($elf,16) -ne 1 -or
    [BitConverter]::ToUInt16($elf,18) -ne 183) {
    throw 'Expected an AArch64 ELF64 relocatable pose object'
}
Write-Output 'PASS Android ARM64 pose object compiled without external dependencies'
