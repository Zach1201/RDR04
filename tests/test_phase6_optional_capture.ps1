# Exercise only the optional runner. Python validator tests cover file contents.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\tools\validate_phase6.ps1"
$root = Join-Path ([IO.Path]::GetTempPath()) ("phase6-" + [guid]::NewGuid().ToString('N'))
$capture = Join-Path $root 'temporary capture'
$calls = New-Object 'System.Collections.Generic.List[string]'
$audits = @('descriptor_alignment','capture_timing','record_remaps','descriptor_heads')

function py {
    $name = (Split-Path -Leaf $args[2]) -replace '^check_|\.py$',''
    if ($name -eq 'descriptor_heads') {
        if ($args[3] -ne '--require-observed' -or
            $args[4] -ne (Join-Path $capture 'descriptor_heads.jsonl')) {
            throw 'Descriptor observations must be required'
        }
    } elseif ($args[3] -ne $capture) { throw 'Wrong audit directory' }
    $calls.Add($name)
    $script:LASTEXITCODE = [int]($name -eq $failAudit)
}

function Run-Suite([string]$Name, [string[]]$Options) {
    if ($Name -ne 'api_parity' -or ($Options -join '|') -ne "-Zig|fake|-Capture|$capture") {
        throw 'Unexpected suite or capture arguments'
    }
    $calls.Add($Name)
}

function Assert-Rejection([string]$pattern) {
    $calls.Clear()
    try { Test-OptionalCapture $capture 'fake' } catch {
        if ($_.Exception.Message -notmatch $pattern) { throw }
        if ($calls.Contains('api_parity')) { throw 'Ran parity after a failed audit' }
        return
    }
    throw "Expected rejection matching $pattern"
}

New-Item -ItemType Directory -Path $root | Out-Null
try {
    if ((Test-OptionalCapture $capture 'fake') -notmatch '^SKIP ' -or $calls.Count) {
        throw 'An absent directory should skip all optional checks'
    }
    Set-Content -LiteralPath $capture -Value 'not a directory'
    Assert-Rejection 'must be a directory'
    Remove-Item -LiteralPath $capture
    New-Item -ItemType Directory -Path $capture | Out-Null
    foreach ($file in 'scene.csv','records.jsonl','descriptor_heads.jsonl') {
        Assert-Rejection "missing $file"
        $path = Join-Path $capture $file
        [IO.File]::WriteAllBytes($path, [byte[]]@())
        Assert-Rejection "empty $file"
        Set-Content -LiteralPath $path -Value 'mock input'
    }
    foreach ($failAudit in $audits) {
        Assert-Rejection 'Optional capture .*failed'
        if ($calls[-1] -ne $failAudit) { throw "Continued after $failAudit" }
    }
    $failAudit = $null
    $calls.Clear()
    if ((Test-OptionalCapture $capture 'fake') -notmatch '^PASS ' -or
        ($calls -join ',') -ne (($audits + 'api_parity') -join ',')) {
        throw "Unexpected optional suite order: $calls"
    }
    Write-Output 'PASS optional capture skip, invalid paths, missing/empty files, audit failures and parity order'
} finally {
    Remove-Item -LiteralPath $root -Recurse -Force
}
