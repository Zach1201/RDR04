param([string]$Zig="$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe")
$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot\.."
try {
    if (!(Test-Path $Zig)) { throw 'Pass -Zig with the path to zig.exe (tested with 0.14.1)' }
    $flags=@('-O2','-Wall','-Wextra','-Werror','-std=c11','-ffp-contract=off')
    & $Zig cc @flags '-shared' native/geometry.c native/vector.c tools/vector_test.c `
        -o analysis/vector-test.dll
    if ($LASTEXITCODE) { throw 'Windows vector fixture failed to build' }
    & $Zig cc @flags -target aarch64-linux-android -ffreestanding -fPIC `
        -nostdlib '-shared' '-Wl,--no-undefined' '-Wl,-z,max-page-size=16384' `
        native/geometry.c native/vector.c tools/vector_test.c -o analysis/libvector-check.so
    if ($LASTEXITCODE) { throw 'Android vector fixture failed to link' }
    py -3 -B tools/check_vector.py fixtures/vector-fixtures.json `
        fixtures/vector-expected.json analysis/vector-test.dll
    if ($LASTEXITCODE) { throw 'Vector differential failed' }
} finally {
    Pop-Location
}
