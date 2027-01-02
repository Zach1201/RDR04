# Offline adb double for test_diagnostics_launcher.ps1. Never contacts a device.
$allArgs = @($args)
if (!$env:DIAGNOSTICS_LAUNCHER_ADB_LOG) { throw 'DIAGNOSTICS_LAUNCHER_ADB_LOG is required.' }
Add-Content -LiteralPath $env:DIAGNOSTICS_LAUNCHER_ADB_LOG -Value (ConvertTo-Json -InputObject $allArgs -Compress)

$action = 'other'
if ($allArgs -contains 'devices') { $action = 'devices' }
elseif ($allArgs -contains 'install') { $action = 'install' }
elseif ($allArgs -contains 'get-serialno') { $action = 'usb-serial' }
elseif ($allArgs -contains 'packages') { $action = 'package-list' }
elseif ($allArgs -contains 'am') { $action = 'start' }
if ($env:DIAGNOSTICS_LAUNCHER_ADB_FAIL_ACTION -eq $action) {
    $global:LASTEXITCODE = 23
    return
}

switch ($action) {
    'devices' {
        $listing = if ($env:DIAGNOSTICS_LAUNCHER_DEVICE_LIST) {
            $env:DIAGNOSTICS_LAUNCHER_DEVICE_LIST
        } else {
            "List of devices attached`nfixture-usb-one device product:fake model:Fixture_Phone device:fixture transport_id:1"
        }
        Write-Output $listing
    }
    'usb-serial' {
        if ($allArgs[0] -cne '-d' -or $env:DIAGNOSTICS_LAUNCHER_DEVICE_LIST -match 'fixture-usb-two') {
            $global:LASTEXITCODE = 1
            return
        }
        Write-Output 'fixture-usb-one'
    }
    'package-list' {
        if ($env:DIAGNOSTICS_LAUNCHER_PACKAGE_STATE -eq 'ambiguous') {
            Write-Output 'package:org.rdr04.diagnostics.extra'
        } elseif ($env:DIAGNOSTICS_LAUNCHER_PACKAGE_STATE -ne 'missing') {
            Write-Output 'package:org.rdr04.diagnostics'
        }
    }
    'install' {
        Write-Output 'Success'
    }
    'start' {
        $status = if ($env:DIAGNOSTICS_LAUNCHER_START_STATUS) { $env:DIAGNOSTICS_LAUNCHER_START_STATUS } else { 'ok' }
        $activity = if ($env:DIAGNOSTICS_LAUNCHER_START_ACTIVITY) {
            $env:DIAGNOSTICS_LAUNCHER_START_ACTIVITY
        } else {
            'org.rdr04.diagnostics/.DiagnosticsActivity'
        }
        Write-Output 'Starting: Intent { cmp=org.rdr04.diagnostics/.DiagnosticsActivity }'
        Write-Output "Status: $status"
        Write-Output "Activity: $activity"
        Write-Output 'WaitTime: 113'
        Write-Output 'Complete'
    }
    default { $global:LASTEXITCODE = 1; return }
}
$global:LASTEXITCODE = 0
