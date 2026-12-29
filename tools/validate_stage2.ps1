$ErrorActionPreference = 'Stop'
$dir = (Resolve-Path "$PSScriptRoot\..\analysis").Path
$elf = Join-Path $dir 'SLUS_205.00'
$bin = Join-Path $dir 'stage2.bin'
$exe = Join-Path $dir 'Loader.exe'
$expected = 'D1756FECA6C1C4574AFC28B40A718EF68963C40A8B2AD019E880BC8F4ABCFC91'
if ((Get-FileHash $elf).Hash -ne '2101613BC97F3F34EB965FF1D7AF5ADF465D85058292F4AD7A3CB350CEBC8BAE') {
    throw 'Unexpected SLUS_205.00 revision'
}
& "$env:windir\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /optimize+ "/out:$exe" "$PSScriptRoot\MipsLoaderEmulator\Program.cs"
if ($LASTEXITCODE) { throw 'Loader compilation failed' }
foreach ($run in 1,2) {
    & $exe $dir
    if ($LASTEXITCODE) { throw "Loader run $run failed" }
    if ((Get-Item $bin).Length -ne 4497384 -or (Get-FileHash $bin).Hash -ne $expected) {
        throw "Stage 2 regression in run $run"
    }
}
function Listing($name, $start, $size) {
    & "$PSScriptRoot\decode_mips_stub.ps1" -Executable $bin -FileOffset ($start - 0x100000) `
        -Length $size -VirtualAddress $start -Output "$dir\$name.txt" | Out-Null
}
Listing stage2-entry 0x100000 256
Listing stage2-init 0x100100 320
Listing stage2-main-candidate 0x199218 96
Write-Output 'Both runs matched the local reference. Stage 2 listings refreshed.'
