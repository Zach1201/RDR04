param(
    [string]$IsoPath = (Join-Path $PSScriptRoot '..\Red Dead Revolver (USA).iso'),
    [string]$OutputDirectory = (Join-Path $PSScriptRoot '..\analysis')
)

$ErrorActionPreference = 'Stop'
$blockSize = 2048
$executableExtent = 387
$executableSize = 1828068

New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
$executablePath = Join-Path $OutputDirectory 'SLUS_205.00'

$stream = [IO.File]::OpenRead((Resolve-Path $IsoPath))
try {
    $stream.Position = [int64]$executableExtent * $blockSize
    $bytes = New-Object byte[] $executableSize
    $read = 0
    while ($read -lt $bytes.Length) {
        $count = $stream.Read($bytes, $read, $bytes.Length - $read)
        if ($count -eq 0) { throw "Unexpected end of ISO while reading executable." }
        $read += $count
    }
}
finally {
    $stream.Dispose()
}

[IO.File]::WriteAllBytes($executablePath, $bytes)

function U16([byte[]]$b, [int]$o) { [BitConverter]::ToUInt16($b, $o) }
function U32([byte[]]$b, [int]$o) { [BitConverter]::ToUInt32($b, $o) }
function Hex32([uint32]$v) { '0x{0:X8}' -f $v }

if ($bytes[0] -ne 0x7F -or [Text.Encoding]::ASCII.GetString($bytes[1..3]) -ne 'ELF') {
    throw 'Extracted file is not an ELF executable.'
}

$header = [ordered]@{
    magic       = [Text.Encoding]::ASCII.GetString($bytes[1..3])
    class       = $bytes[4]
    data        = $bytes[5]
    type        = U16 $bytes 16
    machine     = U16 $bytes 18
    entry       = Hex32 (U32 $bytes 24)
    programOffset = U32 $bytes 28
    sectionOffset = U32 $bytes 32
    flags       = Hex32 (U32 $bytes 36)
    programEntrySize = U16 $bytes 42
    programCount = U16 $bytes 44
    sectionEntrySize = U16 $bytes 46
    sectionCount = U16 $bytes 48
    sectionNameIndex = U16 $bytes 50
    sourceIsoExtent = $executableExtent
    sourceIsoSize = $executableSize
}

$header | ConvertTo-Json | Set-Content -Encoding utf8 (Join-Path $OutputDirectory 'elf-header.json')
$header | Format-List

$programHeaders = for ($i = 0; $i -lt $header.programCount; $i++) {
    $o = $header.programOffset + ($i * $header.programEntrySize)
    [ordered]@{
        index = $i
        type = Hex32 (U32 $bytes $o)
        fileOffset = Hex32 (U32 $bytes ($o + 4))
        virtualAddress = Hex32 (U32 $bytes ($o + 8))
        physicalAddress = Hex32 (U32 $bytes ($o + 12))
        fileSize = U32 $bytes ($o + 16)
        memorySize = U32 $bytes ($o + 20)
        flags = Hex32 (U32 $bytes ($o + 24))
        alignment = Hex32 (U32 $bytes ($o + 28))
    }
}
$programHeaders | ConvertTo-Json | Set-Content -Encoding utf8 (Join-Path $OutputDirectory 'program-headers.json')

$sectionStringHeaderOffset = $header.sectionOffset + ($header.sectionNameIndex * $header.sectionEntrySize)
$sectionStringOffset = U32 $bytes ($sectionStringHeaderOffset + 16)
$sectionStringSize = U32 $bytes ($sectionStringHeaderOffset + 20)
$sectionStrings = $bytes[$sectionStringOffset..($sectionStringOffset + $sectionStringSize - 1)]
function SectionName([byte[]]$strings, [uint32]$offset) {
    if ($offset -ge $strings.Length) { return '' }
    $end = $offset
    while ($end -lt $strings.Length -and $strings[$end] -ne 0) { $end++ }
    [Text.Encoding]::ASCII.GetString($strings[$offset..($end - 1)])
}
$sections = for ($i = 0; $i -lt $header.sectionCount; $i++) {
    $o = $header.sectionOffset + ($i * $header.sectionEntrySize)
    [ordered]@{
        index = $i
        name = SectionName $sectionStrings (U32 $bytes $o)
        type = Hex32 (U32 $bytes ($o + 4))
        flags = Hex32 (U32 $bytes ($o + 8))
        address = Hex32 (U32 $bytes ($o + 12))
        fileOffset = Hex32 (U32 $bytes ($o + 16))
        size = U32 $bytes ($o + 20)
        alignment = U32 $bytes ($o + 32)
        entrySize = U32 $bytes ($o + 36)
    }
}
$sections | ConvertTo-Json | Set-Content -Encoding utf8 (Join-Path $OutputDirectory 'sections.json')
$programHeaders | Format-Table
$sections | Format-Table
Write-Host "Extracted: $executablePath"
