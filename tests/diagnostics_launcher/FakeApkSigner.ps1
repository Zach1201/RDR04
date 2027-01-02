# Offline SDK apksigner double for test_diagnostics_launcher.ps1; never signs or reads an APK.
if ($env:DIAGNOSTICS_LAUNCHER_SIGNER_FAIL -eq '1') {
    $global:LASTEXITCODE = 19
    return
}
Write-Output 'Verifies'
$global:LASTEXITCODE = 0
