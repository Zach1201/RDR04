$ErrorActionPreference = 'Stop'
$runner = (Resolve-Path (Join-Path $PSScriptRoot '..\tools\validate_headless.ps1')).Path
. $runner

$fakeNdk = Join-Path ([IO.Path]::GetTempPath()) ("test ndk " + [guid]::NewGuid().ToString('N'))
try {
    $makeDir = Join-Path $fakeNdk 'prebuilt\windows-x86_64\bin'
    $llvmDir = Join-Path $fakeNdk 'toolchains\llvm\prebuilt\windows-x86_64\bin'
    New-Item -ItemType Directory -Path $makeDir,$llvmDir -Force | Out-Null
    New-Item -ItemType File -Path (Join-Path $makeDir 'make.exe'),(Join-Path $llvmDir 'llvm-ar.exe') | Out-Null
    if (@(Get-ZigHostOptions 'fake zig.exe' $fakeNdk).Count) { throw 'Accepted missing ranlib' }
    New-Item -ItemType File -Path (Join-Path $llvmDir 'llvm-ranlib.exe') | Out-Null
    $options = @(Get-ZigHostOptions 'fake zig.exe' $fakeNdk)
    if ($options.Count -ne 7 -or $options[1] -ne 'MinGW Makefiles' -or
        $options[3] -ne '-DCMAKE_C_COMPILER=fake zig.exe' -or
        $options[4] -ne '-DCMAKE_C_COMPILER_ARG1=cc' -or $options -match 'TOOLCHAIN_FILE') {
        throw "Unexpected Zig host options: $options"
    }
} finally {
    if (Test-Path -LiteralPath $fakeNdk) { Remove-Item -LiteralPath $fakeNdk -Recurse -Force }
}

$failures = New-Object 'System.Collections.Generic.List[string]'
$null = Invoke-HeadlessCheck -Name 'synthetic success' -Failures $failures -Action {
    Assert-HeadlessExitCode -ExitCode 0 -Check 'synthetic child'
}
if ($failures.Count -ne 0) {
    throw 'A zero exit code was not reported as a successful check.'
}

$registeredTestCount = Assert-HeadlessTestCount -Listing @('Test #1: smoke', 'Test #2: contract') `
    -Check 'synthetic CTest listing'
if ($registeredTestCount -ne 2) {
    throw 'The CTest listing helper did not count registered tests.'
}
$emptyTestListingRejected = $false
try {
    $null = Assert-HeadlessTestCount -Listing @('Total Tests: 0') -Check 'empty synthetic CTest listing'
} catch {
    if ($_.Exception.Message -notmatch 'selected no tests') { throw }
    $emptyTestListingRejected = $true
}
if (!$emptyTestListingRejected) {
    throw 'An empty CTest listing was incorrectly accepted.'
}

$null = Invoke-HeadlessCheck -Name 'synthetic nonzero exit' -Failures $failures -Action {
    Assert-HeadlessExitCode -ExitCode 23 -Check 'synthetic child'
}
if ($failures.Count -ne 1 -or $failures[0] -notmatch 'exited with code 23') {
    throw 'A nonzero child exit was not captured as a failed check.'
}

$null = Invoke-HeadlessCheck -Name 'synthetic thrown error' -Failures $failures -Action {
    throw 'synthetic validator exception'
}
if ($failures.Count -ne 2 -or $failures[1] -notmatch 'synthetic validator exception') {
    throw 'A thrown validator error was not captured as a failed check.'
}

if (Resolve-HeadlessTool ('missing-headless-tool-' + [Guid]::NewGuid().ToString('N'))) {
    throw 'An unavailable executable was incorrectly resolved.'
}

$powerShellCommand = Get-Command pwsh -ErrorAction SilentlyContinue
if (!$powerShellCommand) { $powerShellCommand = Get-Command powershell -ErrorAction SilentlyContinue }
if (!$powerShellCommand) { throw 'Could not locate PowerShell to test the runner process exit code.' }
$powerShellExe = if ($powerShellCommand.Source) { $powerShellCommand.Source } else { $powerShellCommand.Path }
$missingCMake = 'headless-missing-cmake-' + [Guid]::NewGuid().ToString('N')
$output = & $powerShellExe -NoProfile -File $runner -HostOnly `
    -CMake $missingCMake -CTest $missingCMake -Compiler $missingCMake 2>&1
$runnerExit = $LASTEXITCODE
$outputText = $output -join "`n"
if ($runnerExit -ne 2 -or $outputText -notmatch 'requires CMake 3\.16\+') {
    throw "The host-only runner did not report the missing CMake dependency clearly (exit $runnerExit): $outputText"
}

Write-Output 'PASS headless exit handling, CTest empty-suite rejection, tool detection, and dependency diagnostics'
