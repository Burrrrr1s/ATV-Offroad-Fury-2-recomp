# Hidden test run with exactly the given ATV_INPUT entries (no start-up presses added) and a contact sheet of the shots.
# -Name: run folder recomp\run_<name>; -Env "A=b;C=d": more settings; -Log: pattern of log lines to print.
param([string]$Name = 'net', [string[]]$Inputs = @(), [int]$Seconds = 40, [int]$From = 900, [int]$Every = 50, [string]$Env = '',
    [string]$Log = '\[net\]|\[sif\]|\[iop\]|fatal|unknown op', [int]$Lines = 60, [int]$Cols = 5, [int]$W = 320, [int]$H = 224)
$rec = Join-Path (Split-Path $PSScriptRoot) 'recomp'; $dir = "$rec\run_$Name"
New-Item -ItemType Directory -Force "$dir\host" | Out-Null
Remove-Item "$dir\frame_*.bmp", "$dir\png\*.png" -ErrorAction SilentlyContinue
$iso = (Resolve-Path "$rec\..\disc\ATV Offroad Fury 2 (USA) (v2.00).iso").Path
$set = @{ ATV_TEST = '1'; ATV_SECONDS = "$Seconds"; ATV_SHOTS = "$Every"; ATV_SHOTS_FROM = "$From"; ATV_INPUT = ($Inputs -join ',') }
foreach ($kv in ($Env -split ';' | Where-Object { $_ })) { $k, $v = $kv -split '=', 2; $set[$k] = $v }
foreach ($k in $set.Keys) { Set-Item "env:$k" $set[$k] }
$p = Start-Process "$rec\build\test\atv2.exe" -ArgumentList '--iso', "`"$iso`"", '--host', 'host' -WorkingDirectory $dir -WindowStyle Hidden -PassThru -RedirectStandardOutput "$dir\out.txt" -RedirectStandardError "$dir\err.txt"
foreach ($k in $set.Keys) { Remove-Item "env:$k" }
if (-not $p.WaitForExit(($Seconds + 20) * 1000)) { $p.Kill(); 'killed after the time limit' }
& "$PSScriptRoot\shots.ps1" -Dir $dir -Out "$dir\png" | Out-Null
Add-Type -AssemblyName System.Drawing
$files = @(Get-ChildItem "$dir\png\frame_*.png" | Select-Object -First ($Cols * 4))
if ($files.Count) {
    $rows = [math]::Ceiling($files.Count / $Cols)
    $sheet = New-Object Drawing.Bitmap ($W * $Cols), ($H * $rows)
    $g = [Drawing.Graphics]::FromImage($sheet); $i = 0
    foreach ($f in $files) {
        $im = [Drawing.Image]::FromFile($f.FullName); $x = ($i % $Cols) * $W; $y = [math]::Floor($i / $Cols) * $H
        $g.DrawImage($im, $x, $y, $W, $H)
        $g.DrawString(($f.Name -replace '.*_v', '' -replace '.png', ''), (New-Object Drawing.Font 'Arial', 10), [Drawing.Brushes]::Yellow, $x, $y)
        $im.Dispose(); $i++
    }
    $sheet.Save("$dir\sheet.png"); $g.Dispose(); $sheet.Dispose()
}
"$($files.Count) shots -> $dir\sheet.png"
Select-String "$dir\atv.log" -Pattern $Log | ForEach-Object Line | Select-Object -Last $Lines
