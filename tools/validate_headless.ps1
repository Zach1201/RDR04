param(
    [string]$Zig,
    [string]$CMake = 'cmake'
)

function Assert-HeadlessExitCode {
    param(
        [int]$ExitCode,
        [Parameter(Mandatory=$true)][string]$Check
    )
    if ($ExitCode -ne 0) {
        throw "$Check exited with code $ExitCode."
    }
}

function Invoke-HeadlessCheck {
    param(
        [Parameter(Mandatory=$true)][string]$Name,
        [Parameter(Mandatory=$true)][scriptblock]$Action,
        [Parameter(Mandatory=$true)][AllowEmptyCollection()][System.Collections.Generic.List[string]]$Failures
    )
    try {
        & $Action
        Write-Output "PASS $Name"
    } catch {
        $message = "$Name`: $($_.Exception.Message)"
        $Failures.Add($message)
        Write-Output "FAIL $message"
    }
}

if ($MyInvocation.InvocationName -ne '.') {
    $ErrorActionPreference = 'Stop'
    $root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
    $outputDir = Join-Path $root 'analysis\headless'
    New-Item -ItemType Directory -Force -Path $outputDir | Out-Null
    $failures = New-Object 'System.Collections.Generic.List[string]'
    $checksRun = 0
    $powerShellExe = Join-Path $PSHOME 'powershell.exe'

    if (!$Zig) {
        if ($env:ZIG) { $Zig = $env:ZIG }
        else { $Zig = Join-Path $env:TEMP 'opencode\zig-x86_64-windows-0.14.1\zig.exe' }
    }
    $zigCommand = $null
    if (Test-Path -LiteralPath $Zig -PathType Leaf) {
        $zigCommand = (Resolve-Path -LiteralPath $Zig).Path
    } else {
        $zigOnPath = Get-Command $Zig -ErrorAction SilentlyContinue
        if ($zigOnPath) { $zigCommand = $zigOnPath.Source }
    }
    $clangCommand = Get-Command clang -ErrorAction SilentlyContinue
    $cmakeCommand = Get-Command $CMake -ErrorAction SilentlyContinue
    $compiler = if ($zigCommand) { 'Zig' } elseif ($clangCommand) { 'Clang' } else { $null }

    if ($compiler) {
        $checksRun++
        $hostArgs = @('-NoProfile','-ExecutionPolicy','Bypass','-File',
                      (Join-Path $PSScriptRoot 'validate_host_smoke.ps1'))
        if ($zigCommand) { $hostArgs += @('-Zig',$zigCommand) }
        Invoke-HeadlessCheck -Name 'host static/shared C ABI smoke' -Failures $failures -Action {
            & $powerShellExe @hostArgs
            Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'Host smoke validator'
        }

        $checksRun++
        $contractExe = Join-Path $outputDir 'rdr_api_contract.exe'
        $contractSources = @(
            (Join-Path $root 'native\assets.c'),
            (Join-Path $root 'native\geometry.c'),
            (Join-Path $root 'native\grid.c'),
            (Join-Path $root 'native\inflate.c'),
            (Join-Path $root 'native\lifecycle.c'),
            (Join-Path $root 'native\pose.c'),
            (Join-Path $root 'native\runtime.c'),
            (Join-Path $root 'native\simulation.c'),
            (Join-Path $root 'native\update.c'),
            (Join-Path $root 'native\vector.c'),
            (Join-Path $root 'native\android_api.c'),
            (Join-Path $root 'tests\native_api_contract.c')
        )
        $compilerArgs = @('-std=c11','-O2','-DNDEBUG','-Wall','-Wextra','-Werror',
                          '-ffp-contract=off',"-I$(Join-Path $root 'native')") +
                        $contractSources + @('-o',$contractExe)
        Invoke-HeadlessCheck -Name 'public C ABI contract fixture (optimized release)' -Failures $failures -Action {
            if ($zigCommand) { & $zigCommand cc @compilerArgs }
            else { & $clangCommand.Source @compilerArgs }
            Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'Contract fixture compilation'
            & $contractExe
            Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'Contract fixture'
        }
    } else {
        Write-Output 'SKIP host smoke and C ABI contract: install Zig or host Clang (or pass -Zig).'
    }

    if ($zigCommand) {
        $checksRun++
        $poseArgs = @('-NoProfile','-ExecutionPolicy','Bypass','-File',
                      (Join-Path $PSScriptRoot 'validate_pose.ps1'),'-Zig',$zigCommand)
        Invoke-HeadlessCheck -Name 'pose host fixture and AArch64 ELF validator' -Failures $failures -Action {
            & $powerShellExe @poseArgs
            Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'Pose/ELF validator'
        }

        $elfOutput = Join-Path $outputDir 'rdr-api-arm64.o'
        $elfArgs = @('-NoProfile','-ExecutionPolicy','Bypass','-File',
                     (Join-Path $PSScriptRoot 'validate_android_api.ps1'),
                     '-Zig',$zigCommand,'-Output',$elfOutput)
        $checksRun++
        Invoke-HeadlessCheck -Name 'Android-target C ABI/core AArch64 ELF validator' -Failures $failures -Action {
            & $powerShellExe @elfArgs
            Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'Android API ELF validator'
        }
    } else {
        Write-Output 'SKIP standalone AArch64 ELF checks: Zig is unavailable; host Clang alone is not configured for the Android target.'
    }

    if ($cmakeCommand -and $clangCommand) {
        $cmakeExe = if ($cmakeCommand.Source) { $cmakeCommand.Source } else { $cmakeCommand.Name }
        $cmakeBuild = Join-Path $outputDir 'cmake-host'
        $checksRun++
        Invoke-HeadlessCheck -Name 'CMake host build and CTest smoke/contract suite' -Failures $failures -Action {
            & $cmakeExe -S $root -B $cmakeBuild "-DCMAKE_C_COMPILER=$($clangCommand.Source)" `
                '-DCMAKE_BUILD_TYPE=Release' '-DBUILD_TESTING=ON'
            Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'CMake configure'
            & $cmakeExe --build $cmakeBuild --config Release `
                --target rdr_api_smoke rdr_api_shared_smoke rdr_api_contract
            Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'CMake host build'
            & $cmakeExe --build $cmakeBuild --config Release --target test
            Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'CMake/CTest'
        }
    } elseif (!$cmakeCommand) {
        Write-Output 'SKIP CMake/CTest host build: CMake is not installed or not on PATH.'
    } else {
        Write-Output 'SKIP CMake/CTest host build: host Clang is required by this project CMake configuration.'
    }

    # validate_api_parity.ps1 uses the Windows launcher and the project's
    # local dependency directory via check_assets_arm. Probe that same path.
    $pythonCommand = Get-Command py -ErrorAction SilentlyContinue
    $parityDeps = $false
    $parityDependencyMessage = 'Python launcher (py) is unavailable.'
    if ($zigCommand -and $pythonCommand) {
        $previousErrorAction = $ErrorActionPreference
        $ErrorActionPreference = 'SilentlyContinue'
        try {
            & $pythonCommand.Source -3 -B -c 'import sys; sys.path.insert(0,sys.argv[1]); import check_assets_arm' $PSScriptRoot 2>&1 | Out-Null
            $dependencyExit = $LASTEXITCODE
        } finally {
            $ErrorActionPreference = $previousErrorAction
        }
        if ($dependencyExit -eq 0) { $parityDeps = $true }
        else { $parityDependencyMessage = 'Python could not load check_assets_arm and its dependencies' }
    }
    if ($zigCommand -and $pythonCommand -and $parityDeps) {
        $checksRun++
        $parityScript = Join-Path $PSScriptRoot 'validate_api_parity.ps1'
        Invoke-HeadlessCheck -Name 'Windows/AArch64 public API parity' -Failures $failures -Action {
            & $powerShellExe -NoProfile -ExecutionPolicy Bypass -File $parityScript -Zig $zigCommand
            Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'Public API parity validator'
        }
    } else {
        $missing = @()
        if (!$zigCommand) { $missing += 'Zig' }
        if ($zigCommand -and !$parityDeps) { $missing += $parityDependencyMessage }
        Write-Output ('SKIP public API parity: ' + ($missing -join '; ') + '.')
    }

    $ndk = if ($env:ANDROID_NDK_HOME) { $env:ANDROID_NDK_HOME } else { $env:ANDROID_NDK_ROOT }
    if ($ndk -and $cmakeCommand) {
        $checksRun++
        $ndkArgs = @('-NoProfile','-ExecutionPolicy','Bypass','-File',
                     (Join-Path $PSScriptRoot 'validate_android_arm64.ps1'),'-Ndk',$ndk,
                     '-CMake',$cmakeCommand.Source,'-BuildDir',(Join-Path $outputDir 'android-arm64'))
        Invoke-HeadlessCheck -Name 'Android NDK ARM64 library cross-build (no device execution)' -Failures $failures -Action {
            & $powerShellExe @ndkArgs
            Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'Android NDK ARM64 validator'
        }
    } else {
        $ndkMissing = if (!$ndk) { 'ANDROID_NDK_HOME/ANDROID_NDK_ROOT is unset' } else { 'CMake is unavailable' }
        Write-Output "SKIP Android NDK shared-library build: $ndkMissing. Device execution is never requested."
    }

    Write-Output "Headless checks run: $checksRun; failures: $($failures.Count)."
    if ($checksRun -eq 0) {
        Write-Output 'FAIL no headless checks could run with the available toolchain.'
        exit 1
    }
    if ($failures.Count -gt 0) {
        foreach ($failure in $failures) { Write-Output "FAILURE: $failure" }
        exit 1
    }
    Write-Output 'PASS ISO-free headless validation suite.'
}
