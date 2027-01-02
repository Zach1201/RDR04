param(
    [string]$Apk = (Join-Path $PSScriptRoot '..\analysis\diagnostics\rdr04-diagnostics-arm64.apk'),
    [string]$Sdk,
    [string]$BuildToolsVersion = '36.0.0',
    [string]$Aapt,
    [string]$ApkSigner,
    [string]$Adb = (Join-Path $PSScriptRoot '..\android_tools\platform-tools\adb.exe'),
    [string]$Serial,
    [switch]$Install
)
$ErrorActionPreference = 'Stop'
$packageName = 'org.rdr04.diagnostics'
$activityName = 'org.rdr04.diagnostics.DiagnosticsActivity'

if (!$Sdk) {
    $Sdk = if ($env:ANDROID_HOME) { $env:ANDROID_HOME } elseif ($env:ANDROID_SDK_ROOT) {
        $env:ANDROID_SDK_ROOT
    } else {
        Join-Path $HOME 'AppData\Local\Android\Sdk'
    }
}
$buildTools = Join-Path $Sdk "build-tools\$BuildToolsVersion"
if (!$Aapt) { $Aapt = Join-Path $buildTools 'aapt.exe' }
if (!$ApkSigner) { $ApkSigner = Join-Path $buildTools 'apksigner.bat' }

function Require-File([string]$Path, [string]$Description) {
    if (!(Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "$Description was not found: $Path"
    }
    return (Resolve-Path -LiteralPath $Path).Path
}

function Invoke-Tool([string]$Executable, [string[]]$Arguments, [string]$FailureMessage) {
    try {
        $global:LASTEXITCODE = 0
        # Windows PowerShell otherwise treats JDK warnings on stderr as
        # terminating errors even when verification exits successfully.
        $ErrorActionPreference = 'Continue'
        $lines = @(& $Executable @Arguments 2>&1)
        $exitCode = $LASTEXITCODE
    } catch {
        throw $FailureMessage
    }
    if ($exitCode -ne 0) { throw $FailureMessage }
    return (($lines | ForEach-Object { $_.ToString() }) -join "`n")
}

function Is-Emulator([string]$DeviceSerial, [string]$Details) {
    return ($DeviceSerial -match '^emulator-' -or
        $Details -match '(?i)(?:model|device):[^\s]*(?:emulator|sdk_gphone|android_sdk)')
}

function Select-Device([string]$DevicesText, [string]$RequestedSerial) {
    $devices = @()
    foreach ($line in ($DevicesText -split "`r?`n")) {
        if ($line -match '^\s*(\S+)\s+(device|unauthorized|offline)\b(.*)$') {
            $devices += [PSCustomObject]@{
                Serial = $Matches[1]
                State = $Matches[2]
                Details = $Matches[3]
            }
        }
    }

    if ($RequestedSerial) {
        $serialMatches = @($devices | Where-Object { $_.Serial -ceq $RequestedSerial })
        if ($serialMatches.Count -ne 1 -or $serialMatches[0].State -ne 'device') {
            throw 'The explicitly selected device is not connected and authorized.'
        }
        if (Is-Emulator $serialMatches[0].Serial $serialMatches[0].Details) {
            throw 'The selected target is not a physical Android device.'
        }
        return $serialMatches[0].Serial
    }

    # Windows adb devices -l can omit usb: entirely. Let adb select the
    # unique USB transport, then check its authorization in the listing.
    $failure = 'Expected exactly one authorized physical USB device; connect one or pass -Serial.'
    $usbSerial = Invoke-Tool $adbPath @('-d', 'get-serialno') $failure
    if (!$usbSerial -or $usbSerial -match '\s') { throw $failure }
    return Select-Device $DevicesText $usbSerial
}

$apkPath = Require-File $Apk 'Diagnostics APK'
$aaptPath = Require-File $Aapt 'Android SDK aapt tool'
$apkSignerPath = Require-File $ApkSigner 'Android SDK apksigner tool'
$adbPath = Require-File $Adb 'ADB executable'

# Verify integrity and inspect the local APK before any device operation.
$originalJavaHome = $env:JAVA_HOME
try {
    $jbr = Join-Path $PSScriptRoot '..\android_tools\Android Studio\jbr'
    if (!$env:JAVA_HOME -and (Test-Path -LiteralPath "$jbr\bin\java.exe")) {
        $env:JAVA_HOME = (Resolve-Path -LiteralPath $jbr).Path
    }
    $null = Invoke-Tool $apkSignerPath @('verify', '--verbose', $apkPath) `
        'Android SDK apksigner rejected the diagnostics APK or could not run. Check JAVA_HOME.'
} finally {
    $env:JAVA_HOME = $originalJavaHome
}
$badging = Invoke-Tool $aaptPath @('dump', 'badging', $apkPath) `
    'Android SDK aapt could not inspect the diagnostics APK.'
$packageMatches = [regex]::Matches($badging, "(?m)^package: name='([^']+)'")
$activityMatches = [regex]::Matches($badging, "(?m)^launchable-activity: name='([^']+)'")
if ($packageMatches.Count -ne 1 -or $packageMatches[0].Groups[1].Value -cne $packageName) {
    throw 'Diagnostics APK package does not match the expected package.'
}
if ($activityMatches.Count -ne 1 -or $activityMatches[0].Groups[1].Value -cne $activityName) {
    throw 'Diagnostics APK launcher does not match the expected activity.'
}
if ($badging -match '(?m)^uses-permission') {
    throw 'Diagnostics APK unexpectedly requests permissions.'
}

$deviceListing = Invoke-Tool $adbPath @('devices', '-l') 'Could not query adb device authorization state.'
$selectedSerial = Select-Device $deviceListing $Serial
$adbTarget = @('-s', $selectedSerial)
$installedOutput = Invoke-Tool $adbPath ($adbTarget + @('shell', 'pm', 'list', 'packages', '--user', 'current', $packageName)) `
    'Could not safely determine whether the diagnostics package is installed.'
$installed = $installedOutput -ceq "package:$packageName"
if (!$installed -and $installedOutput) {
    throw 'Ambiguous diagnostics package state; installation refused.'
}

if (!$installed) {
    if (!$Install) {
        throw 'Diagnostics app is not installed. Use -Install to install the verified local APK.'
    }
    # Package Manager can allow replacement by default. Explicitly forbid it.
    $installOutput = Invoke-Tool $adbPath ($adbTarget + @('install', '-R', '--user', 'current', $apkPath)) `
        'Fresh diagnostics APK installation failed; no replacement or cleanup was attempted.'
    if ($installOutput -cnotmatch '(?m)^Success\s*$') { throw 'Android did not confirm installation.' }
}

$component = "$packageName/$activityName"
$startOutput = Invoke-Tool $adbPath ($adbTarget + @(
    'shell', 'am', 'start', '-W', '-n', $component
)) 'Android Activity Manager failed to start the diagnostics launcher.'
if (![regex]::IsMatch($startOutput, '(?m)^Status:\s*ok\s*$')) {
    throw 'Activity Manager did not report a successful diagnostics activity startup.'
}
$startedActivities = [regex]::Matches($startOutput, '(?m)^Activity:\s*(\S+)')
$matchingActivity = $false
foreach ($started in $startedActivities) {
    $value = $started.Groups[1].Value
    $parts = $value -split '/', 2
    if ($parts.Count -ne 2 -or $parts[0] -cne $packageName) { continue }
    $className = $parts[1]
    if ($className.StartsWith('.')) { $className = "$packageName$className" }
    if ($className -ceq $activityName) { $matchingActivity = $true }
}
if (!$matchingActivity) {
    throw 'Activity Manager did not confirm the expected diagnostics launcher activity.'
}

if ($installed) {
    Write-Output 'PASS diagnostics launcher started from the already-installed app; no install or app-data changes were made.'
} else {
    Write-Output 'PASS freshly installed diagnostics launcher started; the app remains installed.'
}
