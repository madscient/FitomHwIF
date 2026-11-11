# Writes N bytes to the Y8950 ADPCM RAM through the MGA and reads them back one command at a time.
# The usage and what was found with it are in README.md and ../plan.md (Japanese). ASCII only: Windows
# PowerShell 5.1 reads a file without a BOM in the ANSI code page.
#
#   powershell -ExecutionPolicy Bypass -File adpcmrb.ps1 -Image <y8950adpcm.bin> [-Port COM3] [-Slot 1]
#              [-Mode slow|script|overlap|poll] [-N 256] [-Reads 3]
#
# slow     one IOWR per byte (about 1 ms apart)
# script   plugin-like scripts (address, wait 4us, data, wait DataWaitUs), one script at a time
# overlap  the same scripts, the next one sent while the previous one runs (as the plugin does)
# poll     scripts that read the status before each byte, up to 8 times 4us apart, until BUF_RDY (bit3)
#
# Powers the slot on (SPON) and off (SPOFF). Never sends a break. Only for a port that is an MGA.
param(
    [Parameter(Mandatory)] [string]$Image,
    [string]$Port = 'COM3',
    [int]$Slot = 1,
    [ValidateSet('slow', 'script', 'overlap', 'poll')] [string]$Mode = 'slow',
    [int]$N = 256,
    [int]$Reads = 3,
    [int]$DataWaitUs = 4,
    [int]$PowerOnWaitMs = 3000
)
$img = [System.IO.File]::ReadAllBytes($Image)
$sp = New-Object System.IO.Ports.SerialPort $Port, 115200, 'None', 8, 'One'
$sp.DtrEnable = $true
$sp.RtsEnable = $true
# the MGA ends its lines with LF only; commands go out with CR LF like the plugin
$sp.NewLine = "`n"
$sp.ReadTimeout = 1500
$sp.Open()
Start-Sleep -Milliseconds 300
$null = $sp.ReadExisting()

function ReadResp {
    $out = @()
    while ($true) {
        try { $l = $sp.ReadLine().TrimEnd("`r") } catch { $out += '<timeout>'; break }
        $out += $l
        if ($l -eq 'OK' -or $l -eq 'FAIL' -or $l -like '*Error*' -or $l -like '*Unknown*' -or $l -like 'Bad*') { break }
    }
    return ,$out
}
function Cmd([string]$line, [switch]$Quiet) {
    $sp.Write("$line`r`n")
    $r = ReadResp
    if (-not $Quiet -or ($r[-1] -ne 'OK')) { "{0,-18} -> {1}" -f $line, ($r -join ' | ') }
}
function Reg([int]$r, [int]$v) {
    Cmd ('IOWR,C0,{0:X2}' -f $r) -Quiet
    Cmd ('IOWR,C1,{0:X2}' -f $v) -Quiet
}
# the same order as the plugin's loader (include/AdpcmLoader.hpp, loadAdpcmDelta)
function SetupMem([int]$mode, [int]$stop) {
    Reg 0x04 0x00; Reg 0x04 0x80
    Reg 0x07 0x01; Reg 0x07 $mode
    Reg 0x08 0x00
    Reg 0x09 0x00; Reg 0x0A 0x00
    Reg 0x0B ($stop -band 0xFF); Reg 0x0C ($stop -shr 8)
}
function EndMem { Reg 0x07 0x01; Reg 0x07 0x00 }
function ReadBack([int]$count, [int]$stop) {
    SetupMem 0x20 $stop
    Cmd 'IOWR,C0,0F' -Quiet
    $vals = New-Object System.Collections.Generic.List[int]
    for ($i = 0; $i -lt $count + 2; $i++) {
        $sp.Write("IORD,C1`r`n")
        $r = ReadResp
        $v = -1
        foreach ($l in $r) { if ($l -match ':\s*([0-9a-fA-F]{2})\s*$') { $v = [Convert]::ToInt32($Matches[1], 16) } }
        $vals.Add($v)
    }
    EndMem
    return ,$vals
}
function Report([string]$name, [byte[]]$want, $got) {
    # got[0..1] are the two dummy reads (they return the last byte written)
    $all = @($got)
    $g = $all[2..($all.Count - 1)]
    $eq = 0; for ($i = 0; $i -lt $want.Length; $i++) { if ($g[$i] -eq $want[$i]) { $eq++ } }
    # bytes missing from the stored sequence: walk both, skipping a wanted byte when it does not match
    $j = 0; $miss = 0
    for ($i = 0; $i -lt $want.Length -and $j -lt $g.Count; $i++) { if ($g[$j] -eq $want[$i]) { $j++ } else { $miss++ } }
    "== $name : same position $eq / $($want.Length), skipped while walking $miss, dummy reads " + ('{0:X2} {1:X2}' -f $all[0], $all[1])
    for ($k = 0; $k -lt [Math]::Min(48, $want.Length); $k += 16) {
        '  want ' + (($want[$k..($k + 15)] | ForEach-Object { '{0:X2}' -f $_ }) -join ' ')
        '  got  ' + (($g[$k..($k + 15)] | ForEach-Object { if ($_ -lt 0) { '--' } else { '{0:X2}' -f $_ } }) -join ' ')
    }
}
function Ins([System.Collections.Generic.List[byte]]$code, [int]$op, [int]$addr, [int]$data) {
    $code.AddRange([byte[]]($op, ($addr -shr 8), ($addr -band 0xFF), $data))
}
function Script([byte[]]$data, [int]$from, [int]$count, [int]$tries) {
    $code = New-Object System.Collections.Generic.List[byte]
    for ($i = $from; $i -lt $from + $count; $i++) {
        Ins $code 0x04 0xC0 0x0F; Ins $code 0x05 4 0
        for ($t = 0; $t -lt $tries; $t++) {
            # read status; AND 08 skips the jump while BUF_RDY is clear; the jump lands on the data write
            Ins $code 0x03 0xC0 0; Ins $code 0x07 0 0x08; Ins $code 0x0A 0 (4 * ($tries - $t) - 2); Ins $code 0x05 4 0
        }
        Ins $code 0x04 0xC1 $data[$i]; Ins $code 0x05 $DataWaitUs 0
    }
    Ins $code 0xFF 0 0
    return ,$code.ToArray()
}
function SendScript([int]$base, [byte[]]$code) {
    $h = [System.Text.Encoding]::ASCII.GetBytes(('BRCV,{0:X},{1:X}' -f $base, $code.Length) + "`r`n")
    $t = [System.Text.Encoding]::ASCII.GetBytes(('BSCR,{0:X},{1:X}' -f $base, $Slot) + "`r`n")
    $sp.Write($h, 0, $h.Length); $sp.Write($code, 0, $code.Length); $sp.Write($t, 0, $t.Length)
}

$stop = ($N - 1) -shr 2
$want = [byte[]]$img[0..($N - 1)]
try {
    Cmd 'HVER'
    Cmd 'SCHK'
    Cmd 'SPON'
    Cmd 'SRST'
    Cmd "SMWR,7FFF,01,$Slot"
    Cmd 'IORD,C0'
    Start-Sleep -Milliseconds $PowerOnWaitMs

    SetupMem 0x60 $stop
    if ($Mode -eq 'slow') {
        Cmd 'IOWR,C0,0F' -Quiet
        foreach ($b in $want) { Cmd ('IOWR,C1,{0:X2}' -f $b) -Quiet }
    } else {
        $tries = if ($Mode -eq 'poll') { 8 } else { 0 }
        $per = if ($Mode -eq 'poll') { 12 } else { 120 }   # bytes per script, to fit a 2KB region
        $k = 0
        for ($s = 0; $s -lt $N; $s += $per) {
            $code = Script $want $s ([Math]::Min($per, $N - $s)) $tries
            if ($Mode -eq 'overlap') {
                SendScript (($k % 4) * 0x800) $code
            } else {
                SendScript 0 $code
                foreach ($x in 1, 2) { $r = ReadResp; if ($r[-1] -ne 'OK') { "  script at $s : " + ($r -join ' | ') } }
            }
            $k++
        }
        if ($Mode -eq 'overlap') {
            for ($i = 0; $i -lt 2 * $k; $i++) { $r = ReadResp; if ($r[-1] -ne 'OK') { '  ' + ($r -join ' | ') } }
        }
    }
    EndMem
    $first = $null
    for ($k = 1; $k -le $Reads; $k++) {
        $g = ReadBack $N $stop
        $line = @($g)[2..($N + 1)] -join ','
        if ($k -eq 1) { $first = $line } else { "  read back #$k equals #1: " + ($line -eq $first) }
        if ($k -eq 1) { Report "$Mode (data wait $DataWaitUs us)" $want $g }
    }
}
finally {
    Cmd 'SPOFF'
    $sp.Close()
}
