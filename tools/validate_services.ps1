$ErrorActionPreference = 'Stop'
if (!$image -or !$bin) {
    . "$PSScriptRoot\trace_game_loop.ps1"
}
if (!$exe) { $exe = "$PSScriptRoot\..\analysis\update-test.exe" }

$reference=@(
    & powershell -NoProfile -ExecutionPolicy Bypass -File `
        "$PSScriptRoot\..\analysis\probe-services.ps1" |
        Where-Object { $_ -match '^(angular-cap|linear-cap|rotation|reset) ' } |
        ForEach-Object { "$_" -replace '\b[0-9A-F]{8}=', '' }
)
if ($LASTEXITCODE) { throw 'MIPS service probe failed' }
$actual=@(
    & $exe $bin services |
        ForEach-Object { "$_" }
)
if ($LASTEXITCODE) { throw "Native service test failed: $LASTEXITCODE" }
if (($reference -join ',') -cne ($actual -join ',')) {
    throw "Service trace mismatch: MIPS [$($reference -join ',')] native [$($actual -join ',')]"
}
Write-Output 'PASS four derived helper services; side effects match the MIPS probe'
