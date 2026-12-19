# one picture from the sheets of several test runs: -Names a,b -Rows: how many of each sheet's three rows
param([string[]]$Names, [int]$Rows = 2, [string]$Out = "$env:TEMP\claude\s\117290260443\scratchpad\skip.png")
Add-Type -AssemblyName System.Drawing
$h = 180 * $Rows; $im2 = New-Object Drawing.Bitmap 1600, ($Names.Count * $h); $g = [Drawing.Graphics]::FromImage($im2); $k = 0
foreach ($n in $Names) {
    $im = [Drawing.Image]::FromFile("$(Split-Path $PSScriptRoot)\recomp\run_$n\sheet.png")
    $g.DrawImage($im, (New-Object Drawing.Rectangle 0, ($k * $h), 1600, $h), 0, (540 - $h), 1600, $h, [Drawing.GraphicsUnit]::Pixel)
    $g.DrawString($n, (New-Object Drawing.Font 'Arial', 16), [Drawing.Brushes]::Cyan, 60, ($k * $h)); $im.Dispose(); $k++
}
$im2.Save($Out); $g.Dispose(); $im2.Dispose()
