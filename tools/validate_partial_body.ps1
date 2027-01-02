param([switch]$Arm64)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\trace_game_loop.ps1"

# Private synthetic reference: execute the entry loop through the return
# from 003EDD08. Stub the two owner services and use an empty contact list.
# Do run both 003EED68 producers, the partial wrapper, and the integrator.
# Replay each measured method input separately, without creating a schedule.
function Write-U32([int]$at, [uint32]$value) {
    [BitConverter]::GetBytes($value).CopyTo($ram,$at)
}
function Write-F32([int]$at, [single]$value) {
    [BitConverter]::GetBytes($value).CopyTo($ram,$at)
}
function Read-F32([int]$at) { [BitConverter]::ToSingle($ram,$at) }
function Snapshot([string]$phase) {
    $words = [uint32[]]::new(108)
    [Buffer]::BlockCopy($ram,$body,$words,0,432)
    $row = [ordered]@{phase=$phase; call=$case*10+$ordinal; counter=$case;
        manager=$manager; body=$body; pc=$method; words=$words}
    if ($phase -eq 'entry') {
        $row.dt_bits = [BitConverter]::ToUInt32([BitConverter]::GetBytes($f[12]),0)
        $row.body_slots = @{'24'=(Word 0x50c88c); '50'=(Word 0x50c8b8)}
    }
    $rows.Add(($row | ConvertTo-Json -Compress -Depth 4))
}
function Test-Entry([int]$case, [single]$scaleTime, [int]$expected) {
    $ram = New-Object byte[] 0x800000
    $image.CopyTo($ram,0x100000)
    $manager = 0x8000
    $entry = 0xa000
    $body = $entry+0x1c0
    Write-U32 ($manager+0xd4) $entry
    Write-U32 ($entry+4) 0x9000
    Write-U32 ($entry+8) 0x9100
    Write-U32 ($entry+0x1c) 0x9200
    Write-F32 0x4f7df0 0.03125
    Write-F32 0x4f7e24 $scaleTime
    Write-F32 0x73bf7c 1
    Write-F32 ($entry+0x13c) 0.125
    Write-U32 ($body+0x1ac) 0x50c868
    Write-U32 ($body+0x108) 0x12345601
    Write-F32 $body 2
    Write-F32 ($body+4) 0.5
    Write-F32 ($body+0x20) 100
    Write-F32 ($body+0x24) 100
    foreach ($k in 0..2) {
        Write-F32 (0x9100+16*$k) 1
        Write-F32 ($body+0x60+16*$k) 1
        Write-F32 ($body+8+4*$k) 1
        Write-F32 ($body+0x14+4*$k) 1
        Write-F32 ($body+0xc0+4*$k) ($k/8.0)
        Write-F32 ($body+0xd8+4*$k) ($k+1)
        Write-F32 ($body+0xe4+4*$k) ($k+10)
    }
    foreach ($k in 0..5) {
        Write-F32 ($body+0x28+4*$k) ($k-1.25)
        Write-F32 ($body+0x90+4*$k) ($k-2.5)
        Write-F32 ($body+0xa8+4*$k) ($k+0.125)
        Write-F32 ($body+0xf0+4*$k) ($k-0.375)
    }
    $r = New-Object long[] 32
    $f = New-Object single[] 32
    $r[4] = $manager; $r[29] = 0x7ff000
    $pc = 0x4566d8; $next = $pc+4
    $method = $ordinal = $partial = $integrations = $producers = $hooks = 0
    $finished = $false
    for ($i=0; $i -lt 20000; $i++) {
        if ($pc -in 0x456388,0x451780) {
            $hooks++
            $pc = $r[31]; $next = $pc+4
            continue
        }
        if ($pc -eq 0x3eed68) {
            if ($r[4] -ne $body) { throw 'Wrong pending force receiver' }
            $producers++
        }
        if ($pc -in 0x3ee270,0x3edd08) {
            if ($method -or $r[4] -ne $body) { throw 'Unexpected body call' }
            $method = $pc
            $ordinal++
            $before = Read-F32 ($body+0x1a4)
            $seconds = $f[12]
            if ($method -eq 0x3ee270) {
                if ($r[31] -ne 0x45692c -or $seconds -ne $f[20]) { throw 'Partial link/argument' }
                $partial++
            } elseif ($r[31] -ne 0x456e28 -or $seconds -ne $f[21]) { throw 'Final link/argument' }
            Snapshot entry
        }
        if ($pc -eq 0x3ede40) {
            $link = if ($method -eq 0x3ee270) { 0x3ee360 } else { 0x3eddd4 }
            if (!$method -or $r[4] -ne $body -or $r[31] -ne $link -or $f[12] -ne $seconds) {
                throw 'Unexpected integration receiver, argument or link'
            }
            $integrations++
        }
        if ($pc -in 0x45692c,0x456e28) {
            if (!$method -or $r[29] -ne 0x7feef0) { throw 'Missing body entry or unbalanced stack' }
            Snapshot return
            $offset = Read-F32 ($body+0x1a4)
            if ($pc -eq 0x456e28) {
                if ($method -ne 0x3edd08 -or $offset -ne 0) { throw 'Missing final reset' }
                $finished = $true
                break
            }
            if ($method -ne 0x3ee270 -or $offset -ne [single]($before+$seconds)) {
                throw 'Partial elapsed time mismatch'
            }
            $method = 0
        }
        . $stepInstruction
    }
    if (!$finished -or $partial -ne $expected -or $integrations -ne [Math]::Max(1,$expected) -or
        $hooks -ne 2*$expected -or $producers -ne 2*$expected -or
        (($seconds -gt $before) -ne ($expected -eq 0))) { throw "Unexpected timing path $case" }
    "Case $case partials=$partial final_f12=$seconds prior_offset=$before integrations=$integrations"
}

$rows = New-Object 'System.Collections.Generic.List[string]'
Test-Entry 1 0.015625 0
Test-Entry 2 0.016 0
Test-Entry 3 0.016666667 1
Test-Entry 4 0.032 1
Test-Entry 5 0.033333335 2
if ($rows.Count -ne 18) { throw 'Expected nine method pairs' }
$file = Join-Path $dir 'synthetic-partial-body.jsonl'
[IO.File]::WriteAllLines($file,$rows,[Text.UTF8Encoding]::new($false))
$options = @()
if ($Arm64) { $options += '--arm64' }
& py -3 -B "$PSScriptRoot\check_body_state.py" $file @options
if ($LASTEXITCODE) { throw 'Synthetic body comparison failed' }
'PASS synthetic entry timing and nine complete 108-word body comparisons; no live scheduling claim'
