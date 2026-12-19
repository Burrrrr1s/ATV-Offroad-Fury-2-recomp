# Merge the function list with the recovered names into the recompiler's info\functions.tsv:
#   out1\manual.tsv (hand-identified, any name) > out1\gnames.tsv (from ATV Offroad Fury, gmatch.ps1) > FUN_<addr>.
# The src column says where the name came from (manual / exact / strings / graph ... with gmatch's score).
param(
    [string]$Funcs = "C:\re-work\ATV Offroad Fury 2\out1\functions.tsv",
    [string]$Out = "C:\re-work\ATV Offroad Fury 2\recomp\info\functions.tsv"
)
$o = "C:\re-work\ATV Offroad Fury 2\out1"
$name = @{}; $how = @{}
foreach ($l in Import-Csv "$o\gnames.tsv" -Delimiter "`t") { $name[$l.g2_entry] = $l.name; $how[$l.g2_entry] = "$($l.how) $($l.score)" }
foreach ($l in Import-Csv "$o\manual.tsv" -Delimiter "`t") { $name[$l.g2_entry] = $l.name; $how[$l.g2_entry] = 'manual' }
# a name used twice keeps the manual / best one; others get their address appended
$seen = @{}
$lines = @("entry`tbody_end`tname`tsrc")
$rows = Import-Csv $Funcs -Delimiter "`t"
$byName = $rows | ? { $name.ContainsKey($_.entry) } | Group-Object { $name[$_.entry] }
$keep = @{}
foreach ($g in $byName) {
    $best = $g.Group | Sort-Object { if ($how[$_.entry] -eq 'manual') { 1000 } else { [double]($how[$_.entry].Split(' ')[-1]) } } -Descending | Select-Object -First 1
    $keep[$best.entry] = 1
}
$n = 0
foreach ($r in $rows) {
    $nm = "FUN_$($r.entry)"; $src = $r.src
    if ($name.ContainsKey($r.entry)) {
        $nm = if ($keep.ContainsKey($r.entry)) { $name[$r.entry] } else { "$($name[$r.entry])_$($r.entry)" }
        $src = $how[$r.entry]; $n++
    }
    $lines += "$($r.entry)`t$($r.body_end)`t$nm`t$src"
}
New-Item -ItemType Directory -Force (Split-Path $Out) | Out-Null
[IO.File]::WriteAllLines($Out, [string[]]$lines)
"functions: $($rows.Count), named: $n"
