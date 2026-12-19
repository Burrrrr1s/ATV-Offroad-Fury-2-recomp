# ATV Offroad Fury 2 - overview (first look, 2026-12-14)

Second game of the combined port (ATV Offroad Fury and ATV Offroad Fury 2 only; 3 and 4 use Climax's engine). Same plan as ATV Offroad Fury
(`C:\re-work\ATV Offroad Fury`): map and docs first, then the static recompiler and runtime taken from ATV Offroad Fury.

## Discs

`disc\`: USA v2.00 (SCUS_972.11, primary) and Europe/Australia (SLES_518.14). Both are extracted in `extracted\`.

| | ATV Offroad Fury | ATV Offroad Fury 2 |
| --- | --- | --- |
| executable | 3.0 MB, sections and full symbol table | 3.5 MB, one RWX segment 0x100000-0x460f80 (memsz 0x425900), **no symbols** (EU too) |
| sound driver | 989snd.irx (Sony) | **PS2Sound.irx** (different driver: new HLE needed) |
| online | - | US disc: network stack (inet, ppp, pppoe, smap, eznetcnf...) for online play; EU: none |
| other modules | | USB keyboard (usbd, usbkb, keybd), i.LINK (US) |
| data | .res archives | same .res format (v3, flags 0x340); tracks in `tracks\TracksA|TracksB`, `audio\` VAG folders |

## Compiler

ATV Offroad Fury 2 was built with a different compiler setup: register moves are `daddu` instead of MMI `por/pextlw`, branch delay
slots are filled, and code changed (e.g. `sprintf` -> `snprintf`). So ATV Offroad Fury's functions do not match ATV Offroad Fury 2's
instruction for instruction; only the Sony libraries (libpad, libmc, libcdvd, libvu0, libmpeg, zlib, libc, ...) are
identical.

## Recovering names (step 1)

- `scripts\fnmatch.ps1` -> `out1\names.tsv`, `out1\data.tsv`: matches ATV Offroad Fury functions (addresses masked) in ATV Offroad Fury 2's
  image, exact / without immediates / instruction shape, then names callees through calls. Result: ~250 functions,
  almost all Sony library code (what the HLE layer replaces).
- `scripts\strmatch.ps1` -> `out1\strmatch.tsv`: pairs functions by the strings they refer to (56 pairs, some engine
  code: `LoadMotions__9CharacterFv`, `SaveAllData__15QuadzillaUIInfoFv`, `InCollisionProximity__16QuadzillaVehicle...`).
- `scripts\strref.ps1 -Text "..."`: who refers to a string (either game).
- Engine names are recovered when needed (strings, call graph, vtables), not up front.

## Ghidra

`ghidra\ATV2.gpr`, language `r5900:LE:32:default` (emotionengine extension; the plain MIPS language stops at MMI
instructions). Decompile with ATV Offroad Fury's `scripts\Decompile.java`; `ExportRecompInfo.java` writes `out1\ghidra\`.
