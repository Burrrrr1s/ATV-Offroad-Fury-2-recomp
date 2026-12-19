# Regenerate (if -Gen), build, and run the recompiled game hidden, with a time limit; prints the log tail.
# Uses build\test\atv2.exe with ATV_TEST set: its window is never shown (it cannot take the foreground), it reads no
# controller and writes no settings; its files go to run\ (atv.log, host\, frame_*.bmp with -Shots <every n frames>).
param([switch]$Gen, [int]$Seconds = 30, [int]$Tail = 60, [int]$Shots = 0, [int]$ShotsFrom = 0,
      [string]$Iso = "$PSScriptRoot\..\disc\ATV Offroad Fury 2 (USA) (v2.00).iso")
$env:PATH = "C:\msys64\ucrt64\bin;C:\msys64\usr\bin;$env:PATH"
Set-Location $PSScriptRoot
if ($Gen) {
    make gen 2>&1 | Select-Object -Last 12 | ForEach-Object { "$_" }
}
$out = make -j16 test 2>&1
if ($LASTEXITCODE -ne 0) { $out | Where-Object { $_ -match 'error' } | Select-Object -First 20; return }
New-Item -ItemType Directory -Force run\host | Out-Null
Set-Location run
$env:ATV_SECONDS = "$Seconds"
$env:ATV_TEST = "1"
Remove-Item frame_*.bmp -ErrorAction SilentlyContinue
if ($Shots -gt 0) { $env:ATV_SHOTS = "$Shots"; $env:ATV_SHOTS_FROM = "$ShotsFrom" } else { Remove-Item Env:ATV_SHOTS -ErrorAction SilentlyContinue }
$p = Start-Process ..\build\test\atv2.exe -ArgumentList '--iso', "`"$((Resolve-Path $Iso).Path)`"", '--host', 'host' -WindowStyle Hidden -PassThru -RedirectStandardOutput out.txt -RedirectStandardError err.txt
if (-not $p.WaitForExit(($Seconds + 10) * 1000)) { $p.Kill(); "(killed after $($Seconds + 10) s)" } else { "exit code: $($p.ExitCode)" }
Get-Content atv.log -ErrorAction SilentlyContinue | Select-Object -Last $Tail
Get-Content err.txt | Select-Object -First 10
