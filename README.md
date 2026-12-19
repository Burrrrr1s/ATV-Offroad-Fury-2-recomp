<p align="center"><img src="icon.png" width="128" alt="Quad and rider from the game's main menu"></p>

# ATV Offroad Fury 2 recomp

A native Windows version of the PlayStation 2 game **ATV Offroad Fury 2**. The game's program has been translated into PC code (a static recompilation), so it runs without an emulator. It adds higher resolutions, widescreen and Xbox button pictures. If you also own **ATV Offroad Fury**, its tracks, quads, music and Pro-Career are added to the menus of ATV Offroad Fury 2.

**You need your own copy of the game.** No disc image is included, and the game won't run without one.

## What you need

- Windows 10 or 11, 64-bit, with a DirectX 11 graphics card.
- A disc image (`.iso`) of **ATV Offroad Fury 2** for PlayStation 2, made from your own disc: the **USA** version (SCUS-97211). Any file name works. The Europe version is not supported.
- Optional: a disc image of **ATV Offroad Fury**, USA (SCUS-97104) or Europe (SCES-50293).

## How to start

1. Download the zip from the **Releases** page and unpack it anywhere. Keep the three files together: `atv2.exe`, `avcodec-63.dll`, `avutil-61.dll`.
2. Run `atv2.exe`.
3. The first time, it asks where your ATV Offroad Fury 2 disc image is. Then it asks whether you also have ATV Offroad Fury:
   - **Yes:** choose that disc image.
   - **No:** it won't ask again. You can add it later: press F1 in the game, then "Add ATV Offroad Fury Content...".
   - **Cancel:** play without it this time.

Your choices are remembered in `atv.cfg`. The game creates its own files next to the exe: `atv.cfg` (settings), `host\` (saved games) and `atv.log`.

## ATV Offroad Fury Content

With the ATV Offroad Fury disc image, ATV Offroad Fury 2 gets:

- **Tracks:** ATV Offroad Fury's nationals, supercross, enduro and freestyle tracks, first in each track list. Its tutorial level is left out.
- **Quads:** all 22, always unlocked, first in the ATV list. Four of them share a name with a quad of ATV Offroad Fury 2 and are marked "(2001)".
- **Music:** its 16 songs, first in the jukebox.
- **Pro-Career:** two more championships, "Pro-Career Nationals" (11 rounds) and "Pro-Career Supercross" (7 rounds), with ATV Offroad Fury 2's rules and points.

Nothing is copied to your PC: the files are read from your disc image, and converted in memory where the two games' formats differ. Your ATV Offroad Fury 2 save stays the same as the original game's. What belongs to ATV Offroad Fury Content is kept beside it in `host\game1.sav`.

## Controls

Keyboard, Xbox-style (XInput) controllers and PS5 DualSense controllers all work.

| PS2 | Keyboard | Controller |
|---|---|---|
| D-pad | Arrow keys | D-pad |
| Left stick | A / D left / right, W / S up / down | Left stick |
| Right stick | J / L left / right, I / K up / down | Right stick |
| Cross / Circle / Square / Triangle | X / E / Z / C | A / B / X / Y |
| L1 / R1 | Q / R | Shoulder buttons |
| L2 / R2 | 1 / 3 | Triggers |
| L3 / R3 | F / V | Stick clicks |
| Start / Select | Enter / Backspace | Start / Back |

- **F1** or right click: Display menu (resolution, full screen, button pictures, ATV Offroad Fury Content).
- **F8**: next resolution. **F9**: 4:3 or 16:9. **F11**: full screen.
- Resolution is also in the game's own Game Settings: 720p, 1080p, 1440p and 2160p in 16:9, and five 4:3 sizes.
- Races are drawn in 16:9. Menus, movies and loading screens stay 4:3, as they were made.
- Button pictures in the menus follow the controller in use (Xbox or PlayStation). To fix one, use the Display menu or `buttons=xbox` / `buttons=playstation` in `atv.cfg`.

## Multiplayer

**Split Screen** works: one controller (or the keyboard) per player. The first button press of a new controller makes it the next player.

**LAN** and **Online**: up to four PCs race together, each with its own copy of this port and its own disc image. One PC hosts and the others join. The host leads through the menus (event, track, laps); then everyone picks a quad and rider and presses Start when ready.

- **LAN: Host** and **LAN: Join** are for PCs on the same home network. The joining PCs find the host by themselves.
- **Online: Host** and **Online: Join** are for the internet. The host tells the others their internet address, and each of them types it in after choosing Online: Join. The host's router must forward **UDP port 28372** to the host's PC. If that is not possible, everyone can install a virtual network program (such as ZeroTier or Tailscale) and type the host's address in that network instead.
- The first time, Windows may ask whether the game may use the network. Allow it; without that, nobody can join a host.
- Everyone should have the same content: all with ATV Offroad Fury Content added, or all without.
- A PC that has joined waits on a page that says "Under Host Control". Back leaves it.
- If a player drops out during a race, the others race on and see "Check Network Connection."

This is the game's own two-console cable mode (i.LINK), carried over the network instead. The original online service (lobbies, chat, rankings) is not part of this port.

## Known limits

- Only the USA disc of ATV Offroad Fury 2 starts. The game is in English.
- LAN and Online play are new. They were tested with several copies of the game on one PC, not yet between different PCs or over the internet.
- Sounds of objects and crowds on ATV Offroad Fury's tracks are not brought over.

## Source code

This repository is the source. See [BUILDING.md](BUILDING.md) to build it, and [docs/](docs/) for how the game and the port work. Apart from the icon (a picture of the quad and rider from the game's main menu), nothing from either game is in the repository: the build makes its C++ from your own copy of the game's program.

## Licences

- The code of ATV Offroad Fury 2 recomp is under the **MIT licence** (`LICENSE`).
- Uses **FFmpeg** (libavcodec, libavutil), built LGPL-only, as separate DLLs for the game's movies and compressed textures. FFmpeg is licensed under the GNU LGPL 2.1 (`licenses/FFmpeg-LGPL-2.1.txt`). Its source is at https://ffmpeg.org/download.html. You may replace the two DLLs with your own build of the same version.
- Contains the GS swizzle tables from **Play!**, Copyright (c) 2006-2026 Jean-Philip Desjardins, BSD 2-clause licence (`licenses/Play-BSD-2.txt`).

ATV Offroad Fury and ATV Offroad Fury 2 are trademarks of their respective owners. This project is not affiliated with or endorsed by them, and it contains none of the games' disc data. The icon shows the quad and rider of ATV Offroad Fury 2's main menu.
