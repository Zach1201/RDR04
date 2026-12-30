$ErrorActionPreference = 'Stop'
$runner = (Resolve-Path (Join-Path $PSScriptRoot '..\tools\validate_headless.ps1')).Path
. $runner

$failures = New-Object 'System.Collections.Generic.List[string]'
Invoke-HeadlessCheck -Name 'synthetic success' -Failures $failures -Action {
    Assert-HeadlessExitCode -ExitCode 0 -Check 'synthetic child'
}
if ($failures.Count -ne 0) {
    throw 'A zero exit code was not reported as a successful check.'
}

Invoke-HeadlessCheck -Name 'synthetic nonzero exit' -Failures $failures -Action {
    Assert-HeadlessExitCode -ExitCode 23 -Check 'synthetic child'
}
if ($failures.Count -ne 1 -or
    $failures[0] -notmatch 'exited with code 23') {
    throw 'A nonzero child exit was not captured as a failed check.'
}

Invoke-HeadlessCheck -Name 'synthetic thrown error' -Failures $failures -Action {
    throw 'synthetic validator exception'
}
if ($failures.Count -ne 2 -or
    $failures[1] -notmatch 'synthetic validator exception') {
    throw 'A thrown validator error was not captured as a failed check.'
}

$missingZig = Join-Path $env:TEMP ('headless-missing-zig-' + [Guid]::NewGuid().ToString('N') + '.exe')
$missingCMake = 'headless-missing-cmake-' + [Guid]::NewGuid().ToString('N')
$powerShellExe = Join-Path $PSHOME 'powershell.exe'
$originalPath = $env:Path
try {
    # Keep an installed clang from making this a real build on another host.
    $env:Path = "$PSHOME;$env:SystemRoot\System32"
    $output = & $powerShellExe -NoProfile -ExecutionPolicy Bypass -File $runner `
        -Zig $missingZig -CMake $missingCMake
    $runnerExit = $LASTEXITCODE
} finally {
    $env:Path = $originalPath
}
if ($runnerExit -ne 1 -or $output -notcontains 'FAIL no headless checks could run with the available toolchain.') {
    throw 'The runner returned success when no validation checks were available.'
}

Write-Output 'PASS headless runner success, nonzero exit-code, thrown-error, and process-failure handling'
