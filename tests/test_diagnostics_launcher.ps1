param()
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$validator = Join-Path $repoRoot 'tools\validate_diagnostics_launcher.ps1'
$fakeRoot = Join-Path $PSScriptRoot 'diagnostics_launcher'
$fakeAapt = Join-Path $fakeRoot 'FakeAapt.ps1'
$fakeSigner = Join-Path $fakeRoot 'FakeApkSigner.ps1'
$fakeAdb = Join-Path $fakeRoot 'FakeAdb.ps1'
$testRoot = Join-Path (Join-Path $env:TEMP 'opencode') ('diagnostics launcher tests ' + [Guid]::NewGuid().ToString('N'))
$apk = Join-Path $testRoot 'diagnostics debug.apk'
$adbLog = Join-Path $testRoot 'fake adb calls.jsonl'
$passed = 0
$failed = 0
$failures = @()

function Assert-True([bool]$Condition, [string]$Message) {
    if (!$Condition) { throw $Message }
}

function Reset-TestEnvironment {
    foreach ($name in @(
        'DIAGNOSTICS_LAUNCHER_ADB_LOG', 'DIAGNOSTICS_LAUNCHER_DEVICE_LIST',
        'DIAGNOSTICS_LAUNCHER_PACKAGE_STATE', 'DIAGNOSTICS_LAUNCHER_ADB_FAIL_ACTION',
        'DIAGNOSTICS_LAUNCHER_START_STATUS', 'DIAGNOSTICS_LAUNCHER_START_ACTIVITY',
        'DIAGNOSTICS_LAUNCHER_PACKAGE', 'DIAGNOSTICS_LAUNCHER_ACTIVITY',
        'DIAGNOSTICS_LAUNCHER_SIGNER_FAIL', 'DIAGNOSTICS_LAUNCHER_PERMISSION'
    )) { Remove-Item "Env:$name" -ErrorAction SilentlyContinue }
    $env:DIAGNOSTICS_LAUNCHER_ADB_LOG = $adbLog
    Remove-Item -LiteralPath $adbLog -Force -ErrorAction SilentlyContinue
}

function Invoke-LauncherValidator([string[]]$Arguments) {
    try {
        $namedArguments = @{}
        for ($index = 0; $index -lt $Arguments.Count; $index++) {
            $name = $Arguments[$index].TrimStart('-')
            if ($name -eq 'Install') {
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

function Read-AdbCalls {
    if (!(Test-Path -LiteralPath $adbLog)) { return @() }
    return @(Get-Content -LiteralPath $adbLog | ForEach-Object { ,(ConvertFrom-Json $_) })
}

New-Item -ItemType Directory -Path $testRoot -Force | Out-Null
[IO.File]::WriteAllText($apk, 'fake test APK; fake SDK tools only')

$baseArgs = @('-Apk', $apk, '-Aapt', $fakeAapt, '-ApkSigner', $fakeSigner, '-Adb', $fakeAdb)

Run-Test 'installed app launches without install by default' {
    $result = Invoke-LauncherValidator $baseArgs
    Assert-True $result.Success "Launcher validation failed: $($result.Error)"
    Assert-True ($result.Output -match 'already-installed app') 'Existing-install success was not reported.'
    $calls = @(Read-AdbCalls)
    Assert-True ($calls.Count -eq 4) "Expected devices, USB selection, package-list and start calls; received $($calls.Count)."
    Assert-True (($calls[1] -ccontains '-d') -and ($calls[1] -contains 'get-serialno')) 'USB selection must work without the usb: label.'
    Assert-True (($calls[2] -join ' ') -ceq '-s fixture-usb-one shell pm list packages --user current org.rdr04.diagnostics') 'Unexpected package query.'
    Assert-True (!($calls | Where-Object { $_ -contains 'install' })) 'The default path attempted installation.'
    Assert-True (($calls[3] -contains 'am') -and ($calls[3] -contains 'start') -and ($calls[3] -contains '-W')) 'The launcher was not started with am start -W.'
    Assert-True (($calls[3] -contains 'org.rdr04.diagnostics/org.rdr04.diagnostics.DiagnosticsActivity')) 'The exact diagnostics activity was not requested.'
    Assert-True ($result.Output -notmatch 'fixture-usb-one') 'The device serial leaked into output.'
}

Run-Test 'missing app is rejected without explicit install and without launch' {
    $env:DIAGNOSTICS_LAUNCHER_PACKAGE_STATE = 'missing'
    $result = Invoke-LauncherValidator $baseArgs
    Assert-True (!$result.Success -and $result.Error -match 'Use -Install') 'Missing app did not require explicit -Install.'
    $calls = @(Read-AdbCalls)
    Assert-True (!($calls | Where-Object { $_ -contains 'install' -or $_ -contains 'am' })) 'Missing-app default path installed or launched anything.'
}

Run-Test 'explicit install installs only the absent package then launches' {
    $env:DIAGNOSTICS_LAUNCHER_PACKAGE_STATE = 'missing'
    $result = Invoke-LauncherValidator ($baseArgs + @('-Install'))
    Assert-True $result.Success "Fresh install path failed: $($result.Error)"
    Assert-True ($result.Output -match 'freshly installed') 'Fresh-install success was not reported.'
    $calls = @(Read-AdbCalls)
    $installs = @($calls | Where-Object { $_ -contains 'install' })
    Assert-True ($installs.Count -eq 1) 'Expected exactly one fresh install.'
    Assert-True (($installs[0] -ccontains '-R') -and !($installs[0] -ccontains '-r')) 'Install was allowed to replace an existing package.'
    Assert-True (($installs[0] -join ' ') -cmatch '--user current ') 'Install should be restricted to the current user.'
    Assert-True ($calls[$calls.Count - 1] -contains 'am') 'The launcher was not started after installation.'
}

Run-Test '-Install never reinstalls an already installed package' {
    $result = Invoke-LauncherValidator ($baseArgs + @('-Install'))
    Assert-True $result.Success "Existing package launch failed: $($result.Error)"
    $calls = @(Read-AdbCalls)
    Assert-True (!($calls | Where-Object { $_ -contains 'install' })) '-Install attempted to overwrite a preexisting app.'
}

Run-Test 'invalid signature is rejected before device access or install' {
    $env:DIAGNOSTICS_LAUNCHER_SIGNER_FAIL = '1'
    $result = Invoke-LauncherValidator ($baseArgs + @('-Install'))
    Assert-True (!$result.Success -and $result.Error -match 'apksigner rejected') 'Invalid signature was not rejected.'
    Assert-True ((Read-AdbCalls).Count -eq 0) 'adb ran before signature verification passed.'
}

Run-Test 'unexpected package or launcher is rejected before device access' {
    $env:DIAGNOSTICS_LAUNCHER_PACKAGE = 'org.example.other'
    $result = Invoke-LauncherValidator ($baseArgs + @('-Install'))
    Assert-True (!$result.Success -and $result.Error -match 'package does not match') 'Unexpected APK package was not rejected.'
    Assert-True ((Read-AdbCalls).Count -eq 0) 'adb ran before package verification passed.'

    Reset-TestEnvironment
    $env:DIAGNOSTICS_LAUNCHER_ACTIVITY = 'org.rdr04.diagnostics.OtherActivity'
    $result = Invoke-LauncherValidator ($baseArgs + @('-Install'))
    Assert-True (!$result.Success -and $result.Error -match 'launcher does not match') 'Unexpected launcher activity was not rejected.'
    Assert-True ((Read-AdbCalls).Count -eq 0) 'adb ran before launcher verification passed.'
}

Run-Test 'ambiguous USB devices are rejected without install' {
    $env:DIAGNOSTICS_LAUNCHER_DEVICE_LIST = "List of devices attached`nfixture-usb-one device usb:1-1 model:Fixture_One`nfixture-usb-two device usb:1-2 model:Fixture_Two"
    $env:DIAGNOSTICS_LAUNCHER_PACKAGE_STATE = 'missing'
    $result = Invoke-LauncherValidator ($baseArgs + @('-Install'))
    Assert-True (!$result.Success -and $result.Error -match 'exactly one authorized physical USB') 'Ambiguous USB targets were not rejected.'
    $calls = @(Read-AdbCalls)
    Assert-True ($calls.Count -eq 2 -and $calls[1] -contains 'get-serialno') 'ADB proceeded beyond target selection.'
}

Run-Test 'ambiguous package state refuses installation' {
    $env:DIAGNOSTICS_LAUNCHER_PACKAGE_STATE = 'ambiguous'
    $result = Invoke-LauncherValidator ($baseArgs + @('-Install'))
    Assert-True (!$result.Success -and $result.Error -match 'Ambiguous diagnostics') 'Unknown package state did not fail closed.'
    Assert-True (@(Read-AdbCalls).Count -eq 3) 'Ambiguous listing caused installation or launch.'
}

Run-Test 'unexpected APK permission stops before device access' {
    $env:DIAGNOSTICS_LAUNCHER_PERMISSION = '1'
    $result = Invoke-LauncherValidator ($baseArgs + @('-Install'))
    Assert-True (!$result.Success -and $result.Error -match 'unexpectedly requests permissions') 'Unexpected permission was not rejected.'
    Assert-True (@(Read-AdbCalls).Count -eq 0) 'adb was contacted for an unexpected build.'
}

Run-Test 'explicit authorized device selects only that fake target' {
    $env:DIAGNOSTICS_LAUNCHER_DEVICE_LIST = "List of devices attached`nfixture-usb-one device usb:1-1 model:Fixture_One`nfixture-usb-two device usb:1-2 model:Fixture_Two"
    $result = Invoke-LauncherValidator ($baseArgs + @('-Serial', 'fixture-usb-two'))
    Assert-True $result.Success "Explicit-target validation failed: $($result.Error)"
    $calls = @(Read-AdbCalls)
    Assert-True ($calls[0] -contains 'devices') 'ADB device enumeration was not performed.'
    foreach ($call in @($calls | Select-Object -Skip 1)) {
        Assert-True ($call.Count -ge 2 -and $call[0] -eq '-s' -and $call[1] -eq 'fixture-usb-two') 'An adb operation did not remain pinned to the explicit fake serial.'
    }
}

Run-Test 'unauthorized explicit target is rejected before package operations' {
    $env:DIAGNOSTICS_LAUNCHER_DEVICE_LIST = "List of devices attached`nfixture-offline unauthorized usb:1-1 model:Fixture_Phone"
    $result = Invoke-LauncherValidator ($baseArgs + @('-Serial', 'fixture-offline'))
    Assert-True (!$result.Success -and $result.Error -match 'not connected and authorized') 'Unauthorized target was not rejected.'
    $calls = @(Read-AdbCalls)
    Assert-True ($calls.Count -eq 1 -and $calls[0] -contains 'devices') 'ADB queried or changed package state for an unauthorized device.'
}

Run-Test 'explicit emulator target is rejected' {
    $env:DIAGNOSTICS_LAUNCHER_DEVICE_LIST = "List of devices attached`nemulator-5554 device product:sdk model:sdk_gphone64_x86_64 device:generic transport_id:1"
    $result = Invoke-LauncherValidator ($baseArgs + @('-Serial', 'emulator-5554'))
    Assert-True (!$result.Success -and $result.Error -match 'not a physical Android device') 'An emulator was accepted as the target.'
    $calls = @(Read-AdbCalls)
    Assert-True ($calls.Count -eq 1 -and $calls[0] -contains 'devices') 'ADB proceeded beyond emulator rejection.'
}

Run-Test 'fresh install failure does not attempt launch or cleanup' {
    $env:DIAGNOSTICS_LAUNCHER_PACKAGE_STATE = 'missing'
    $env:DIAGNOSTICS_LAUNCHER_ADB_FAIL_ACTION = 'install'
    $result = Invoke-LauncherValidator ($baseArgs + @('-Install'))
    Assert-True (!$result.Success -and $result.Error -match 'installation failed') 'Install failure was not surfaced.'
    $calls = @(Read-AdbCalls)
    Assert-True (!($calls | Where-Object { $_ -contains 'am' -or $_ -contains 'uninstall' -or $_ -contains 'rmdir' })) 'Failed install triggered launch or cleanup.'
}

Run-Test 'failed or mismatched activity startup is rejected' {
    $env:DIAGNOSTICS_LAUNCHER_START_STATUS = 'timeout'
    $result = Invoke-LauncherValidator $baseArgs
    Assert-True (!$result.Success -and $result.Error -match 'successful diagnostics activity startup') 'Unsuccessful Activity Manager status was accepted.'

    Reset-TestEnvironment
    $env:DIAGNOSTICS_LAUNCHER_START_ACTIVITY = 'org.example.other/.OtherActivity'
    $result = Invoke-LauncherValidator $baseArgs
    Assert-True (!$result.Success -and $result.Error -match 'expected diagnostics launcher activity') 'Mismatched started activity was accepted.'
}

Write-Output "Diagnostics launcher offline tests: $passed passed, $failed failed."
if ($failures.Count) { $failures | ForEach-Object { Write-Output "  $_" } }
if ($failed) { exit 1 }
