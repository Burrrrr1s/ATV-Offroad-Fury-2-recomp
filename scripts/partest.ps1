# Several hidden test runs side by side, each in its own folder recomp\run_<name> (log, memory card, shots, sheet.png).
# -Variants: "name|ENV=value;ENV=value". -Inputs: ATV_INPUT entries after the start-up crosses (see nav.ps1).
param([string[]]$Variants, [string[]]$Inputs, [int]$Seconds = 150, [int]$From = 7250, [int]$Every = 10)
$rec = "C:\re-work\ATV Offroad Fury 2\recomp"
$env:PATH = "C:\msys64\ucrt64\bin;C:\msys64\usr\bin;$env:PATH"
Set-Location $rec
$out = make -j16 test 2>&1
if ($LASTEXITCODE -ne 0) { $out | Where-Object { "$_" -match 'error' } | Select-Object -First 20 | ForEach-Object { "$_" }; return }
$iso = (Resolve-Path "$rec\..\disc\ATV Offroad Fury 2 (USA) (v2.00).iso").Path
$input0 = (((10..20 | ForEach-Object { "$($_*100)-$($_*100+4):cross" }) + $Inputs) -join ',')
$jobs = foreach ($v in $Variants) {
    $name, $envs = $v -split '\|', 2
    $dir = "$rec\run_$name"
    New-Item -ItemType Directory -Force "$dir\host" | Out-Null
    Remove-Item -Recurse -Force "$dir\host\memcard0" -ErrorAction SilentlyContinue
    Remove-Item "$dir\frame_*.bmp", "$dir\*.png" -ErrorAction SilentlyContinue
    $set = @{ ATV_TEST = '1'; ATV_SECONDS = "$Seconds"; ATV_SHOTS = "$Every"; ATV_SHOTS_FROM = "$From"; ATV_INPUT = $input0 }
    foreach ($kv in ($envs -split ';' | Where-Object { $_ })) { $k, $val = $kv -split '=', 2; $set[$k] = $val }
    foreach ($k in $set.Keys) { Set-Item "env:$k" $set[$k] }
    $p = Start-Process "$rec\build\test\atv2.exe" -ArgumentList '--iso', "`"$iso`"", '--host', 'host' -WorkingDirectory $dir -WindowStyle Hidden -PassThru -RedirectStandardOutput "$dir\out.txt" -RedirectStandardError "$dir\err.txt"
    foreach ($k in $set.Keys) { Remove-Item "env:$k" }
    [pscustomobject]@{ Name = $name; Dir = $dir; P = $p }
}
$end = (Get-Date).AddSeconds($Seconds + 20)
foreach ($j in $jobs) {
    $left = [math]::Max(1, [int]($end - (Get-Date)).TotalMilliseconds)
    if (-not $j.P.WaitForExit($left)) { $j.P.Kill(); "$($j.Name): killed after the time limit" }
}
Add-Type -AssemblyName System.Drawing
foreach ($j in $jobs) {
    & "$PSScriptRoot\shots.ps1" -Dir $j.Dir -Out "$($j.Dir)\png" | Out-Null
    $files = Get-ChildItem "$($j.Dir)\png\frame_*.png" | Select-Object -First 15
    $sheet = New-Object Drawing.Bitmap 1600, 540
    $g = [Drawing.Graphics]::FromImage($sheet); $i = 0
    foreach ($f in $files) {
        $im = [Drawing.Image]::FromFile($f.FullName); $x = ($i % 5) * 320; $y = [math]::Floor($i / 5) * 180
        $g.DrawImage($im, $x, $y, 320, 180)
        $g.DrawString(($f.Name -replace '.*_v', '' -replace '.png', ''), (New-Object Drawing.Font 'Arial', 10), [Drawing.Brushes]::Red, $x, $y)
        $im.Dispose(); $i++
    }
    $sheet.Save("$($j.Dir)\sheet.png"); $g.Dispose(); $sheet.Dispose()
    "$($j.Name): $($files.Count) shots -> $($j.Dir)\sheet.png"
}
