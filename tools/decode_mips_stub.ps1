param(
    [string]$Executable = (Join-Path $PSScriptRoot '..\analysis\SLUS_205.00'),
    [string]$Output = (Join-Path $PSScriptRoot '..\analysis\startup-mips.txt'),
    [int]$FileOffset = 0x1000,
    [int]$Length = 1496,
    [uint32]$VirtualAddress = 0x00800000
)

$ErrorActionPreference = 'Stop'
$b = [IO.File]::ReadAllBytes((Resolve-Path $Executable))
$r = @('zero','at','v0','v1','a0','a1','a2','a3','t0','t1','t2','t3','t4','t5','t6','t7','s0','s1','s2','s3','s4','s5','s6','s7','t8','t9','k0','k1','gp','sp','fp','ra')
function Reg([uint32]$n) { $r[$n -band 31] }
function S16([uint32]$n) {
    $v = $n -band 0xffff
    if ($v -ge 0x8000) { $v -= 0x10000 }
    $v
}
function Hex([uint32]$n) { '0x{0:X8}' -f $n }

$lines = for ($o = $FileOffset; $o -lt ($FileOffset + $Length); $o += 4) {
    $w = [BitConverter]::ToUInt32($b, $o)
    $op = $w -shr 26
    $rs = ($w -shr 21) -band 31
    $rt = ($w -shr 16) -band 31
    $rd = ($w -shr 11) -band 31
    $fn = $w -band 63
    $imm = S16 $w
    $text = switch ($op) {
        0 {
            switch ($fn) {
                0 { if ($w -eq 0) { 'nop' } else { "sll $(Reg $rd),$(Reg $rt),$(($w -shr 6)-band 31)" } }
                8 { "jr $(Reg $rs)" }
                9 { "jalr $(Reg $rd),$(Reg $rs)" }
                12 { "syscall" }
                15 { if ($w -eq 0x40f) { "sync.p" } else { "sync" } }
                17 { "mthi $(Reg $rs)" }
                19 { "mtlo $(Reg $rs)" }
                24 { "mult $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
                32 { "add $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
                33 { "addu $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
                34 { "sub $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
                35 { "subu $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
                36 { "and $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
                37 { "or $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
                38 { "xor $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
                39 { "nor $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
                11 { "movn $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
                10 { "movz $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
                43 { "sltu $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
                45 { "daddu $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
                42 { "slt $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
                2 { "srl $(Reg $rd),$(Reg $rt),$(($w -shr 6)-band 31)" }
                3 { "sra $(Reg $rd),$(Reg $rt),$(($w -shr 6)-band 31)" }
                4 { "sllv $(Reg $rd),$(Reg $rt),$(Reg $rs)" }
                6 { "srlv $(Reg $rd),$(Reg $rt),$(Reg $rs)" }
                7 { "srav $(Reg $rd),$(Reg $rt),$(Reg $rs)" }
                default { "special fn=$fn" }
            }
        }
        1 { if ($rt -eq 0) { "bltz $(Reg $rs),$imm" } elseif ($rt -eq 1) { "bgez $(Reg $rs),$imm" } elseif ($rt -eq 25) { "mtsah $(Reg $rs),$imm" } else { "regimm rt=$rt" } }
        2 { "j " + (Hex ((($w -band 0x03ffffff) -shl 2) -band 0x0fffffff)) }
        3 { "jal " + (Hex ((($w -band 0x03ffffff) -shl 2) -band 0x0fffffff)) }
        4 { "beq $(Reg $rs),$(Reg $rt),$imm" }
        5 { "bne $(Reg $rs),$(Reg $rt),$imm" }
        6 { "blez $(Reg $rs),$imm" }
        7 { "bgtz $(Reg $rs),$imm" }
        8 { "addi $(Reg $rt),$(Reg $rs),$imm" }
        9 { "addiu $(Reg $rt),$(Reg $rs),$imm" }
        10 { "slti $(Reg $rt),$(Reg $rs),$imm" }
        11 { "sltiu $(Reg $rt),$(Reg $rs),$imm" }
        12 { "andi $(Reg $rt),$(Reg $rs),0x{0:X4}" -f ($w -band 0xffff) }
        13 { "ori $(Reg $rt),$(Reg $rs),0x{0:X4}" -f ($w -band 0xffff) }
        14 { "xori $(Reg $rt),$(Reg $rs),0x{0:X4}" -f ($w -band 0xffff) }
        15 { "lui $(Reg $rt),0x{0:X4}" -f ($w -band 0xffff) }
        16 { if ($w -eq 0x42000038) { "ei" } elseif ($rs -eq 0) { "mfc0 $(Reg $rt),c0r$rd" } else { "cop0" } }
        17 {
            $fd = ($w -shr 6) -band 31
            if ($rs -eq 0) { "mfc1 $(Reg $rt),f$rd" }
            elseif ($rs -eq 4) { "mtc1 $(Reg $rt),f$rd" }
            elseif ($rs -eq 6) { "ctc1 $(Reg $rt),fcr$rd" }
            elseif ($rs -eq 8 -and $rt -le 3) { "$(@('bc1f','bc1t','bc1fl','bc1tl')[$rt]) $imm" }
            elseif ($rs -eq 16 -and $fn -eq 50) { "c.eq.s f$rd,f$rt" }
            elseif ($rs -eq 16 -and $fn -eq 52) { "c.lt.s f$rd,f$rt" }
            elseif ($rs -eq 16 -and $fn -eq 54) { "c.le.s f$rd,f$rt" }
            elseif ($rs -eq 16 -and $fn -eq 36) { "cvt.w.s f$fd,f$rd" }
            elseif ($rs -eq 20 -and $fn -eq 32) { "cvt.s.w f$fd,f$rd" }
            elseif ($rs -eq 16 -and $fn -le 3) { "$(@('add','sub','mul','div')[$fn]).s f$fd,f$rd,f$rt" }
            elseif ($rs -eq 16 -and $fn -eq 6) { "mov.s f$fd,f$rd" }
            elseif ($rs -eq 16 -and $fn -eq 24) { "adda.s f$rd,f$rt" }
            else { "cop1" }
        }
        20 { "beql $(Reg $rs),$(Reg $rt),$imm" }
        21 { "bnel $(Reg $rs),$(Reg $rt),$imm" }
        26 { "ldl $(Reg $rt),$imm($(Reg $rs))" }
        27 { "ldr $(Reg $rt),$imm($(Reg $rs))" }
        28 {
            if (($w -band 0x7ff) -eq 0x428) { "padduw $(Reg $rd),$(Reg $rs),$(Reg $rt)" }
            elseif ($fn -eq 17) { "mthi1 $(Reg $rs)" }
            elseif ($fn -eq 19) { "mtlo1 $(Reg $rs)" }
            else { "mmi fn=$fn" }
        }
        30 { "lq $(Reg $rt),$imm($(Reg $rs))" }
        31 { "sq $(Reg $rt),$imm($(Reg $rs))" }
        32 { "lb $(Reg $rt),$imm($(Reg $rs))" }
        33 { "lh $(Reg $rt),$imm($(Reg $rs))" }
        34 { "lwl $(Reg $rt),$imm($(Reg $rs))" }
        35 { "lw $(Reg $rt),$imm($(Reg $rs))" }
        36 { "lbu $(Reg $rt),$imm($(Reg $rs))" }
        37 { "lhu $(Reg $rt),$imm($(Reg $rs))" }
        38 { "lwr $(Reg $rt),$imm($(Reg $rs))" }
        40 { "sb $(Reg $rt),$imm($(Reg $rs))" }
        41 { "sh $(Reg $rt),$imm($(Reg $rs))" }
        43 { "sw $(Reg $rt),$imm($(Reg $rs))" }
        44 { "sdl $(Reg $rt),$imm($(Reg $rs))" }
        45 { "sdr $(Reg $rt),$imm($(Reg $rs))" }
        46 { "swr $(Reg $rt),$imm($(Reg $rs))" }
        49 { "lwc1 f$rt,$imm($(Reg $rs))" }
        55 { "ld $(Reg $rt),$imm($(Reg $rs))" }
        57 { "swc1 f$rt,$imm($(Reg $rs))" }
        63 { "sd $(Reg $rt),$imm($(Reg $rs))" }
        default { "opcode=$op" }
    }
    '{0:X8}: {1:X8}  {2}' -f ($VirtualAddress + ($o - $FileOffset)), $w, $text
}

$lines | Set-Content -Encoding utf8 $Output
Get-Content $Output
