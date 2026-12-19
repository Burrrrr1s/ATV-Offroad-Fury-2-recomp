# ATV Offroad Fury 2: recompiler bring-up

The recompiler and runtime come from ATV Offroad Fury (`C:\re-work\ATV Offroad Fury\recomp`), copied into `recomp\`. These notes cover what ATV Offroad Fury 2 needed on top of that. Status on 2026-12-14: it boots through the memory card checks, the movies and the menus into races. Races run at full speed (30 game frames/s) with correct terrain and water, using the Direct3D 11 renderer. Sound was added on 2026-12-15 (`02-sound.md`).

## Layout and names

- `info\layout.txt`: code 0x100000-0x3b5630, static-init code **0x44c100**-0x451670 (the first constructor starts at 0x44c100, not 0x44c180), ctors 0x451670-0x451900.
- Names: `scripts\gmatch.ps1` matches functions against ATV Offroad Fury and writes `out1\gnames.tsv`. `out1\manual.tsv` holds hand-checked names, which take priority. `scripts\names.ps1` merges them into `recomp\info\functions.tsv`, and `tools\hlegen.ps1` resolves `HLE(name)` from that table (report: `info\hle_report.txt`).
- `scripts\funclist.ps1` adds function entries Ghidra misses:
  - code right after `jr ra` / `j` that opens a stack frame, follows padding, or isn't covered by any body;
  - code after a tail call when no earlier branch reaches it.

## Recompiler (`tools\recomp.cpp`)

- **Code pointers in data.** Neighbouring code pointers used to be skipped as switch jump tables, but ATV Offroad Fury 2's C++ vtables look the same. Now a word counts as a jump-table word only if:
  - a `jr` found in code reads its table (`g_tableWords`), or
  - it is a known case target whose neighbours point into the same function.

  Pointers next to a known entry (vtables) become entries. "Looks like a function start" also accepts any `jr` (thunks) before it.
- **MMI.** PMULTH and PMADDH were added (`runtime\mmi.h`).
- **BC0F/BC0T.** Still unimplemented and harmless: the DMA-wait loop at 0x1566e0 exits at once.

## Runtime changes for ATV Offroad Fury 2

- **Kernel.** `KernelFindPatchAddress` (0x362f58, a newer libkernel searching kernel RAM for code to patch) is replaced by an empty function (`runtime\game2.cpp`).
- **Frame counter.** ATV Offroad Fury 2 counts frames in a GS interrupt handler (INTC cause 0, 0x15da40), enabled with `GS_IMR` VSMSK clear (0xfffff7ff). `hw.cpp` raises cause 0 each VBLANK when that bit is clear. GsPutIMR (syscall 0x71) writes IMR.
- **Timers.** Compare interrupts and zero-return mode are now emulated. Fades are timed with T0 at BUSCLK/256 (576 kHz), COMP 0xe100, and a compare interrupt (0x156590) that counts 100 ms. Without it the fade after the memory card screen never ends.
- **Memory card.** `sceMcGetSlotMax` (0x378d50, libmc RPC 0x15): the game checks a card only in slots below it.
- **Interrupts during handlers.** These are now held and run when the outer handler returns (once per handler and argument), as the hardware keeps them pending. Before, they were dropped.
- **DMA kick.** STR is cleared before a transfer runs, so a handler started from inside it sees the channel idle.
- **VIF MARK.** It now sets VIF1_MARK (0x10003c30). The game's VIF1 interrupt handler (0x174ae0) reads it.
- **GS downloads (local â†’ host).** The display list is split with END tags and VIF MARK plus interrupt codes. On MARK 1, the VIF1 handler sends BITBLTBUF/TRXREG/TRXPOS/FINISH/TRXDIR=1, then starts a VIF1 DMA to memory (CHCR 0x100). The DMAC channel-1 handler (0x174d40) resumes the chain. In the runtime:
  - `gs.cpp` builds the bytes when TRXDIR=1 is processed;
  - `gs_download` serves them when the to-memory DMA starts, after waiting for the GS queue to empty.
- **GS compute buffers.** The water near the camera is a VU1 mesh whose VIF packets are built on the GS each frame:
  - draws with add and subtract blending and Z writes into a 384x384 buffer (0x2300 colour, 0x2c00 Z);
  - local copies that interleave columns into packets (0x2300 â†’ 0x2c00);
  - downloads (Z32) into the buffer the next display list refers to.

  These values must be bit-exact, so buffers the game reads back are drawn by the software rasterizer, even when Direct3D renders the rest (`g_swTargets`). They are marked at download time, then backwards through local copies.

  The race's Z buffer (0x2300, 640 wide) overlaps that memory. Its Z clear also clears the top bytes the compute draws leave alone, so Z clears over a software buffer are drawn in both renderers (`Ctx::both`). Colour targets read by copies or downloads are fetched from the card first (`hw_readback`, only the scaled rectangle).
- **CSR polls.** A CSR read with VSINT clear used to wait for the next VBLANK. ATV Offroad Fury 2 polls CSR for FINISH several times a frame, which cost a frame each time (races ran at 12 fps). Now, if the GS still has queued work, the read waits for it to finish (`gs_drain`) instead.

## Debugging tools added

All are environment variables for test runs:

- `ATV_PROF`: guest-function and native EE sampling every ms (`[prof]`, `[nprof]`; resolve native addresses with `addr2line -e build\test\atv2.exe`), plus GS wait statistics.
- `ATV_STACKSCAN`: the watchdog also lists return addresses found on the guest stack.
- `ATV_XFERLOG`: GS transfers (uploads limited, local copies and downloads).
- `ATV_DLLOG`: one downloaded row.
- `ATV_HWLOG=a-b`: Direct3D draws from VBLANK a to b.
- `ATV_GSDUMP=present,count` / `ATV_GSPLAY=file`: record and replay GS input; the replay needs `--iso`. The dump holds post-VU1 geometry, so it can't test VU or download fixes.
- `ATV_ZPROBE=vblank,x,y0,y1` (with `ATV_GS=sw`): depth test of each draw on those pixels (`[zprobe]`), and each write with texture, raw texel, TEXA, blend and result (`[cprobe]`). Also saves the textures used (`probetex_*.bin`). In a GS replay the vblank is 0.
- `ATV_VU1TRACE=startpc` (hex, with `ATV_VU1=interp`): data memory and taken branches of the first 6 runs entered there.
- `ATV_POKE=addr=value,...` (hex, with `ATV_TEST`): rewrites guest words every vblank.
- `tools\vudis.py <elf> <hex address>...`: disassembles the VU1 code a DMA packet in the ELF loads.
- `scripts\partest.ps1`: several hidden runs side by side, one folder each (`recomp\run_<name>`). Runs are not deterministic, so the rider ends up in different places.

## Fixed 2026-12-15: water squares and black surfaces in Freestyle

Seen in the user's video `Recording 2026-12-14 204643.mp4` (Freestyle, Objectives, Prospect Springs). Two separate faults.

**1. Square holes in the ground with water showing through: VU1 `jr` timing**
- The water was never in the wrong place. The terrain tiles nearest the camera were missing.
- Tiles that cross the screen edge (up to 8 per frame) are drawn by a clipping path: `1315d0`, with VU1 programs 0x3c0600 (clipper, micro 2b80), 0x3bfea0 (set-up, 0080) and 0x3bb250 (tile, 0580).
- At 02d8 the set-up program runs `iaddiu vi4, vi0, 0xb0` and then `jr vi4`. `vu1_core.h` gave `jr`/`jalr` the old register value, a rule that belongs only to the conditional branches. It jumped to 0128 and ended after 60 cycles without drawing.
- After the fix a tile takes about 58,000 cycles. `vu1\entries.txt` now lists 580 and 2b80, so this path runs compiled.

**2. Black far terrain and black building panels: IPU alpha bit**
- In 16-bit output the IPU sets the A bit only on pixels between the TH0 and TH1 thresholds. `ipu.cpp` set it on every pixel above TH0.
- The game leaves both thresholds at 0 and uses TEXA.AEM, where only 0x0000 is transparent. Our see-through texels were 0x8000: opaque black.

**Checks**: solid black areas in 15 of 95 sampled Freestyle frames before the IPU fix and 0 of 417 after it. Menus and a race look right.

Also changed: the software renderer keeps Z as a double, so 32-bit depths stay exact.

Normal game behaviour, not faults: the see-through rider after a crash, and driving into water ("Too Deep, Go Back!").

**ATV Offroad Fury** had the same two faults, fixed there the same day (ATV Offroad Fury `docs\09-saves-multitap-fixes.md`).

**Blank textures** (both games, same day): the IPU input is cut at the .ipu end marker `00 00 01 b0`; leftover bytes after it could make FFmpeg reject the picture. Details in the same ATV Offroad Fury document.
## Not done yet

- **Sound.** Done except reverb, see `02-sound.md`.
- **D3D region repeat.** Not supported in the Direct3D renderer (logged).
- **Options.** Widescreen is in since 2026-12-18 (`game2.cpp`: `ProjectionMatrix` 0x13bdb0, horizontal term x 3/4 while the game object 0x404818 holds a race event at +0x29c; menus, movies and loading screens stay 4:3). Checked in a hidden run: menus unchanged, race widened to the edges, HUD and pause box keep their shapes, back to 4:3 after Quit. Not checked: split screen, replays, the picture on a real 16:9 screen.

## 2026-12-18: widescreen, second pass

- **Edges of the 16:9 view.** Two functions work the view out from the camera's angle (+0x1e0) and height/width ratio (+0x208) instead of the matrices: the terrain's frustum (0x18d9e0) and the frustum of a part of the screen (0x1a3720). `game2.cpp` gives them the widened angle and ratio while they run. Not proven by a picture (test runs do not repeat exactly); the user reported ground and track parts missing at the sides.
- **Flat triangles in the world** (far trees: Q = 1 but a real depth) were taken for HUD and squeezed toward the middle. The HUD is at depth 0xFFFFFF; only that is moved now (`hud2d` in `gs_hw.cpp`).
- **HUD.** Squeezed by 3/4 as before, but toward its own side: starts in the left quarter -> left edge, right quarter -> right edge, else the middle; a triangle touching the one before goes with it (texts). From the first big piece of a box (pause, questions) on, everything in the frame stays in the middle. Checked: race HUD, pause menu, Quit question. Not checked: results pages, split screen, replays.
- **Paused race stays 16:9** (the camera is not worked out while paused; `wide_view_now` goes by the race event).
- **Modes** (`window.cpp` `kModes`): 1280x720, 1920x1080, 2560x1440, 3840x2160 (16:9), 640x480, 800x600, 1024x768, 1280x960, 1600x1200 (4:3). The Resolution row of Game Settings has all nine; F8 next of the same aspect, F9 other aspect; the window takes the new shape. atv.cfg as before (resolution=height, aspect=).
- The port's own texts say "ATV Offroad Fury Content".
