param([string[]]$Inputs, [int]$Seconds = 50, [int]$From = 0, [int]$Every = 50, [string]$Env = "")
# scripted menu navigation in the test exe; contact sheet of the first 15 shots at recomp\run\nav\sheet.png
Set-Location "C:\re-work\ATV Offroad Fury 2\recomp"
Remove-Item -Recurse -Force "C:\re-work\ATV Offroad Fury 2\recomp\run\host\memcard0" -ErrorAction SilentlyContinue
$env:ATV_INPUT = (((10..20 | ForEach-Object { "$($_*100)-$($_*100+4):cross" }) + $Inputs) -join ',')
foreach ($kv in ($Env -split ';' | Where-Object { $_ })) { $k, $v = $kv -split '=', 2; Set-Item "env:$k" $v }
.\run.ps1 -Seconds $Seconds -Tail 0 -Shots $Every -ShotsFrom $From | Out-Null
Remove-Item Env:ATV_INPUT
foreach ($kv in ($Env -split ';' | Where-Object { $_ })) { $k = ($kv -split '=', 2)[0]; Remove-Item "env:$k" }
Get-ChildItem "C:\re-work\ATV Offroad Fury 2\recomp\run\nav" -File -ErrorAction SilentlyContinue | Remove-Item
& "C:\re-work\ATV Offroad Fury 2\scripts\shots.ps1" -Dir "C:\re-work\ATV Offroad Fury 2\recomp\run" -Out "C:\re-work\ATV Offroad Fury 2\recomp\run\nav" | Out-Null
Add-Type -AssemblyName System.Drawing
$files = Get-ChildItem "C:\re-work\ATV Offroad Fury 2\recomp\run\nav\frame_*.png" | Select-Object -First 15
$W = 320; $H = 180
$sheet = New-Object Drawing.Bitmap ($W * 5), ($H * 3)
$g = [Drawing.Graphics]::FromImage($sheet)
$i = 0
foreach ($f in $files) {
    $im = [Drawing.Image]::FromFile($f.FullName)
    $g.DrawImage($im, ($i % 5) * $W, [math]::Floor($i / 5) * $H, $W, $H)
    $g.DrawString(($f.Name -replace '.*_v', '' -replace '.png', ''), (New-Object Drawing.Font 'Arial', 10), [Drawing.Brushes]::Red, ($i % 5) * $W, [math]::Floor($i / 5) * $H)
    $im.Dispose(); $i++
}
$sheet.Save("C:\re-work\ATV Offroad Fury 2\recomp\run\nav\sheet.png")
$g.Dispose(); $sheet.Dispose()
