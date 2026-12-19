# ATV Offroad Fury 2: sound

Added 2026-12-15. ATV Offroad Fury 2 uses Rainbow Studios' own IOP driver, `PS2SOUND.IRX` (ATV Offroad Fury used 989snd). The driver is reimplemented in `runtime\ps2snd.cpp`; the mixer, streams and output are in `runtime\spu.cpp`. The decompiled driver is in `..\iop\` (the game's code: never publish it).

## Driver interface

- **RPC servers.** 0x12346 and 0x23456 take batches (fno 0x20/0x21: word 0 = count, entries of 0x114 bytes from +8, each a command and its arguments). 0x34567 takes single calls. The reply is one word. Init returns 0x221.
- **Voice id.** core | voice << 1 | counter << 6. Stereo pairs are left << 16 | right.
- **Sounds.** Up to 200 mono VAGs in SPU RAM: data from 0x40, big-endian size at 0xc, rate at 0x10.
- **Streams.** VAGs read from the disc as they play. Mono data starts at 0x40. Stereo has one 0x800 header sector, then alternating 16-byte left and right blocks.
- **Volumes.** Percentages multiplied by group volumes: group 0 = all sounds, 1 = all streams, 2 and up = their members.
- **Pitch.** (rate << 12) / 48000. Ramps and fades advance once a millisecond.
- **Mono menu tunes.** The real driver never sets the stereo flag for loaded sounds, so only the left one plays. That is kept.

## Movie sound

The game copies PCM16 (48 kHz, 0x200-byte interleave) into a 0x6000-byte ring by SIF DMA and reads the play position with GetMovieStatus (0x1f).

Three faults broke the 100-second intro. It had never played before, because the old stub's zero replies ended it after 13 pictures.

1. **Freeze.** Our ring stopped when it ran dry. If the play position stops at the write position, the game sees a full ring (0x18d370) and never writes again; its demuxer then stalls and the picture breaks up. The ring now keeps moving, as the hardware's DMA does, and plays silence for blocks that came late.
2. **Late data.** The player reads ahead until timer 1 reaches 425 HBLANKs (27 of a frame's 33 ms), counted from before `sceMpegGetPicture`. Our decoding takes about 1 ms, so the wait ended too late and frames were missed. `sceMpegGetPicture` now moves timer 1 on by 200, roughly the IPU's share (an estimate).
3. **Slow last 20 seconds.** Every movie picture is a new texture, and they piled up to nearly 4 GB. `gs_hw.cpp` now frees large textures that were used for only a few frames.

## Output queue

The game mixes one VBLANK at a time. The queue to the output thread now keeps about 2,000 frames (42 ms) in reserve and changes the rate by at most 0.5% when the clocks drift. Before, it started empty, and any late frame left a short hole.

The log line every 10 s shows key-ons, peak, late movie blocks and gaps.

## Checks (by measurement, not by ear)

- Intro tune of an event, played alone, against the disc: match 0.999 over 6 s (0.29-0.40 before the queue change).
- Race and Freestyle music found at the right time and level (0.70) under the engines and effects.
- Intro movie to its end: 0 late blocks.
- Race, Freestyle and idle side by side, 200 s each: 1, 3 and 1 gaps.
- Clipping: at most 2.5% of one second, at the race start.

## Not done

- Reverb commands (0x02, 0x0e, 0x14, 0x19) are ignored, and loading by file name (4, 6) is only logged. No test run used them.
- SetMasterVolume is applied once; the real driver applies it twice on core 0. No test run used it.

## Test switches

`ATV_SNDLOG=1` logs commands; `ATV_WAV=mix.wav` records the output.
