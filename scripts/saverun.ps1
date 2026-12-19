param([int]$Seconds = 50, [string]$Dir = 'run_save', [string[]]$Inputs = @(), [switch]$Keep, [int]$From = 2000, [int]$Every = 100, [switch]$NoGame1, [string]$Iso = 'C:\re-work\ATV Offroad Fury 2\disc\ATV Offroad Fury 2 (USA) (v2.00).iso', [string]$G1Iso = 'C:\re-work\ATV Offroad Fury\disc\ATV Offroad Fury (USA) (v3.01).iso', [int[]]$Skip = (10..20 | ForEach-Object { $_ * 100 }))
# hidden run of the test exe with a copy of the user's save (or, -Keep, the folder as the last run left it)
$rec = 'C:\re-work\ATV Offroad Fury 2\recomp'; $d = "$rec\$Dir"
if (-not $Keep) { New-Item -ItemType Directory -Force "$d\host" | Out-Null; if (Test-Path "$d\host\memcard0") { Remove-Item -Recurse -Force "$d\host\memcard0" }; if (Test-Path "$d\host\game1.sav") { Remove-Item -Force "$d\host\game1.sav" }; Copy-Item -Recurse 'C:\re-work\ATV Offroad Fury 2\nat01-playtest\host\memcard0' "$d\host\memcard0" }
Get-ChildItem $d -Filter 'frame_*.bmp' | Remove-Item
$set = @{ ATV_TEST = '1'; ATV_SECONDS = "$Seconds"; ATV_SHOTS = "$Every"; ATV_SHOTS_FROM = "$From"; ATV_INPUT = ((@($Skip | ForEach-Object { "$_-$($_+4):cross" }) + $Inputs) -join ',') }
if (-not $NoGame1) { $set['ATV_G1ISO'] = $G1Iso }
foreach ($k in $set.Keys) { Set-Item "env:$k" $set[$k] }
$p = Start-Process "$rec\build\test\atv2.exe" -ArgumentList '--iso', "`"$Iso`"", '--host', 'host' -WorkingDirectory $d -WindowStyle Hidden -PassThru
if (-not $p.WaitForExit(($Seconds + 30) * 1000)) { $p.Kill(); 'killed after the time limit' }
foreach ($k in $set.Keys) { Remove-Item "env:$k" }
& "$PSScriptRoot\shots.ps1" -Dir $d -Out "$d\png" | Out-Null
