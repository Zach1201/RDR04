param(
    [string]$CMake = 'cmake',
    [string]$Zig = $env:ZIG,
    [string]$BuildDir = "$PSScriptRoot\..\analysis\build-native-host"
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..").Path
$cmakeCommand = Get-Command $CMake -ErrorAction SilentlyContinue
if (!$Zig) { $Zig = "$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe" }
if (Test-Path $Zig) {
    $compiler = (Resolve-Path $Zig).Path
    $compilerArg = 'cc'
} else {
    $clang = Get-Command clang -ErrorAction SilentlyContinue
    if (!$clang) {
        throw "A host Clang compiler is required. Pass -Zig C:\path\to\zig.exe (tested with Zig 0.14.1), set ZIG, or install clang."
    }
    $compiler = $clang.Source
    $compilerArg = ''
}

if ($cmakeCommand -and !$compilerArg) {
    $configure = @('-S',$root,'-B',$BuildDir,'-DCMAKE_BUILD_TYPE=Release',
                   '-DBUILD_TESTING=ON',"-DCMAKE_C_COMPILER=$compiler")
    if ($compilerArg) { $configure += "-DCMAKE_C_COMPILER_ARG1=$compilerArg" }
    & $cmakeCommand.Source @configure
    if ($LASTEXITCODE) { throw 'Host CMake configure failed.' }
    & $cmakeCommand.Source --build $BuildDir --config Release
    if ($LASTEXITCODE) { throw 'Host public API/shared library/contract build failed.' }
    $testOutput = & $cmakeCommand.Source --build $BuildDir --config Release --target test 2>&1
    $testExitCode = $LASTEXITCODE
    $testText = $testOutput -join "`n"
    $testOutput | Write-Output
    if ($testText -match '(?i)No tests were found') {
        throw 'Host CTest run selected no tests.'
    }
    if ($testExitCode) { throw 'Host public API smoke test failed.' }
} else {
    if (!$cmakeCommand) {
        Write-Output 'CMake not found; using the equivalent direct host compiler smoke path.'
    } else {
        Write-Output 'Zig selected; using the direct host compiler smoke path (CMake host builds use clang).'
    }
    $out = Join-Path $root 'analysis\rdr_api_smoke.exe'
    $contractOut = Join-Path $root 'analysis\rdr_api_contract.exe'
    $sources = @(
        "$root\native\assets.c", "$root\native\geometry.c", "$root\native\grid.c",
        "$root\native\ee_memory.c", "$root\native\ee_cpu.c",
        "$root\native\inflate.c", "$root\native\lifecycle.c", "$root\native\pose.c",
        "$root\native\runtime.c", "$root\native\simulation.c", "$root\native\update.c",
        "$root\native\vector.c", "$root\native\scene.c", "$root\native\loader.c", "$root\native\android_api.c",
        "$root\tests\native_api_smoke.c"
    )
    $librarySources = $sources[0..($sources.Length-2)]
    $contractSources = @($librarySources + "$root\tests\native_api_contract.c")
    $libraryOut = Join-Path $root 'analysis\rdr_android_host.dll'
    if ($compilerArg) {
        & $compiler $compilerArg -std=c11 -O2 -Wall -Wextra -Werror -ffp-contract=off -shared `
            "-I$root\native" @librarySources -o $libraryOut
        if ($LASTEXITCODE) { throw 'Direct host shared-library build failed.' }
        & $compiler $compilerArg -std=c11 -O2 -Wall -Wextra -Werror -ffp-contract=off `
            "-I$root\native" @sources -o $out
        if ($LASTEXITCODE) { throw 'Direct host public API smoke build failed.' }
        & $compiler $compilerArg -std=c11 -O2 -DNDEBUG -Wall -Wextra -Werror -ffp-contract=off `
            "-I$root\native" @contractSources -o $contractOut
        if ($LASTEXITCODE) { throw 'Direct host public API contract build failed.' }
        $sharedOut = Join-Path $root 'analysis\rdr_api_shared_smoke.exe'
        & $compiler $compilerArg -std=c11 -O2 -Wall -Wextra -Werror -ffp-contract=off `
            "-I$root\native" "$root\tests\native_api_smoke.c" `
            "-L$root\analysis" '-lrdr_android_host' -o $sharedOut
        if ($LASTEXITCODE) { throw 'Direct shared-library smoke build failed.' }
    } else {
        & $compiler -std=c11 -O2 -Wall -Wextra -Werror -ffp-contract=off -shared `
            "-I$root\native" @librarySources -o $libraryOut
        if ($LASTEXITCODE) { throw 'Direct host shared-library build failed.' }
        & $compiler -std=c11 -O2 -Wall -Wextra -Werror -ffp-contract=off `
            "-I$root\native" @sources -o $out
        if ($LASTEXITCODE) { throw 'Direct host public API smoke build failed.' }
        & $compiler -std=c11 -O2 -DNDEBUG -Wall -Wextra -Werror -ffp-contract=off `
            "-I$root\native" @contractSources -o $contractOut
        if ($LASTEXITCODE) { throw 'Direct host public API contract build failed.' }
        $sharedOut = Join-Path $root 'analysis\rdr_api_shared_smoke.exe'
        & $compiler -std=c11 -O2 -Wall -Wextra -Werror -ffp-contract=off `
            "-I$root\native" "$root\tests\native_api_smoke.c" `
            "-L$root\analysis" '-lrdr_android_host' -o $sharedOut
        if ($LASTEXITCODE) { throw 'Direct shared-library smoke build failed.' }
    }
    if ($LASTEXITCODE) { throw 'Direct host public API smoke build failed.' }
    & $out
    if ($LASTEXITCODE) { throw 'Host public API smoke test failed.' }
    $env:PATH = "$(Split-Path $libraryOut);$env:PATH"
    & $sharedOut
    if ($LASTEXITCODE) { throw 'Shared-library public API smoke test failed.' }
    & $contractOut
    if ($LASTEXITCODE) { throw 'Public API contract test failed.' }
}
if ($compilerArg) {
    & "$PSScriptRoot\validate_android_api.ps1" -Zig $compiler
    if ($LASTEXITCODE) { throw 'Android-target C ABI/core compilation check failed.' }
}
Write-Output 'PASS host C ABI smoke: initialization, frames, input, query hit/miss/error, malformed inputs, teardown'
