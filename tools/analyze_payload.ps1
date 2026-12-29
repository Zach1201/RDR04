$elfPath = 'C:\Users\Zach\Documents\Random\analysis\SLUS_205.00'
$payloadOffset = 0x1600
$bytesToRead = 256

$data = [System.IO.File]::ReadAllBytes($elfPath)
$payload = $data[0..($bytesToRead - 1)]

Write-Host '=== Payload bytes at internal offset 0x1600 ==='
Write-Host 'File offset: 0x' + $payloadOffset.ToString('X')
Write-Host ''

Write-Host '16-bit LE values (as read by decoder):'
for ($i = 0; $i -lt $payload.Length; $i += 2) {
    $low = $payload[$i].ToString('X2')
    $high = $payload[$i + 1].ToString('X2')
    $pair = $low + $high
    Write-Host '0x' + $pair -NoNewline
    if (($i + 2) % 16 -eq 0) { Write-Host '' } else { Write-Host ' ' -NoNewline }
}
Write-Host ''

Write-Host ''
Write-Host 'ASCII of low bytes (what decoder uses):'
for ($i = 0; $i -lt $payload.Length; $i++) {
    $c = $payload[$i]
    if ($c -ge 32 -and $c -le 126) {
        $ascii = [char]$c
    } else {
        $ascii = '.'
    }
    Write-Host $ascii -NoNewline
    if (($i + 1) % 16 -eq 0) { Write-Host '' }
}
Write-Host ''

Write-Host ''
Write-Host '=== Simulating decoder output ==='
$output = New-Object int[] 256
for ($i = 0; $i -lt $payload.Length; $i += 2) {
    $le16 = $payload[$i] -bor ($payload[$i + 1] -shl 8)
    $lowByte = ($le16 -shr 7) -band 0x7F
    $transformed = ($lowByte -shl 1) -band 0xFF
    $xored = $transformed -bxor $i
    $output[$i / 2] = $xored
}

Write-Host 'First 64 output bytes (hex):'
$output[0..63] | ForEach-Object { '0x' + $_.ToString('X2') } | Write-Host -Separator ''

Write-Host ''
Write-Host 'First 64 output bytes (ASCII):'
for ($i = 0; $i -lt 64; $i++) {
    $c = $output[$i]
    if ($c -ge 32 -and $c -le 126) {
        $ascii = [char]$c
    } else {
        $ascii = '.'
    }
    Write-Host $ascii -NoNewline
    if (($i + 1) % 16 -eq 0) { Write-Host '' }
}
Write-Host ''

Write-Host ''
Write-Host '=== Full first 128 bytes of decoded output ==='
for ($i = 0; $i -lt 128; $i++) {
    $c = $output[$i]
    if ($c -ge 32 -and $c -le 126) {
        $ascii = [char]$c
    } else {
        $ascii = '.'
    }
    Write-Host '0x' + [int]$c.ToString('X2').PadLeft(2, '0') + '  ' + $ascii -NoNewline
    if (($i + 1) % 16 -eq 0) { Write-Host '' }
}
Write-Host ''
