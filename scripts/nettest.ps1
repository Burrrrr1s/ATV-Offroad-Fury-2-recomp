# Two hidden copies of the test exe on this PC, one hosting and one joining (net.cpp), each with its own inputs and a
# contact sheet: recomp\run_nethost\sheet.png, recomp\run_netjoin\sheet.png. Inputs are whole ATV_INPUT lists; the presses up
# to the Multiplayer page are added in front (-Lead).
param([string[]]$HostIn = @(), [string[]]$JoinIn = @(), [int]$Seconds = 60, [int]$From = 1780, [int]$Every = 60, [int]$JoinDelay = 0, [int]$JoinSeconds = 0, [int]$Joiners = 1, [string]$JoinRole = 'join:127.0.0.1',
    [string]$Env = '', [string]$Log = '\[net\]|fatal|unknown op', [int]$Lines = 30, [int]$Cols = 5, [int]$W = 320, [int]$H = 224,
    [string[]]$Lead = (@(10..15 | ForEach-Object { "$($_*100)-$($_*100+4):cross" }) + '1660-1664:down', '1720-1724:cross'))
$rec = Join-Path (Split-Path $PSScriptRoot) 'recomp'
$iso = (Resolve-Path "$rec\..\disc\ATV Offroad Fury 2 (USA) (v2.00).iso").Path
$runs = @(
    @{ Name = 'nethost'; Role = 'host'; In = $Lead + $HostIn },
    @{ Name = 'netjoin'; Role = $JoinRole; In = $Lead + $JoinIn })
foreach ($k in 2..4) { if ($k -le $Joiners) { $runs += @{ Name = "netjoin$k"; Role = $JoinRole; In = $Lead + $JoinIn } } }
$procs = foreach ($r in $runs) {
    $dir = "$rec\run_$($r.Name)"
    New-Item -ItemType Directory -Force "$dir\host" | Out-Null
    Remove-Item "$dir\frame_*.bmp", "$dir\png\*.png", "$dir\atv.log" -ErrorAction SilentlyContinue
    $secs = if ($JoinSeconds -and $r.Name -ne 'nethost') { $JoinSeconds } else { $Seconds } # -JoinSeconds: the joiners stop early
    $set = @{ ATV_TEST = '1'; ATV_SECONDS = "$secs"; ATV_SHOTS = "$Every"; ATV_SHOTS_FROM = "$From"; ATV_INPUT = ($r.In -join ','); ATV_NETROLE = $r.Role }
    foreach ($kv in ($Env -split ';' | Where-Object { $_ })) { $k, $v = $kv -split '=', 2; $set[$k] = $v }
    foreach ($k in $set.Keys) { Set-Item "env:$k" $set[$k] }
    Start-Process "$rec\build\test\atv2.exe" -ArgumentList '--iso', "`"$iso`"", '--host', 'host' -WorkingDirectory $dir -WindowStyle Hidden -PassThru -RedirectStandardOutput "$dir\out.txt" -RedirectStandardError "$dir\err.txt"
    foreach ($k in $set.Keys) { Remove-Item "env:$k" }
    if ($r.Name -eq 'nethost' -and $JoinDelay) { Start-Sleep -Seconds $JoinDelay }
}
foreach ($p in $procs) { if (-not $p.WaitForExit(($Seconds + 30) * 1000)) { $p.Kill(); 'killed after the time limit' } }
Add-Type -AssemblyName System.Drawing
foreach ($r in $runs) {
    $dir = "$rec\run_$($r.Name)"
    & "$PSScriptRoot\shots.ps1" -Dir $dir -Out "$dir\png" | Out-Null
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
    "== $($r.Name): $($files.Count) shots"
    Select-String "$dir\atv.log" -Pattern $Log | ForEach-Object Line | Select-Object -Last $Lines
}
