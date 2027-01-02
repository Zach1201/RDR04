# Offline CMake double for test_android_validator.ps1. Never invokes CMake or a compiler.
$allArgs = @($args)
if (!$env:ANDROID_VALIDATOR_CMAKE_LOG) { throw 'ANDROID_VALIDATOR_CMAKE_LOG is required.' }
$logEntry = ConvertTo-Json -InputObject $allArgs -Compress
Add-Content -LiteralPath $env:ANDROID_VALIDATOR_CMAKE_LOG -Value $logEntry

$isBuild = $allArgs -contains '--build'
$failureMode = $env:ANDROID_VALIDATOR_CMAKE_FAIL
if ($failureMode -eq 'configure' -and !$isBuild) {
    $global:LASTEXITCODE = 17
    return
}
if ($failureMode -eq 'build' -and $isBuild) {
    $global:LASTEXITCODE = 18
    return
}

if ($isBuild) {
    $buildIndex = [Array]::IndexOf($allArgs, '--build')
    if ($buildIndex -lt 0 -or $buildIndex + 1 -ge $allArgs.Count) { throw 'Fake CMake did not receive a build directory.' }
    $buildDir = $allArgs[$buildIndex + 1]
    $omit = @()
    if ($env:ANDROID_VALIDATOR_OMIT_ARTIFACTS) {
        $omit = @($env:ANDROID_VALIDATOR_OMIT_ARTIFACTS -split ',')
    }
    $artifacts = @(
        @{ Key = 'library'; Name = 'librdr_android.so' },
        @{ Key = 'static'; Name = 'rdr_api_smoke' },
        @{ Key = 'shared'; Name = 'rdr_api_shared_smoke' },
        @{ Key = 'contract'; Name = 'rdr_api_contract' }
    )
    foreach ($artifact in $artifacts) {
        if ($omit -contains $artifact.Key) { continue }
        $path = Join-Path $buildDir $artifact.Name
        $parent = Split-Path -Parent $path
        if (!(Test-Path -LiteralPath $parent)) { New-Item -ItemType Directory -Path $parent -Force | Out-Null }
        [IO.File]::WriteAllText($path, 'offline test artifact')
        if ($env:ANDROID_VALIDATOR_AMBIGUOUS_ARTIFACT -eq $artifact.Key) {
            $duplicateDir = Join-Path $buildDir 'duplicate-artifacts'
            New-Item -ItemType Directory -Path $duplicateDir -Force | Out-Null
            [IO.File]::WriteAllText((Join-Path $duplicateDir $artifact.Name), 'offline duplicate')
        }
    }
}
$global:LASTEXITCODE = 0
