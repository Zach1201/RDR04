# Inspect payload at 0x1600
$bytes = [System.IO.File]::ReadAllBytes("analysis\SLUS_205.00")
Write-Host "=== Payload at 0x1600 (first 256 16-bit values) ===" -ForegroundColor Cyan
$offset = 5920
$decoded = @()
for ($i = 0; $i -lt 256 -and ($offset + $i*2) -lt $bytes.Length; $i++) {
    $val = $bytes[$offset + $i] -bor ($bytes[$offset + $i + 1] -as [byte]) -shl 8
    $decoded += $val
}
Write-Host "Total 16-bit values read: $($decoded.Count)" -ForegroundColor Gray
Write-Host "" -ForegroundColor Gray
Write-Host "First 20 values (hex and decimal):" -ForegroundColor Cyan
for ($i = 0; $i -lt 20; $i++) {
    $hex = [string]::Format("{0:X4}", $decoded[$i])
    $dec = $decoded[$i]
    Write-Host "  [$i] $hex = $dec" -ForegroundColor Gray
}
Write-Host "" -ForegroundColor Gray
Write-Host "ASCII interpretation (low byte of each 16-bit value):" -ForegroundColor Cyan
$ascii = @()
for ($i = 0; $i -lt $decoded.Count; $i++) {
    $lowByte = $decoded[$i] -band 0xFF
    if ($lowByte -ge 32 -and $lowByte -le 126) {
        $ascii += [char]$lowByte
    } else {
        $ascii += "."
    }
}
$asciiStr = $ascii -join ""
Write-Host $asciiStr.Substring(0, [Math]::Min(160, $asciiStr.Length)) -ForegroundColor Gray
