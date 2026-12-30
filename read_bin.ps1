$bytes = [System.IO.File]::ReadAllBytes("analysis/stage2.bin")
$base = 0x5071c8 - 0x100000
$offsets = @(0xA8, 0xAC, 0xB0, 0x108, 0x11C)
foreach ($offset in $offsets) {
    $abs = $base + $offset
    if ($abs -lt $bytes.Length) {
        # Read 4 bytes and convert to uint32 little-endian
        $b0 = $bytes[$abs]
        $b1 = $bytes[$abs + 1]
        $b2 = $bytes[$abs + 2]
        $b3 = $bytes[$abs + 3]
        $value = $b0 + ($b1 -band 255) * 256 + ($b2 -band 255) * 65536 + ($b3 -band 255) * 16777216
        $offHex = [Convert]::ToString($offset, 16).PadLeft(4, '0')
        $absHex = [Convert]::ToString($abs, 16).PadLeft(8, '0')
        $valHex = [Convert]::ToString($value, 16).PadLeft(8, '0').ToUpper()
        Write-Host "Offset 0x$offHex (abs 0x$absHex): 0x$valHex"
    } else {
        $offHex = [Convert]::ToString($offset, 16).PadLeft(4, '0')
        $absHex = [Convert]::ToString($abs, 16).PadLeft(8, '0')
        Write-Host "Offset 0x$offHex (abs 0x$absHex): OUT OF BOUNDS"
    }
}
