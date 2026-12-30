# Offline adb double for test_android_validator.ps1. Never contacts a device.
$allArgs = @($args)
if (!$env:ANDROID_VALIDATOR_ADB_LOG) { throw 'ANDROID_VALIDATOR_ADB_LOG is required.' }
$logEntry = ConvertTo-Json -InputObject $allArgs -Compress
Add-Content -LiteralPath $env:ANDROID_VALIDATOR_ADB_LOG -Value $logEntry

$callNumber = 1
if (Test-Path -LiteralPath $env:ANDROID_VALIDATOR_ADB_LOG) {
    $callNumber = @(Get-Content -LiteralPath $env:ANDROID_VALIDATOR_ADB_LOG).Count
}
if ($env:ANDROID_VALIDATOR_ADB_FAIL_AT -and $callNumber -eq [int]$env:ANDROID_VALIDATOR_ADB_FAIL_AT) {
    $global:LASTEXITCODE = 23
    return
}
$global:LASTEXITCODE = 0
