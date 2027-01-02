param(
    [string]$Zig,
    [string]$CMake = 'cmake',
    [string]$Compiler,
    [string]$CTest = 'ctest',
    [string]$Generator,
    [string]$BuildDir,
    [switch]$HostOnly
)

function Resolve-HeadlessTool {
    param([string]$Name)
    if (!$Name) { return $null }
    if (Test-Path -LiteralPath $Name -PathType Leaf) {
        return (Resolve-Path -LiteralPath $Name).Path
    }
    $command = Get-Command $Name -ErrorAction SilentlyContinue
    if (!$command) { return $null }
    if ($command.Source) { return $command.Source }
    if ($command.Path) { return $command.Path }
    return $command.Name
}

function Assert-HeadlessExitCode {
    param(
        [int]$ExitCode,
        [Parameter(Mandatory=$true)][string]$Check
    )
    if ($ExitCode -ne 0) {
        throw "$Check exited with code $ExitCode."
    }
}

function Get-ZigHostOptions([string]$ZigExe, [string]$Ndk) {
    # Zig targets the Windows host. Only Make and the archive utilities come
    # from the NDK; never pass the Android toolchain file to this build.
    if (!$ZigExe -or !$Ndk) { return }
    $make = Join-Path $Ndk 'prebuilt\windows-x86_64\bin\make.exe'
    $bin = Join-Path $Ndk 'toolchains\llvm\prebuilt\windows-x86_64\bin'
    $ar = Join-Path $bin 'llvm-ar.exe'
    $ranlib = Join-Path $bin 'llvm-ranlib.exe'
    foreach ($path in $make, $ar, $ranlib) {
        if (!(Test-Path -LiteralPath $path -PathType Leaf)) { return }
    }
    @('-G','MinGW Makefiles',"-DCMAKE_MAKE_PROGRAM=$make",
      "-DCMAKE_C_COMPILER=$ZigExe",'-DCMAKE_C_COMPILER_ARG1=cc',
      "-DCMAKE_AR=$ar","-DCMAKE_RANLIB=$ranlib")
}

function Assert-HeadlessTestCount {
    param(
        [AllowEmptyCollection()][object[]]$Listing,
        [Parameter(Mandatory=$true)][string]$Check
    )
    $testCount = @($Listing | Where-Object { "$_" -match '^\s*Test\s+#\d+:' }).Count
    if ($testCount -eq 0) {
        throw "$Check selected no tests. Check CTest registration and labels."
    }
    return $testCount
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
    $cmakeExe = Resolve-HeadlessTool $CMake
    $ctestExe = Resolve-HeadlessTool $CTest
    if (!$Compiler -and $env:CC) { $Compiler = $env:CC }
    $compilerExe = Resolve-HeadlessTool $Compiler
    if (!$compilerExe) {
        foreach ($candidate in @('clang','gcc','cc')) {
            $compilerExe = Resolve-HeadlessTool $candidate
            if ($compilerExe) { break }
        }
    }

    if ($HostOnly) {
        if (!$cmakeExe) {
            Write-Output "FAIL host-only validation requires CMake 3.16+; '$CMake' was not found. Install CMake or pass -CMake with its executable path."
            exit 2
        }
        if (!$ctestExe) {
            Write-Output "FAIL host-only validation requires CTest; '$CTest' was not found. Install the CMake testing tools or pass -CTest with its executable path."
            exit 2
        }
        if (!$compilerExe) {
            Write-Output 'FAIL host-only validation requires a C11-capable Clang or GCC compiler. Install one, set CC, or pass -Compiler with its executable path.'
            exit 2
        }

        $outputDir = Join-Path (Join-Path $root 'analysis') 'headless'
        if (!$BuildDir) { $BuildDir = Join-Path $outputDir 'cmake-host' }
        $BuildDir = [IO.Path]::GetFullPath($BuildDir)
        $failures = New-Object 'System.Collections.Generic.List[string]'

        $configureArgs = @('-S',$root,'-B',$BuildDir)
        if ($Generator) { $configureArgs += @('-G',$Generator) }
        $configureArgs += @("-DCMAKE_C_COMPILER=$compilerExe",'-DCMAKE_BUILD_TYPE=Release','-DBUILD_TESTING=ON')
        $before = $failures.Count
        Invoke-HeadlessCheck -Name 'CMake configure (ISO-free host)' -Failures $failures -Action {
            & $cmakeExe @configureArgs
            Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'CMake configure'
        }
        if ($failures.Count -eq $before) {
            $before = $failures.Count
            Invoke-HeadlessCheck -Name 'build host test fixtures' -Failures $failures -Action {
                & $cmakeExe --build $BuildDir --config Release
                Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'CMake host build'
            }
        }
        if ($failures.Count -eq $before) {
            $before = $failures.Count
            Invoke-HeadlessCheck -Name 'CTest ISO-free suite' -Failures $failures -Action {
                Push-Location $BuildDir
                try {
                    $listedTests = & $ctestExe -N -C Release -L iso-free
                    Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'CTest ISO-free test listing'
                    $testCount = Assert-HeadlessTestCount -Listing $listedTests -Check 'CTest ISO-free suite'
                    Write-Output "CTest ISO-free tests registered: $testCount"
                    & $ctestExe --output-on-failure -C Release -L iso-free
                    Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'CTest ISO-free suite'
                } finally { Pop-Location }
            }
        }
        if ($failures.Count -gt 0) {
            foreach ($failure in $failures) { Write-Output "FAILURE: $failure" }
            exit 1
        }
        Write-Output "PASS HOST-ONLY ISO-free validation (compiler: $compilerExe; build: $BuildDir)"
        Write-Output 'SKIP Android-only checks: host-only mode does not require an Android NDK.'
        exit 0
    }

    if (![System.Runtime.InteropServices.RuntimeInformation]::IsOSPlatform(
            [System.Runtime.InteropServices.OSPlatform]::Windows)) {
        Write-Output 'FAIL the extended headless runner is Windows-only; use -HostOnly for portable CMake/CTest validation.'
        exit 2
    }
}

if ($MyInvocation.InvocationName -ne '.') {
    $ErrorActionPreference = 'Stop'
    $root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
    $outputDir = Join-Path $root 'analysis\headless'
    New-Item -ItemType Directory -Force -Path $outputDir | Out-Null
    $failures = New-Object 'System.Collections.Generic.List[string]'
    $checksRun = 0
    $checksSkipped = 0
    $powerShellExe = (Get-Process -Id $PID).Path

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
            (Join-Path $root 'native\ee_memory.c'),
            (Join-Path $root 'native\ee_cpu.c'),
            (Join-Path $root 'native\inflate.c'),
            (Join-Path $root 'native\lifecycle.c'),
            (Join-Path $root 'native\loader.c'),
            (Join-Path $root 'native\pose.c'),
            (Join-Path $root 'native\runtime.c'),
            (Join-Path $root 'native\scene.c'),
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
        $checksSkipped++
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
        $checksSkipped++
        Write-Output 'SKIP standalone AArch64 ELF checks: Zig is unavailable; host Clang alone is not configured for the Android target.'
    }

    $ndk = if ($env:ANDROID_NDK_HOME) { $env:ANDROID_NDK_HOME } else { $env:ANDROID_NDK_ROOT }
    $hostOptions = @()
    if ($clangCommand) {
        $hostOptions = @("-DCMAKE_C_COMPILER=$($clangCommand.Source)")
        $cmakeBuild = Join-Path $outputDir 'cmake-host'
    } elseif ($zigCommand -and $ndk) {
        $hostOptions = @(Get-ZigHostOptions $zigCommand $ndk)
        $cmakeBuild = Join-Path $outputDir 'cmake-host-zig'
    }
    if ($cmakeCommand -and $hostOptions.Count) {
        $cmakeExe = if ($cmakeCommand.Source) { $cmakeCommand.Source } else { $cmakeCommand.Name }
        $checksRun++
        Invoke-HeadlessCheck -Name 'CMake host build and CTest smoke/contract suite' -Failures $failures -Action {
            & $cmakeExe -S $root -B $cmakeBuild @hostOptions `
                '-DCMAKE_BUILD_TYPE=Release' '-DBUILD_TESTING=ON'
            Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'CMake configure'
            & $cmakeExe --build $cmakeBuild --config Release
            Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'CMake host build'
            $testOutput = & $cmakeExe --build $cmakeBuild --config Release --target test 2>&1
            $testExitCode = $LASTEXITCODE
            $testText = $testOutput -join "`n"
            $testOutput | Write-Output
            if ($testText -match '(?i)No tests were found') {
                throw 'CMake/CTest run selected no tests.'
            }
            Assert-HeadlessExitCode -ExitCode $testExitCode -Check 'CMake/CTest'
        }
    } elseif (!$cmakeCommand) {
        $checksSkipped++
        Write-Output 'SKIP CMake/CTest host build: CMake is not installed or not on PATH.'
    } else {
        $checksSkipped++
        Write-Output 'SKIP CMake/CTest host build: supply host Clang or Zig with NDK Make and LLVM archive tools.'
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
            & $powerShellExe -NoProfile -ExecutionPolicy Bypass -File `
                (Join-Path $PSScriptRoot 'validate_scheduled_scene.ps1') -Zig $zigCommand
            Assert-HeadlessExitCode -ExitCode $LASTEXITCODE -Check 'Scheduled ARM64 scene'
        }
    } else {
        $checksSkipped++
        $missing = @()
        if (!$zigCommand) { $missing += 'Zig' }
        if ($zigCommand -and !$parityDeps) { $missing += $parityDependencyMessage }
        Write-Output ('SKIP public API parity: ' + ($missing -join '; ') + '.')
    }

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
        $checksSkipped++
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
    if ($checksSkipped -gt 0) {
        Write-Output "PASS PARTIAL ISO-free headless validation (checks run: $checksRun; optional checks skipped: $checksSkipped)."
    } else {
        Write-Output "PASS ISO-free headless validation (checks run: $checksRun; no optional checks skipped)."
    }
}
