param()
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$validator = Join-Path $repoRoot 'tools\validate_android_arm64.ps1'
$fixtureNdk = Join-Path $PSScriptRoot 'android_validator\synthetic_ndk'
$fakeCMakeSource = Join-Path $PSScriptRoot 'android_validator\FakeCMake.ps1'
$fakeAdbSource = Join-Path $PSScriptRoot 'android_validator\FakeAdb.ps1'
$testRoot = Join-Path (Join-Path $env:TEMP 'opencode') ('android validator tests ' + [Guid]::NewGuid().ToString('N'))
$fakeCMakeSpaced = Join-Path $testRoot 'fake CMake with spaces.ps1'
$fakeAdbSpaced = Join-Path $testRoot 'fake adb with spaces.ps1'
$ndkHome = Join-Path $testRoot 'NDK home with spaces'
$ndkRoot = Join-Path $testRoot 'NDK root alternate'
$ndkExplicit = Join-Path $testRoot 'NDK explicit'
$buildDir = Join-Path $testRoot 'build output with spaces'
$cmakeLog = Join-Path $testRoot 'cmake calls.jsonl'
$adbLog = Join-Path $testRoot 'adb calls.jsonl'
$passed = 0
$failed = 0
$failures = @()

function Assert-True([bool]$Condition, [string]$Message) {
    if (!$Condition) { throw $Message }
}

function Reset-TestEnvironment {
    foreach ($name in @(
        'ANDROID_NDK_HOME', 'ANDROID_NDK_ROOT', 'ANDROID_PLATFORM', 'CMAKE', 'RDR_ANDROID_BUILD_DIR',
        'ANDROID_VALIDATOR_CMAKE_LOG', 'ANDROID_VALIDATOR_CMAKE_FAIL', 'ANDROID_VALIDATOR_OMIT_ARTIFACTS',
        'ANDROID_VALIDATOR_AMBIGUOUS_ARTIFACT', 'ANDROID_VALIDATOR_ADB_LOG', 'ANDROID_VALIDATOR_ADB_FAIL_AT'
    )) { Remove-Item "Env:$name" -ErrorAction SilentlyContinue }
    $env:ANDROID_VALIDATOR_CMAKE_LOG = $cmakeLog
    $env:ANDROID_VALIDATOR_ADB_LOG = $adbLog
    Remove-Item -LiteralPath $cmakeLog, $adbLog -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $buildDir -Recurse -Force -ErrorAction SilentlyContinue
    $global:LASTEXITCODE = 0
}

function Invoke-Validator([string[]]$Arguments) {
    try {
        $namedArguments = @{}
        for ($index = 0; $index -lt $Arguments.Count; $index++) {
            $name = $Arguments[$index].TrimStart('-')
            if ($name -eq 'RunOnDevice') {
                $namedArguments[$name] = $true
            } else {
                $index++
                $namedArguments[$name] = $Arguments[$index]
            }
        }
        $output = @(& $validator @namedArguments 2>&1)
        return @{ Success = $true; Output = ($output -join "`n"); Error = '' }
    } catch {
        return @{ Success = $false; Output = ''; Error = $_.Exception.Message }
    }
}

function Run-Test([string]$Name, [scriptblock]$Body) {
    try {
        Reset-TestEnvironment
        & $Body
        $script:passed++
        Write-Output "PASS $Name"
    } catch {
        $script:failed++
        $script:failures += "${Name}: $($_.Exception.Message)"
        Write-Output "FAIL $Name`: $($_.Exception.Message)"
    }
}

function Read-Log([string]$Path) {
    if (!(Test-Path -LiteralPath $Path)) { return @() }
    return @(Get-Content -LiteralPath $Path | ForEach-Object { ConvertFrom-Json $_ })
}

function Install-TestNdk([string]$Path) {
    New-Item -ItemType Directory -Path (Split-Path -Parent (Join-Path $Path 'build\cmake\android.toolchain.cmake')) -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $fixtureNdk 'build\cmake\android.toolchain.cmake') `
        -Destination (Join-Path $Path 'build\cmake\android.toolchain.cmake') -Force
}

New-Item -ItemType Directory -Path $testRoot -Force | Out-Null
Copy-Item -LiteralPath $fakeCMakeSource -Destination $fakeCMakeSpaced
Copy-Item -LiteralPath $fakeAdbSource -Destination $fakeAdbSpaced
Install-TestNdk $ndkHome
Install-TestNdk $ndkRoot
Install-TestNdk $ndkExplicit

Run-Test 'explicit NDK/CMake precedence and paths with spaces' {
    $env:ANDROID_NDK_HOME = Join-Path $testRoot 'missing NDK home'
    $env:ANDROID_NDK_ROOT = Join-Path $testRoot 'missing NDK root'
    $env:CMAKE = Join-Path $testRoot 'missing CMake.ps1'
    $env:ANDROID_PLATFORM = 'android-29'
    $result = Invoke-Validator @('-Ndk', $ndkExplicit, '-CMake', $fakeCMakeSpaced, '-BuildDir', $buildDir, '-Platform', 'android-31')
    Assert-True $result.Success "Validator failed: $($result.Error)"
    $calls = @(Read-Log $cmakeLog)
    Assert-True ($calls.Count -eq 2) 'Expected configure and build calls.'
    Assert-True ($calls[0] -contains "-DCMAKE_TOOLCHAIN_FILE=$(Join-Path $ndkExplicit 'build\cmake\android.toolchain.cmake')") 'Explicit NDK was not forwarded.'
    Assert-True ($calls[0] -contains '-DANDROID_PLATFORM=android-31') 'Explicit platform did not override the environment.'
    Assert-True ($calls[0] -contains "-B") 'Configure call was not logged as expected.'
    Assert-True ($calls[0][([Array]::IndexOf($calls[0], '-B') + 1)] -eq $buildDir) 'Build path with spaces was split or changed.'
}

Run-Test 'NDK_HOME and CMAKE environment precedence, then NDK_ROOT fallback' {
    $env:ANDROID_NDK_HOME = $ndkHome
    $env:ANDROID_NDK_ROOT = $ndkRoot
    $env:CMAKE = $fakeCMakeSpaced
    $result = Invoke-Validator @('-BuildDir', $buildDir)
    Assert-True $result.Success "Validator failed with ANDROID_NDK_HOME: $($result.Error)"
    $calls = @(Read-Log $cmakeLog)
    Assert-True ($calls[0] -contains "-DCMAKE_TOOLCHAIN_FILE=$(Join-Path $ndkHome 'build\cmake\android.toolchain.cmake')") 'ANDROID_NDK_HOME did not take precedence over ANDROID_NDK_ROOT.'
    Assert-True ($calls[0] -contains '-DANDROID_PLATFORM=android-24') 'Default platform was not used.'

    Reset-TestEnvironment
    $env:ANDROID_NDK_ROOT = $ndkRoot
    $env:CMAKE = $fakeCMakeSpaced
    $result = Invoke-Validator @('-BuildDir', $buildDir)
    Assert-True $result.Success "Validator failed with ANDROID_NDK_ROOT: $($result.Error)"
    $calls = @(Read-Log $cmakeLog)
    Assert-True ($calls[0] -contains "-DCMAKE_TOOLCHAIN_FILE=$(Join-Path $ndkRoot 'build\cmake\android.toolchain.cmake')") 'ANDROID_NDK_ROOT fallback was not used.'
}

Run-Test 'malformed platform rejected before configure' {
    $result = Invoke-Validator @('-Ndk', $ndkExplicit, '-CMake', $fakeCMakeSpaced, '-BuildDir', $buildDir, '-Platform', 'android-24;bad')
    Assert-True (!$result.Success -and $result.Error -match 'Invalid Android platform') 'Malformed platform was not rejected.'
    Assert-True (!(Test-Path -LiteralPath $cmakeLog)) 'CMake should not run for a malformed platform.'
}

Run-Test 'missing NDK and missing synthetic toolchain rejected' {
    $result = Invoke-Validator @('-Ndk', (Join-Path $testRoot 'absent NDK'), '-CMake', $fakeCMakeSpaced, '-BuildDir', $buildDir)
    Assert-True (!$result.Success -and $result.Error -match 'Android NDK directory not found') 'Missing NDK was not reported.'
    $incompleteNdk = Join-Path $testRoot 'incomplete NDK'
    New-Item -ItemType Directory -Path $incompleteNdk -Force | Out-Null
    $result = Invoke-Validator @('-Ndk', $incompleteNdk, '-CMake', $fakeCMakeSpaced, '-BuildDir', $buildDir)
    Assert-True (!$result.Success -and $result.Error -match 'toolchain file is missing') 'Missing toolchain was not reported.'
}

Run-Test 'missing CMake rejected without falling back to environment' {
    $env:CMAKE = $fakeCMakeSpaced
    $result = Invoke-Validator @('-Ndk', $ndkExplicit, '-CMake', (Join-Path $testRoot 'absent CMake.ps1'), '-BuildDir', $buildDir)
    Assert-True (!$result.Success -and $result.Error -match 'CMake was not found') 'Missing explicit CMake was not reported.'
    Assert-True (!(Test-Path -LiteralPath $cmakeLog)) 'Fake CMake environment fallback unexpectedly ran.'
}

Run-Test 'configure failure surfaced' {
    $env:ANDROID_VALIDATOR_CMAKE_FAIL = 'configure'
    $result = Invoke-Validator @('-Ndk', $ndkExplicit, '-CMake', $fakeCMakeSpaced, '-BuildDir', $buildDir)
    Assert-True (!$result.Success -and $result.Error -match 'CMake configure failed') 'Configure failure was not surfaced.'
    Assert-True ((@(Read-Log $cmakeLog)).Count -eq 1) 'Build should not run after configure failure.'
}

Run-Test 'build failure surfaced' {
    $env:ANDROID_VALIDATOR_CMAKE_FAIL = 'build'
    $result = Invoke-Validator @('-Ndk', $ndkExplicit, '-CMake', $fakeCMakeSpaced, '-BuildDir', $buildDir)
    Assert-True (!$result.Success -and $result.Error -match 'cross-compilation failed') 'Build failure was not surfaced.'
}

Run-Test 'missing artifact rejected' {
    $env:ANDROID_VALIDATOR_OMIT_ARTIFACTS = 'shared'
    $result = Invoke-Validator @('-Ndk', $ndkExplicit, '-CMake', $fakeCMakeSpaced, '-BuildDir', $buildDir)
    Assert-True (!$result.Success -and $result.Error -match 'without all expected artifacts') 'Missing artifact was not reported.'
}

Run-Test 'ambiguous artifact rejected' {
    $env:ANDROID_VALIDATOR_AMBIGUOUS_ARTIFACT = 'static'
    $result = Invoke-Validator @('-Ndk', $ndkExplicit, '-CMake', $fakeCMakeSpaced, '-BuildDir', $buildDir)
    Assert-True (!$result.Success -and $result.Error -match 'Ambiguous Android build artifact') 'Ambiguous artifact was not reported.'
}

Run-Test 'adb remains opt-in and missing adb is safe' {
    $result = Invoke-Validator @('-Ndk', $ndkExplicit, '-CMake', $fakeCMakeSpaced, '-BuildDir', $buildDir, '-Adb', (Join-Path $testRoot 'absent adb.exe'))
    Assert-True $result.Success "Offline build failed: $($result.Error)"
    Assert-True (!(Test-Path -LiteralPath $adbLog)) 'adb ran without -RunOnDevice.'
    $result = Invoke-Validator @('-Ndk', $ndkExplicit, '-CMake', $fakeCMakeSpaced, '-BuildDir', $buildDir, '-RunOnDevice', '-Adb', (Join-Path $testRoot 'absent adb.exe'))
    Assert-True (!$result.Success -and $result.Error -match 'adb was not found') 'Missing adb was not reported.'
}

Run-Test 'serial forwarded to every fake adb invocation' {
    $serial = 'offline-device-123'
    $result = Invoke-Validator @('-Ndk', $ndkExplicit, '-CMake', $fakeCMakeSpaced, '-BuildDir', $buildDir, '-RunOnDevice', '-Adb', $fakeAdbSpaced, '-Serial', $serial)
    Assert-True $result.Success "Device opt-in fake run failed: $($result.Error)"
    $calls = @(Read-Log $adbLog)
    Assert-True ($calls.Count -eq 7) "Expected 7 fake adb calls, received $($calls.Count)."
    foreach ($call in $calls) {
        Assert-True ($call.Count -ge 3 -and $call[0] -eq '-s' -and $call[1] -eq $serial) 'Serial was not forwarded to an adb invocation.'
    }
}

Run-Test 'simulated adb push and smoke execution failures surfaced' {
    $env:ANDROID_VALIDATOR_ADB_FAIL_AT = '1'
    $result = Invoke-Validator @('-Ndk', $ndkExplicit, '-CMake', $fakeCMakeSpaced, '-BuildDir', $buildDir, '-RunOnDevice', '-Adb', $fakeAdbSpaced, '-Serial', 'offline')
    Assert-True (!$result.Success -and $result.Error -match 'Could not push static-linked smoke executable') 'Simulated adb push failure was not surfaced.'

    Reset-TestEnvironment
    $env:ANDROID_VALIDATOR_ADB_FAIL_AT = '3'
    $result = Invoke-Validator @('-Ndk', $ndkExplicit, '-CMake', $fakeCMakeSpaced, '-BuildDir', $buildDir, '-RunOnDevice', '-Adb', $fakeAdbSpaced, '-Serial', 'offline')
    Assert-True (!$result.Success -and $result.Error -match 'static-linked public API smoke test failed') 'Simulated device smoke failure was not surfaced.'
}

Write-Output "Android validator offline tests: $passed passed, $failed failed."
if ($failures.Count) { $failures | ForEach-Object { Write-Output "  $_" } }
if ($failed) { exit 1 }
