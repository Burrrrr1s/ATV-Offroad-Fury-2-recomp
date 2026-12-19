param([string]$Dir,[string]$Out,[int]$First=0,[int]$Count=16,[int]$Cols=4,[int]$W=480,[switch]$Wide)
Add-Type -AssemblyName System.Drawing
$f=Get-ChildItem "$Dir\*.png" | Sort-Object Name | Select-Object -Skip $First -First $Count
$H=[int]($W*$(if($Wide){9/16}else{3/4})); $rows=[Math]::Ceiling($f.Count/$Cols); $b=New-Object Drawing.Bitmap ($W*$Cols),($H*$rows); $g=[Drawing.Graphics]::FromImage($b); $k=0
foreach($x in $f){ $i=[Drawing.Image]::FromFile($x.FullName); $px=($k%$Cols)*$W; $py=[Math]::Floor($k/$Cols)*$H; $g.DrawImage($i,$px,$py,$W,$H); $g.DrawString($x.BaseName,(New-Object Drawing.Font 'Arial',12),[Drawing.Brushes]::Cyan,$px+4,$py+4); $i.Dispose(); $k++ }
$b.Save($Out); $g.Dispose(); $b.Dispose()