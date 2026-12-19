param([string]$Dir = "C:\re-work\ATV Offroad Fury\recomp\run", [string]$Out = "C:\re-work\ATV Offroad Fury 2\recomp\run\shots", [int]$Width = 640)
# frame_*.bmp -> small PNGs (for viewing)
Add-Type -AssemblyName System.Drawing
New-Item -ItemType Directory -Force $Out | Out-Null
Remove-Item "$Out\*.png" -ErrorAction SilentlyContinue
foreach ($f in Get-ChildItem "$Dir\frame_*.bmp") {
  $img = [System.Drawing.Image]::FromFile($f.FullName)
  $h = [int]($img.Height * $Width / $img.Width)
  $bmp = New-Object System.Drawing.Bitmap $Width, $h
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.InterpolationMode = 'HighQualityBicubic'
  $g.DrawImage($img, 0, 0, $Width, $h)
  $bmp.Save((Join-Path $Out ($f.BaseName + ".png")), [System.Drawing.Imaging.ImageFormat]::Png)
  $g.Dispose(); $bmp.Dispose(); $img.Dispose()
}
Get-ChildItem "$Out\*.png" | ForEach-Object Name
