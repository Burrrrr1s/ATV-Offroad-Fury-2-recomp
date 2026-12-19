param([int]$Game = 2, [string]$Out, [Parameter(ValueFromRemainingArguments)][string[]]$Addr)
# decompiled C of the functions at the given addresses, ATV Offroad Fury or ATV Offroad Fury 2 -> out3\<Out>.c
if ($Game -eq 1) { $p = 'C:\re-work\ATV Offroad Fury\ghidra', 'ATV', '*971*' } else { $p = 'C:\re-work\ATV Offroad Fury 2\ghidra', 'ATV2', 'scus_972.11' }
& C:\Tools\ghidra\support\analyzeHeadless.bat $p[0] $p[1] -process $p[2] -noanalysis -readOnly -scriptPath 'C:\re-work\ATV Offroad Fury\scripts' -postScript Decompile.java "C:\re-work\ATV Offroad Fury 2\out3\$Out.c" @Addr | Select-String 'ERROR' | Select-Object -First 3 | ForEach-Object { $_.Line }
