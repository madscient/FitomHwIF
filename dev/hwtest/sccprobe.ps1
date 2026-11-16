# Reads a Konami SCC game cartridge through the MGA one command at a time, to see whether memory
# accesses in 8000h-BFFFh reach the cartridge and whether the SCC window opens.
# ASCII only: Windows PowerShell 5.1 reads a file without a BOM in the ANSI code page.
#
#   powershell -ExecutionPolicy Bypass -File sccprobe.ps1 [-Port COM3] [-Slot 1] [-PowerOnWaitMs 3000]
#
# Writes only 9000h (bank select of 8000h-9FFFh) and 9800h-981Fh (SCC wave RAM of channel A).
# Powers the slot on (SPON) and off (SPOFF). Never sends a break. Only for a port that is an MGA.
param(
    [string]$Port = 'COM3',
    [int]$Slot = 1,
    [int]$PowerOnWaitMs = 3000
)
$ErrorActionPreference = 'Stop'

$dev = Get-CimInstance Win32_PnPEntity | Where-Object { $_.Name -match "\($Port\)" }
if (-not $dev -or $dev.PNPDeviceID -notmatch 'VID_0B49&PID_26D2') {
    throw "$Port is not MGA (0b49:26d2): $($dev.PNPDeviceID)"
}

$allowedWrites = @(0x9000) + (0x9800..0x981F)

$sp = New-Object System.IO.Ports.SerialPort $Port, 115200, 'None', 8, 'One'
$sp.DtrEnable = $true
$sp.RtsEnable = $true
$sp.NewLine = "`n"
$sp.ReadTimeout = 3000
$sp.Encoding = [System.Text.Encoding]::ASCII
$sp.Open()

function Drain {
    $quiet = [System.Diagnostics.Stopwatch]::StartNew()
    while ($quiet.ElapsedMilliseconds -lt 300) {
        if ($sp.BytesToRead -gt 0) { $null = $sp.ReadExisting(); $quiet.Restart() }
        else { Start-Sleep -Milliseconds 10 }
    }
}
$terminators = '^(OK|FAIL|Bad Parameter|Unknow Error|Unknown command:.*)$'
function Cmd([string]$c) {
    $sp.Write("$c`r`n")
    $lines = @()
    while ($true) {
        $l = $sp.ReadLine().TrimEnd("`r")
        $lines += $l
        if ($l -match $terminators) { break }
    }
    return ,$lines
}
function Show([string]$c) { $r = Cmd $c; '{0,-16} -> {1}' -f $c, ($r -join ' | ') }
function MemRd([int]$a) {
    $r = Cmd ('SMRD,{0:X4},{1}' -f $a, $Slot)
    if ($r[-1] -ne 'OK') { return -1 }
    $m = [regex]::Match($r[0], '^[0-9a-fA-F]{4} : ([0-9a-fA-F]{2})$')
    if (-not $m.Success) { return -2 }
    return [Convert]::ToInt32($m.Groups[1].Value, 16)
}
function MemWr([int]$a, [int]$v) {
    if ($allowedWrites -notcontains $a) { throw ('refused write to {0:X4}' -f $a) }
    $r = Cmd ('SMWR,{0:X4},{1:X2},{2}' -f $a, $v, $Slot)
    if ($r[-1] -ne 'OK') { 'SMWR {0:X4} -> {1}' -f $a, ($r -join ' | ') }
}
function Dump([string]$name, [int]$from, [int]$count) {
    $vals = for ($a = $from; $a -lt $from + $count; $a++) { MemRd $a }
    $hex = ($vals | ForEach-Object { if ($_ -lt 0) { "E$(-$_)" } else { '{0:X2}' -f $_ } }) -join ' '
    '{0,-34} {1:X4}: {2}' -f $name, $from, $hex
}

try {
    Drain
    Show 'HVER'
    Show 'SCHK'
    Show 'SPON'
    Show 'SRST'
    Start-Sleep -Milliseconds $PowerOnWaitMs
    Dump 'page 1 (ROM header, expect 41 42)' 0x4000 16
    Dump 'page 2 before 9000h=3Fh' 0x8000 16
    Dump 'SCC area before 9000h=3Fh' 0x9800 16
    MemWr 0x9000 0x3F
    Dump 'SCC area after 9000h=3Fh' 0x9800 16
    for ($i = 0; $i -lt 32; $i++) { MemWr (0x9800 + $i) ((($i * 0x11) + 0x05) -band 0xFF) }
    'wrote                              9800: ' + ((0..15 | ForEach-Object { '{0:X2}' -f ((($_ * 0x11) + 0x05) -band 0xFF) }) -join ' ')
    Dump 'SCC area read back' 0x9800 16
    Dump 'SCC area read back again' 0x9800 16
}
finally {
    Show 'SPOFF'
    $sp.Close()
}
