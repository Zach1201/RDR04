# Offline SDK aapt double for test_diagnostics_launcher.ps1; never inspects a real APK.
$package = if ($env:DIAGNOSTICS_LAUNCHER_PACKAGE) { $env:DIAGNOSTICS_LAUNCHER_PACKAGE } else { 'org.rdr04.diagnostics' }
$activity = if ($env:DIAGNOSTICS_LAUNCHER_ACTIVITY) { $env:DIAGNOSTICS_LAUNCHER_ACTIVITY } else { 'org.rdr04.diagnostics.DiagnosticsActivity' }
Write-Output "package: name='$package' versionCode='1' versionName='1.0'"
Write-Output "launchable-activity: name='$activity' label='' icon=''"
if ($env:DIAGNOSTICS_LAUNCHER_PERMISSION) { Write-Output "uses-permission: name='android.permission.INTERNET'" }
$global:LASTEXITCODE = 0
