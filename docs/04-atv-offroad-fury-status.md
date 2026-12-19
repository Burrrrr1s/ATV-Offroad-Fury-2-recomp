# ATV Offroad Fury in ATV Offroad Fury 2: what is done and what is left (2026-12-17)

**To play:** `atv1-playtest\Play.cmd` (own exe, the user's save; the exe and save from before 2026-12-17 are in `atv1-playtest\before-20261217\`). Since 2026-12-17 the regular game `recomp\build\atv2.exe` has everything too (the one before: `recomp\build\atv2.before-20261217.exe`). `nat01-playtest\` was not changed.

ATV Offroad Fury's disc image: asked for at the first start (Yes: choose it, checked to be ATV Offroad Fury; No: `iso1=none` in `atv.cfg`, never asked again; Cancel: not this time). Also found through `ATV_G1ISO`, `iso1=` in `atv.cfg`, or by itself when it lies in the exe's folder or beside ATV Offroad Fury 2's image.

ATV Offroad Fury's tracks and quads come **first** in every list (user's decision, 2026-12-17).

## Done

- **Tracks: 38 menu entries from 23 scenes.** 11 Amateur Nationals, 7 Amateur Supercross, 10 short enduros, 5 long enduros, 5 freestyle. Pictures, loading screens, objects, trees, gates, AI riders, mini-map. All load and can be ridden.
- **Quads: all 22** (11 models with every paint job), always unlocked, first under ATV in the rider menu. Own models, paint, engine and tire values; logos made by the port where ATV Offroad Fury 2 has none.
- **Saves:** a copy of the user's save comes out of load and save with 0 of 17,133 bytes changed. ATV Offroad Fury's records and a chosen ATV Offroad Fury quad go to `host\game1.sav`.
- **Found and fixed on 2026-12-16:** freestyle crashed at Start Event; no mini-map outline on ATV Offroad Fury's tracks; a quad chosen in the menu was replaced by an ATV Offroad Fury 2 quad in the race; quads were invisible while fading in after a crash.

## Checked

| What | How |
|---|---|
| Full race | 5 laps and results on nat41 and sx42, with the player carried along the racing line |
| Enduro gates and laps | env51 to lap 3 of 3, env43 to lap 2 of 3; the end of an enduro was not seen |
| Freestyle targets | hit on free41-44 with targets placed ahead; free45 only loaded and ridden |
| Quads in a race | all 22 on nat41, about 20 s each: riding, crashes, putting back |
| Quads in the menu | 15 of 22 seen; Ravage Hawk picked there and raced |

## Fixed and checked on 2026-12-17

All checked with hidden runs of the test build on a copy of the user's save.

| Report or request | Cause and fix | Check |
|---|---|---|
| Crash on the saved-times page | Profile and shop pages have a fixed number of rows (8 tracks, 25 quads); the longer lists ran past them. The pages' archives now get the extra rows (`ROW_PAGES`, `addRows` in `g1content.cpp`); `PickerTrack` (`g1order.cpp`) turns track numbers into rows | Every Records, Unlock and ATVs page opened and scrolled to its end; Hall of Fame lists too |
| Map pictures gone in Race Prep after a race | The list of picture names `ui\frontend\uimatstr.txt` is in two archives: `STARTAPP.RES` and `UI\RESOURCE\LOADUI.RES`. The menus read the second one when they come back after a race; only the first had ATV Offroad Fury's names. Also: the menus read the next picture archive ahead into a 1 MB buffer and ours are larger, so Race Prep now reads them itself (`PreloadFind`, `g1order.cpp`) | Race, quit, back in Race Prep: pictures for all five event types |
| White lines ahead, flickering water | The Direct3D drawing dropped very thin triangles (`gs.cpp`); gaps showed what was behind. ATV Offroad Fury 2's own tracks had it too | Prospect Springs driven at 4K: 6 stretches of 12 frames replayed old, fixed and in software. Old: streaks that change every frame; fixed: same as software |
| Frame rate 30-40 at 4K | Waiting in the GS status poll (`hw.cpp`) | 59.7-60.0 game frames/s at 4K while racing |
| 480i/480p row | Game Settings has a Resolution row: 720p, 1080p, 1440p, 2160p (`menus.cpp`) | Row stepped through all four, accepted, saved |
| Network rows | Multiplayer page: Split Screen, LAN: Host, LAN: Join, Online: Host, Online: Join. The four network rows run the game's i.LINK play over UDP (`05-lan-and-online.md`); the PlayStation 2's network code is not used (user's decision) | Seen in hidden test runs with up to four copies on one PC; not yet between two PCs |
| Split screen did not work at all | Every controller was player 1, so nobody else could press START to join. From choosing Split Screen each device is one player; the first button press of a new device makes it the next player (`pad_split_screen`, `pad.cpp`); released on the Multiplayer page | Two players, both on ATV Offroad Fury quads on Presidio Park: join, pick quads, race, pause, quit, save |
| ATV Offroad Fury disc prompt | See the top of this file (`window.cpp`, `findDisc`) | Cancel, Yes then closing the file window, wrong disc then right disc, No, and the next start after each |

Also checked: an ATV Offroad Fury quad chosen, saved, and back after a restart; the same save without ATV Offroad Fury's disc (ATV Offroad Fury 2's quad shown) and with it again (ATV Offroad Fury's quad back); the user's real save loaded, raced and saved; Practice mode on an ATV Offroad Fury track; a championship start; buying a track in the shop (test switch `ATV_POINTS=<n>` gives profile points in test runs).

## Not checked yet

- Lap Attack with ghosts; a whole championship; unlock cheats; buying quads and rider equipment.
- A real record on an ATV Offroad Fury track after a restart of the game.
- Freestyle: free ride, red targets, combo and score goals.
- Split screen with three and four players, and with real controllers on the new joining.
- Driving by hand: how the quads feel, difficulty of AI riders, clipping near trees and when looking back.

## Left to do

1. **LAN and Online play** is built (`05-lan-and-online.md`) and still to be tried between real PCs, over the internet, and in Freestyle and the other event types.
2. The last track of the freestyle list gets special treatment in the menu (0x269a60, 0x26a010): check ATV Offroad Fury 2's hidden track with ATV Offroad Fury's tracks in the list.
3. Not brought over: ATV Offroad Fury's sounds of objects and crowds. The tutorial level nat20 stays out (user's decision).
4. The thin-triangle and status-poll fixes are not yet in ATV Offroad Fury's own port (`ATV Offroad Fury\recomp\runtime\gs.cpp:1467`) or in Roadkill (`roadkill\recomp\runtime\gs.cpp:1442`).
## How the quads work

- ATV Offroad Fury 2 has fixed tables for 26 quads by `IngameID`. Each ATV Offroad Fury quad uses the ID, hand and foot places, collision and bought parts of the ATV Offroad Fury 2 quad it is most like (`QUADS` in `g1content.cpp`). As files they are number 27-48.
- `RaceRiders` (0x1f6c60) swaps the number in settings+0x514 while a race loads. The menus' list is freed by then: the chosen places are at settings+0x18a4.
- They stand at places 23-44 of `uiQuad.txt`, because the menus know the last three by their distance from the end.
- `.slb`: 23 parts, 4 levels of detail, the body's origin at the seat (moved to the ground for ATV Offroad Fury 2). Race `.psg`: position w = (part + 1) * 16, and a list of parts at the end.
- A track's map needs `tracks\<scene>\<scene>_r` in `matstr.txt`.
- Development: `ATV_G1QUAD=0..21` puts player 1 on that quad; `ATV_G1FIRST=<scene>` puts a track first; `scripts\g1all.ps1`, `scripts\saverun.ps1` (runs on a copy of the save).

## 2026-12-17, evening: menus and saving

Done and checked in hidden test runs (code in `runtime\menus.cpp`):

- **Game Settings arrows.** The Resolution row lit its arrows and value whenever another row was changed. Setting its value at page open also woke the row; it is now put to rest like the others.
- **i.LINK.** The Multiplayer page's i.LINK rows are named LAN: Host and LAN: Join, and its LAN and Online rows Online: Host and Online: Join (`05-lan-and-online.md`). Five texts in the program are rewritten at start (`menus_texts`): the Ecosystem Collision note now reads "NOTE: In LAN and online play," (seen on screen); of the other four, "Network error, Exiting Event..." and "Check Network Connection." belong to network play and were not seen yet, and two belong to a warning the game never shows. The module names ILINK.IRX / ILINKDRV.IRX stay (never shown). Text inside pictures was not searched.
- **Saving without questions.** Not shown any more: the "Caution! ... Autosave" box at start (alert 9), "Autoloading / Autoload successful" (alert 0xc), "Autosaving / Save Successful" in the menus (alert 7), and the in-race box at quit (002c3d50 / 002c24c0). The work is done as before and OK is given by the port. A save or load that fails opens another alert, which is shown.
  - Checked: start to main menu with no box; Game Settings accept (P0 written, back to Options); race quit (P0 and the Hall of Fame file written, straight to loading).
  - Not checked: the end of a finished event and of a championship (002c4060, 002c4240: same handling, untested), failing saves.
  - Still there: the Profile Editor's pages and texts speak of MEMORY CARD slots; split screen's "load profile?" questions.

## 2026-12-17, night: music, save wording, Xbox look, Pro-Career

All four are in the regular exe and the playtest copy. Checked in hidden test runs unless said otherwise.

**ATV Offroad Fury's music** (`runtime\g1music.cpp`). Its 16 songs are in the jukebox, before ATV Offroad Fury 2's (37 rows). They are made from ATV Offroad Fury's disc when read (mono pairs to one interleaved file) and listed in `audio\music.pb`. Which of them are switched on is kept per profile in `host\game1.sav`.
- Checked: list, Listen, remove + Accept (saved once, there after a restart), Cancel, a race start.
- Not checked: one of them playing in a race, the bottom of the list, a second profile, the EU disc of ATV Offroad Fury.
- Five songs have no verified artist and show "ATV Offroad Fury" there; titles are from the files' name fields.

**No memory cards in the texts** (`menus.cpp`: `words`, `wordsInProgram`, `wordsInPages`). Every text of the program (95) and of the pages' `.dat` files that names a memory card or a slot is reworded at start ("save folder", "Save Alert"); page archives are saved packed. The questions "which slot?" are answered by the port (the pages' slot groups are passed over in both directions; `ATV_SLOTS` keeps them in test runs).
- Checked: Load, Save Current, Copy, Delete (up to its question), the Profile Editor's help texts.
- Not checked: split screen's "load profile?" questions, the end of an event and of a championship, a failing save.
- Still there: the memory card model that turns on the profile pages.

**Xbox look** (`runtime\xbox.cpp`). Button pictures (A B X Y, LB RB LT RT, Menu, View) in place of the PlayStation ones, and a controller model made by the port on the Controller Select page. Chosen by the controller in use, or in the F1 menu (Display > Button pictures), or `buttons=xbox|playstation` in `atv.cfg`. The files are served in place of the archives' (`ArcFind`, 0x181df0: the archive's entry is hidden, the game then opens ours as a loose file).
- Checked with `ATV_BUTTONS=xbox`: navigation bar, Controller Settings (both presets, camera page), Controller Select (player 1 and the translucent ones). The PlayStation look is unchanged (all later runs use it).
- Not checked: switching while the game runs, the pictures during a race and on page 11, a real Xbox controller choosing the look.
- Texts still say "START Button", "L1" and so on in words.

**ATV Offroad Fury's Pro-Career** (`runtime\g1career.cpp`). Two more championships, first in the row: "Pro-Career Nationals" (ATV Offroad Fury's 11 tracks in its order) and "Pro-Career Supercross" (its 7), each in Normal and Expert.
- How: ATV Offroad Fury 2 keeps one championship per track list and difficulty, round r on track r of the list. While a career is chosen it stands in for the championship of the list its tracks are in (list 5 or 6): its own progress, 11 or 7 rounds in the table at 0x4100f0, its name, and round r on ATV Offroad Fury's track r (`PickerSetTrack`, 0x2f5c20). The profile is written and read without it; the careers' progress is in `host\game1.sav` (`<profile>/career1`, `/career2`). A career's trophy gives its prize points but unlocks nothing of ATV Offroad Fury 2's; a career round does not unlock ATV Offroad Fury 2's tracks.
- Rules are ATV Offroad Fury 2's (five riders, its points, its points needed to go on), not ATV Offroad Fury's 8 points a round.
- Checked: the row in both directions, both difficulties apart, ATV Offroad Fury 2's championships untouched, a race start on the right track (round 4 = Lexington Trail) with the loading screen's texts, quitting a race (back on the page, same round), saving the profile and a restart (round and points back, Amateur Nationals still at its own), the page without ATV Offroad Fury's disc.
- **Not checked by racing:** the end of a round. No test run can finish a race, so rounds were counted by calling the game's end-of-race functions directly (`ATV_CAREERSTEP=<n>` in test runs): points, "4 of 11", gold after 11. The way from a real finish through the results pages to the next round has not run.
- "1 of 11" needs the page's text widget to be longer: `wordsInPages` changes its first text in `Championship\Widgets.Dat`.

## 2026-12-18: European discs

- **ATV Offroad Fury 2's European disc (SLES_518.14) does not start**: the port is the US program (SCUS_972.11) and reads it from the disc ("cannot read the program"). It would need its own recompile and all hooks at European addresses. Its files are the US ones without the attract videos and the network set-up, English only: nothing to gain as a language pack.
- **ATV Offroad Fury's European disc works as the ATV Offroad Fury disc** with the US ATV Offroad Fury 2 disc: quads, music, tracks. Its finish gates are named per language (`fgn18_e`, texture `fgate_e`); `finishGate` in `g1content.cpp` now looks for those too. Checked: Presidio Park (gate there) and Chesapeake start and run, same log as with the US disc. Not checked: the other tracks, the texts (its En/Fr/De/Es/It texts are ATV Offroad Fury's own and are not used: ATV Offroad Fury 2's pages are English).
- Seen on both discs: at the start of Chesapeake (sx14) the standing player gets "Off Track, Go Back!". Not looked into.

## 2026-12-18: crash on leaving a race with one of ATV Offroad Fury's quads

Report: Presidio Park with the Ravage 1000, Quit from the pause menu, the program stopped ("indirect transfer to 00000000 from F_00341f90").

- Cause: for a model it shows, the game keeps one 0x100-byte record per mesh of the model's first level of detail (+0x178, made at 0x1b3xxx from `**(model+0x18)`) and 0x1b3a90 uses them for the meshes of whichever level it draws. The Ravage's .slb gives one mesh in the first level and two (same texture) in the second, so record 1 was written past the array, over the next heap block's header. Freeing that block at the end of the race found no heap for it and called through address 0. Which block was hit changed from run to run.
- Fix: `G1Model::psg` (g1convert.cpp, `fitted`): in a model where a later level has more meshes than the first, meshes of one texture in a level become one; if that is not enough the first level gets one-triangle meshes without area. Models that were fine are written as before.
- Net: `WRAP(HeapFree)` (game2.cpp, 0x101100): a block that no heap owns is logged (`[heap] free of ...` with the call chain) and left alone. `rt_fatal` now prints the call chain too.
- Checked in a hidden run: same race and quad, Quit, record page, back in the menus, next race starts; no `[heap]` line.
- Sky of noise the second time one of ATV Offroad Fury's tracks loads (fixed the same day): the texture reader (0x15a...) reads a file's size table in one of two layouts by the flag 0x489000, which is set by whoever last read a compressed texture's header. ATV Offroad Fury's sky panels are not compressed and Cube::LoadPanel (0x123790) sets nothing for those, so they were read by a stale flag: 0 at the first race, 1 after any track's textures. `WRAP(CubeLoadPanel)` (game2.cpp) clears the flag for the call and puts it back if the panel did not set it. Checked: Presidio Park, quit, same race again: sky as the first time; an ATV Offroad Fury 2 track the same way: unchanged.
