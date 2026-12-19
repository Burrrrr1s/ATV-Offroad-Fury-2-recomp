# Complete function list for ATV Offroad Fury 2 (no symbols; Ghidra misses some functions, mostly ones only reached through
# pointers or after data): Ghidra's entries + every jal target + after each "jr ra; <delay slot>" the next non-zero word
# when it opens a stack frame (addiu sp,sp,-n) or no Ghidra function covers it, + whole-function matches from fnmatch (out1\names.tsv).
# Only inside the code ranges. A function ends where the next one starts.
# Out: out1\functions.tsv (entry, end, name, src) in the recompiler's format.
param(
    [string]$Elf = "C:\re-work\ATV Offroad Fury 2\extracted\ATV Offroad Fury 2 (USA) (v2.00)\scus_972.11",
    [string]$Ghidra = "C:\re-work\ATV Offroad Fury 2\out1\ghidra\functions.tsv",
    [string]$Names = "C:\re-work\ATV Offroad Fury 2\out1\names.tsv",
    [string]$Out = "C:\re-work\ATV Offroad Fury 2\out1\functions.tsv",
    [string[]]$Ranges = @("00100000-003b5630", "0044c100-00451670")
)
$b = [IO.File]::ReadAllBytes($Elf)
function W([uint32]$va) { [BitConverter]::ToUInt32($b, [int]($va - 0x100000 + 0x80)) }
$rg = $Ranges | % { $p = $_.Split('-'); ,@([Convert]::ToUInt32($p[0], 16), [Convert]::ToUInt32($p[1], 16)) }
function InCode([uint32]$a) { foreach ($r in $rg) { if ($a -ge $r[0] -and $a -lt $r[1]) { return $true } }; return $false }
$src = @{}
$cover = New-Object 'System.Collections.Generic.HashSet[uint32]'   # words inside a Ghidra function body
foreach ($l in Import-Csv $Ghidra -Delimiter "`t") {
    $a = [Convert]::ToUInt32($l.entry.Trim(), 16); $e = [Convert]::ToUInt32($l.body_end.Trim(), 16)
    if (InCode $a) { $src[$a] = 'ghidra'; if ($e - $a -lt 0x40000) { for ($k = $a; $k -lt $e; $k += 4) { [void]$cover.Add($k) } } }
}
$nj = 0; $np = 0; $nm = 0
foreach ($r in $rg) { if (-not $src.ContainsKey($r[0])) { $src[$r[0]] = 'range-start' } }
foreach ($r in $rg) {
    for ($a = $r[0]; $a -lt $r[1]; $a += 4) {
        $x = W $a
        if (($x -shr 26) -eq 3) {
            $t = [uint32](($a -band 0xf0000000) -bor (($x -band 0x03ffffff) -shl 2))
            if ((InCode $t) -and -not $src.ContainsKey($t)) { $src[$t] = 'call'; $nj++ }
        }
        if ($x -eq 0x03e00008 -or ($x -shr 26) -eq 2) { # jr ra, or j (tail call)
            $n = $a + 8
            while ($n -lt $r[1] -and (W $n) -eq 0) { $n += 4 }
            $padded = $n -gt $a + 8   # zero padding only occurs between functions
            if ($n -lt $r[1] -and -not $src.ContainsKey($n)) {
                $y = W $n
                if ($padded -or ($x -eq 0x03e00008 -and (($y -band 0xffff8000) -eq 0x27bd8000 -or -not $cover.Contains($n)))) { $src[$n] = 'after-return'; $np++ }
            }
        }
    }
}
# tail calls (j to a function entry) not followed by padding: the next word starts a function unless a branch in the
# code before (back to the previous entry, at most 256 words) jumps to it or past it
$entries = @($src.Keys | Sort-Object)
$nt = 0
foreach ($r in $rg) {
    for ($a = $r[0]; $a -lt $r[1]; $a += 4) {
        $x = W $a
        if (($x -shr 26) -ne 2) { continue }
        $tgt = [uint32](($a -band 0xf0000000) -bor (($x -band 0x03ffffff) -shl 2))
        if (-not $src.ContainsKey($tgt)) { continue }
        $n = $a + 8
        if ($n -ge $r[1] -or $src.ContainsKey($n) -or (W $n) -eq 0) { continue }
        $reach = $false
        for ($k = $a - 4; $k -ge $r[0] -and $k -ge $a - 1024; $k -= 4) {
            $y = W $k; $op = $y -shr 26
            if ($op -in 1, 4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17) {
                $off = [int]($y -band 0xffff); if ($off -ge 0x8000) { $off -= 0x10000 }; $dest = [int64]$k + 4 + $off * 4
                if ($dest -ge $n) { $reach = $true; break }
            }
            if ($src.ContainsKey([uint32]$k)) { break }
        }
        if (-not $reach) { $src[[uint32]$n] = 'after-tailcall'; $nt++ }
    }
}
if (Test-Path $Names) {
    foreach ($l in Import-Csv $Names -Delimiter "`t") {
        if ($l.how -eq 'call') { continue }
        $a = [Convert]::ToUInt32($l.g2_entry, 16)
        if ((InCode $a) -and -not $src.ContainsKey($a)) { $src[$a] = 'match'; $nm++ }
    }
}
$e = $src.Keys | Sort-Object
$lines = @("entry`tbody_end`tname`tsrc")
for ($i = 0; $i -lt $e.Count; $i++) {
    $a = $e[$i]
    $end = if ($i + 1 -lt $e.Count) { $e[$i + 1] } else { $a + 4 }
    foreach ($r in $rg) { if ($a -ge $r[0] -and $a -lt $r[1] -and $end -gt $r[1]) { $end = $r[1] } }
    $lines += "{0:x8}`t{1:x8}`tFUN_{0:x8}`t{2}" -f $a, $end, $src[$a]
}
[IO.File]::WriteAllLines($Out, [string[]]$lines)
"functions: $($e.Count) (+ $nj call targets, + $np after returns, + $nt after tail calls, + $nm matched)"
