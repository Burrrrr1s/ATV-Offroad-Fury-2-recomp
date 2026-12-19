# Hidden test run of one ATV Offroad Fury track (scene name as in g1content.cpp, nat41; '' for the game's own first track), started from the menus' first national.
# -Name: run folder; -Env: more settings "A=b;C=d"; -Log: pattern of log lines to print.
param([string]$Name, [string]$Scene = 'nat41', [string]$Env = '', [int]$Seconds = 80, [int]$From = 3600, [int]$Every = 60,
    [string[]]$Inputs = ('2260-2264:cross 2500-2504:cross 2700-2704:cross 2900-2904:cross 3100-3104:cross 3300-3304:cross 3500-3504:cross 3700-3704:cross 3900-3904:cross 4200-9000:cross' -split ' '),
    [string]$Log = '\[g1\]|\[grid\]|unknown op|fatal')
$root = Split-Path $PSScriptRoot
$e = "ATV_G1ISO=C:\re-work\ATV Offroad Fury\disc\ATV Offroad Fury (USA) (v3.01).iso;$Env"
if ($Scene) { $e += ";ATV_G1FIRST=$Scene" }
Push-Location
& "$PSScriptRoot\partest.ps1" -Variants "$Name|$e" -Inputs $Inputs -Seconds $Seconds -From $From -Every $Every
Pop-Location
Select-String "$root\recomp\run_$Name\atv.log" -Pattern $Log | ForEach-Object Line | Where-Object { $_ -notmatch ' 0 unknown' } | Select-Object -First 40
