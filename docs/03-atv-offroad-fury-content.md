# ATV Offroad Fury content in ATV Offroad Fury 2: format comparison (2026-12-15)

**Goal (user's decision).** The port is ATV Offroad Fury 2 and needs its disc. Adding the ATV Offroad Fury disc unlocks that game's tracks, quads and races inside ATV Offroad Fury 2's menus. There is no mode for the ATV Offroad Fury disc alone. Nothing from either disc is shipped: ATV Offroad Fury's files are read, and converted where needed, from the user's own disc.

**Left out (user's decision, 2026-12-15): ATV Offroad Fury's tutorial level, `nat20`.** It is the only national without a track-select picture; the program names it beside its training race code.

**Newer state: [04-atv-offroad-fury-status.md](04-atv-offroad-fury-status.md) (2026-12-16).** What follows here is the research before it.

**State (2026-12-15):** ATV Offroad Fury's first national, `nat01`, runs in the test build of ATV Offroad Fury 2: terrain, sky, light, objects with collision, trees, finish gate, mini-map, AI riders. The exe the user plays does not have it yet. See "Running in ATV Offroad Fury 2" below.

Outputs in `out2\` (from the discs and the game's code: never publish): `res_contents.tsv` (every packed file of both games with its first 48 bytes), `loaders1.c`, `loaders2.c`, `grid2.c`.

## Formats

| What | ATV Offroad Fury | ATV Offroad Fury 2 | Result |
|---|---|---|---|
| Archives | .res v3, flags 0x340 | same | reads as is |
| Terrain | .tri, "TR2" version 5 | .tr2, version 6 | **ATV Offroad Fury 2's loader accepts both** |
| Vegetation | .esb version 2 | .esb version 2 | same version; the models it names need converting |
| Gates and track path | .tdf, tags up to 0x17 | .tdf, tags up to 0x1f | ATV Offroad Fury 2's reader has every tag ATV Offroad Fury's reader has |
| Scene | .scn text | .scn text | same style; ATV Offroad Fury 2 adds keys (WaterFile, MudTrackTexture) |
| Sky | .cub | .cub | same first header words, but 2.2 MB against about 0.25 MB: panel data not checked |
| Textures | .tga, .ipu | .pst, .psm | ATV Offroad Fury 2's loader tries .pst, .tga, .atm: .tga should load, **.ipu needs converting** |
| Models | .slx, .slb (+ .slt) | .psg | **needs converting** |
| Collision | .col, no header | .col with header 0x4d2, "col", 1 | **needs converting** |
| Quad physics | .phy text, 101 keys | .phy text, 108 keys | 88 keys shared; 20 new ones need values |
| Quad parts | .vut | .vut | same 23 part names (quad 02 against quad 01) |
| Rider motions | .mot, 17 bones | .mot, new layout | not needed: use ATV Offroad Fury 2's riders |
| Sound | .bnk (989snd), .l/.r music | VAG | music: left and right files to join; effects: use ATV Offroad Fury 2's or convert |

## Terrain in detail

- ATV Offroad Fury 2's `Terrain::Create` (0x168490) tests for version 5 or 6 and has a separate texture branch for files named `.tri`. It tries `.tri` before `.tr2` (0x200450).
- All 24 ATV Offroad Fury terrains were walked in ATV Offroad Fury 2's read order. Every one lines up, with the same unpacked block sizes (0x242, 0x484) as ATV Offroad Fury 2's own files.
- What follows is the texture header {0x21, size, 256, 256, 5}, which is the order the `.tri` branch reads. These are IPU pictures, and ATV Offroad Fury 2 still has `IPUDecompress` (0x179190).

## ATV Offroad Fury content

- 23 scenes to bring over (the disc has 24, without `nat20` now): 11 nationals (nat01, 05, 08-15, 18), 7 supercross (sx02, 05, 06, 07, 10, 12, 14), 3 enduro (end01-03, 3 layouts each), 2 freestyle (stu01-02, 3 layouts each).
- 11 quads, 22 colour schemes.
- Distinct files to convert: 619 .slx, 22 .slb, 625 .col, 335 .ipu.

## Running in ATV Offroad Fury 2

Code: `runtime\g1content.cpp` (puts a track together), `g1convert.cpp` (file formats), `resfile.cpp` (.res read and write), `iso.cpp` (files served from memory at sectors from 0x800000).

Test settings: `ATV_G1ISO` (ATV Offroad Fury image), `ATV_G1TRACK` (`national\nat01`), `ATV_G1INTO` (the ATV Offroad Fury 2 archive it takes the place of, `TRACKS\TRACKSA\ENV05\E05_NAT.RES`). `ATV_G1PARTS` picks parts: t terrain, k sky, g gates and map, s scene, m objects, e plants. `ATV_G1DUMP=<file>` writes the archive out.

How a file gets in front of ATV Offroad Fury 2's own:

- The program has its own file table (0x40a000-0x413000): {name, first sector, last sector, sectors, bytes}, 64 bits each. It never looks archives up by name on the disc, so the table in memory is patched.
- **Every material must be named in `startevt\matstr.txt`** (STARTEVT.RES, 2,271 lines). 0x1d2b10 turns a name that is not there into the first material without any message: the wrong microcode then gets the mesh data and VU1 never ends. The list is also the drawing order.
- A track's materials load in one pass forward through the archive, so a new file goes beside those of its folder and kind.

Formats:

- **.psg**: "psg\0", 3, parts (0xe0 bytes: name, matrix, box, radius, parent), material names (per level of detail), 4 scales and 4 zero words, levels {size, meshes}, meshes {0, flags 7, 1, 0xff, texel size, vertices, strips, bytes, VIF data}. No trailing word. At most 16 vertices a batch.
- **.pst** type 1: 256 colours, smallest size first. The palette is in the GS's order (entries 8-15 and 16-23 of every 32 swapped). 32-bit pictures of 256x256 are too big for ATV Offroad Fury 2's video memory, so ATV Offroad Fury's .ipu and .tga become type 1.
- 24-bit .tga: magenta (255, 0, 255) is transparent. `ColorKey` in .slt files is not that colour.
- **.col**: ATV Offroad Fury's tree is written depth first, ATV Offroad Fury 2's as a node list and a face list. Files of type 1 (several parts) are not handled yet.
- **.tdf**: ATV Offroad Fury's grid stands 3 feet before the finish line, which ATV Offroad Fury 2 counts as a lap after a second. The start is moved to 45 feet past the line.
- **Finish gate**: loose on ATV Offroad Fury's disc (`scenes\geometry\fg<scene>.slx/.col`, `fnshgate.ipu`). ATV Offroad Fury 2 wants a scene object with `natfgate` in its name. Ground height there is estimated from the objects around it.
- **Mini-map**: drawn from the centre line in the .tdf.

Still open for `nat01`: a whole lap has not been driven (lap counting at the line is unconfirmed); "Off Track" showed for a moment on the grid in one run, so the start position may need a small shift; object and crowd sounds; 38-52 game frames/s in test runs, not yet compared with ATV Offroad Fury 2's own tracks under the same conditions.
## Not looked at yet

- How ATV Offroad Fury 2 lists tracks, quads and championships, and any fixed limits there.
- Where unlocks and results for the extra content are saved.
- AI racing lines, beyond the .tdf tags.

## Next step

Drive a full lap of `nat01`, then the other 22 scenes, a menu entry for them (`ui\frontend\Tracks.dat` in STARTAPP.RES is a text list), quads, races, music, and a way for the user to add the second disc.

## Where we stopped (2026-12-15, evening)

- First thing next: a separate test copy in a normal window with sound, where Amateur Nationals, Prospect Springs loads `nat01`, so the user can drive a lap. Offered, not answered yet.
- Check in that lap: lap counted at the line, start position ("Off Track" flashed once), speed, look of the track.
- Small format readers used on the way are in `scripts\g1formats\` (Python; some expect unpacked archives in a folder given as argument: unpack with ATV Offroad Fury's `tools\res.ps1`).

## Adding everything to the menus: findings (2026-12-16)

User asked for all tracks and quads, in the menus if needed. Whole-program decompile for searching: `out3\all.c` (`scripts\DecompileAll.java`).

- **Track list**: `ui\frontend\Tracks.dat`, read by 0x21cca0 into 16 categories (0x7c bytes each from settings+0xe30; count +0xe80, array +0xe84, 0xd0 bytes a track, allocated by count). Categories: 0 send, 1 lend, 2 spstunt, 3 unspstunt, 4 spnat, 5 unspnat, 6 amsx, 7 prosx, 8 st, 9 koth, 10 tag, 11 hoc, 12 th, 13 train, 14/15 wpe. Menus and profiles size themselves by count.
- **Archive name** (0x20f780): `tracks\TracksA|B\<scn>\<first letter><2-digit number>_<mode>` (B for scn starting "sx" or "tr"), so new scene names need entries in the file table (0x40a000-0x413000).
- **Saves**: profile write 0x323ae0 / read 0x324130 (22,000-byte stack buffer), records (HOF.bn) write 0x331a20 / read 0x331c90 (20,000). Records are laid out by track count: adding 23 tracks overflows both and misreads old saves. Plan: do these four natively, keep the original layout for the original tracks, ATV Offroad Fury's records in a file of their own.
- **Quad list**: `ui\frontend\uiQuad.txt` in quadinfo.res, read by 0x2f6c10 (NumQuads=25, IngameID = file number, 0x124 bytes each, allocated by count). Fixed at 26: statistics by IngameID in the profile (0x2c, 0x94, 0xfc, 0x164) and settings (0x818, 0xa20, 0xc28); loops at 0x21add0, 0x21f680, 0x2971f0, 0x320db0, 0x321e80, 0x322080, 0x323ae0, 0x324130, 0x324970, 0x33a160.
- The last track of some categories is special (unlocked separately): 0x323640, 0x33e980, 0x26ba60.
