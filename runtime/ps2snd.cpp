// ATV Offroad Fury 2's sound driver (PS2SOUND.IRX, Rainbow Studios), reimplemented: RPC servers 0x12346 and 0x23456 take batches of
// commands, 0x34567 single calls. Behaviour follows the decompiled module (iop\, see docs\02-sound.md); spu.cpp plays it.
// The reply is one word. Sounds are mono VAG files in SPU RAM, streams are VAG files played from the disc; the game picks
// the voices itself. A voice id is core | voice << 1 | counter << 6, a pair of ids is left << 16 | right.
// Volumes are percentages, 0x3fff = full in the voices. ATV_SNDLOG=1 logs the commands.
#include "rt.h"
#include <cstring>
#include <vector>

void spu_upload(u32 addr, const u8 *p, u32 n);
void spu_key_on(int n, u32 ssa, u16 pitch, u16 adsr1, u16 adsr2, s16 vl, s16 vr);
void spu_voice_kill(int n);
void spu_set_vol(int n, s16 vl, s16 vr);
void spu_set_pitch(int n, u16 pitch);
bool spu_voice_on(int n);
void spu_master(int vol);
void spu_vag_start(int n, u32 lsn, u32 bytes, bool stereo, bool loop);
void spu_vag_stop(int n);
void spu_vag_set(int n, u16 pitch, s16 vl, s16 vr);
bool spu_vag_on(int n);
void spu_iop_write(u32 dst, u32 src, u32 size);
void spu_stream_reset(u32 addr, u32 size);
void spu_stream_start();
void spu_stream_pause();
void spu_stream_stop();
u32 spu_stream_pos();
extern int g_vblankCount;

enum { VOICES = 48, SOUNDS = 200, GROUPS = 25, STREAMS = 16, FULL = 0x3fff };
static const u32 SPU_END = 0x1d268f,
                 STREAM_BUF = 0x1a0000; // STREAM_BUF: an IOP address our other allocations do not reach
struct Sound {
    u32 addr = 0, ms = 0;
    u16 group = 0, pitch = 0x1000;
    bool loaded = false, loop = false, dry = true;
};
struct Stream {
    u32 lsn = 0, size = 0, ms = 0;
    u16 group = 0, pitch = 0x1000;
    int volL = 100, volR = 100, pair = -1; // pair: the other channel's stream
    char side = 0; // 0 mono, 'L', 'R'
    bool loop = false, loaded = false, playing = false;
};
struct Voice {
    int volL = 0, volR = 0; // as asked, percent
    int curL = 0, curR = 0, tgtL = 0, tgtR = 0; // 0..0x3fff
    int rate = 0, rem = 0; // fade, 1/1000 steps per ms; 0: 0x100 a ms
    u16 pitch = 0x1000, saved = 0x1000, pitchTgt = 0;
    int pitchRate = 0, pitchRem = 0;
    int pair = -1;
    char side = 0; // channel played phase-inverted (sounds behind)
    bool playing = false, paused = false, stopAtZero = false;
    Sound *snd = nullptr;
    Stream *str = nullptr;
};
static Sound g_snd[SOUNDS];
static Stream g_str[STREAMS];
static Voice g_v[VOICES];
static int g_group[GROUPS];
static bool g_groupPause[GROUPS];
static u32 g_next, g_maxStreams;
static int g_master = FULL;
static const bool g_sndLog = getenv("ATV_SNDLOG") != nullptr;

static int vindex(u32 id) {
    int v = id >> 1 & 31;
    return v < 24 ? (int)(id & 1) * 24 + v : -1;
}
// percent through the group volumes: group 0 scales every sound, 1 every stream, the others their own members
static int level(int pct, int group, bool stream) {
    u32 v = (u32)(pct * FULL / 100 * g_group[stream ? 1 : 0]) / 100;
    if (group > 1 && group < GROUPS)
        v = v * (u32)g_group[group] / 100;
    return v > FULL ? FULL : (int)v;
}
static int groupOf(const Voice &v) {
    return v.str ? v.str->group : v.snd ? v.snd->group : 0;
}
static void apply(int n) { // volumes and pitch to the mixer
    Voice &v = g_v[n];
    if (!v.playing)
        return;
    int l = v.curL * 2, r = v.curR * 2;
    if (v.str) {
        if (v.str->side == 'R')
            return; // the left voice drives the pair
        if (v.str->side == 'L')
            r = v.pair >= 0 ? g_v[v.pair].curR * 2 : 0;
        else if (v.side)
            (v.side == 'L' ? l : r) *= -1;
        spu_vag_set((int)(v.str - g_str), v.pitch, (s16)l, (s16)r);
        return;
    }
    if (v.side)
        (v.side == 'L' ? l : r) *= -1;
    spu_set_vol(n, (s16)l, (s16)r);
    spu_set_pitch(n, v.pitch);
}
static void stopOne(int n) {
    Voice &v = g_v[n];
    if (v.str) {
        spu_vag_stop((int)(v.str - g_str));
        v.str->playing = v.str->loaded = false;
    } else if (v.playing)
        spu_voice_kill(n);
    v.playing = false;
    v.str = nullptr;
    v.snd = nullptr;
}
static void stopVoice(int n) {
    int p = g_v[n].pair;
    stopOne(n);
    if (p >= 0 && g_v[p].pair == n)
        stopOne(p);
}

// ------------------------------------------------------------------ loading
static u32 be32(const u8 *p) {
    return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}
static void loadSound(u32 id, u32 lsn, u32 sectors, u32 size, u32 group, bool loop) {
    if (id >= SOUNDS || size <= 0x40 || sectors > 1024 || size > sectors * 2048) {
        rt_log("[snd] load of sound %u refused: %u sectors, %u bytes\n", id, sectors, size);
        return;
    }
    if (g_next + size - 0x40 >= SPU_END) {
        rt_log("[snd] sound %u: no room in SPU RAM for %u bytes\n", id, size);
        return;
    }
    std::vector<u8> d(sectors * 2048);
    if (!iso_read(lsn, sectors, d.data())) {
        rt_log("[snd] sound %u: unreadable at %u\n", id, lsn);
        return;
    }
    Sound &s = g_snd[id];
    s = Sound();
    s.addr = g_next;
    s.group = (u16)(group < GROUPS ? group : 0);
    s.loop = loop;
    s.loaded = true;
    u32 rate = be32(&d[0x10]);
    s.pitch = (u16)((rate << 12) / 48000);
    s.ms = rate >= 28 ? be32(&d[0xc]) * 1000 / (rate / 28 << 4) : 0;
    if (loop) {
        d[0x41] |= 6; // the loop starts at the first block
        d[size - 15] |= 3; // and ends at the last
    }
    spu_upload(s.addr, &d[0x40], size - 0x40);
    g_next += size - 0x40;
    if (g_sndLog)
        rt_log("[snd] v%d load sound %u: %u bytes, %u Hz, %u ms, group %u%s\n", g_vblankCount, id, size, rate, s.ms,
               s.group, loop ? ", loop" : "");
}
static void loadStream(const u32 *a) {
    u32 l = a[0] >> 16, r = a[0] & 0xffff;
    bool stereo = a[3] & 0xff, loop = a[3] >> 8 & 0xff;
    if (!(a[1] & 0xff) || l >= STREAMS || (stereo && r >= STREAMS) || g_str[l].loaded || g_str[l].playing)
        return;
    std::vector<u8> h(2048);
    if (!iso_read(a[4], 1, h.data())) {
        rt_log("[snd] stream %u: unreadable at %u\n", l, a[4]);
        return;
    }
    u32 rate = be32(&h[0x10]);
    Stream s;
    s.lsn = a[4];
    s.size = a[10];
    s.group = (u16)(a[2] < GROUPS ? a[2] : 0);
    s.pitch = (u16)((rate << 12) / 48000);
    s.ms = rate >= 28 ? (be32(&h[0xc]) >> 4) * 1000 / (rate / 28) : 0;
    s.loop = loop;
    s.loaded = true;
    if (stereo) {
        g_str[r] = s;
        g_str[r].side = 'R';
        g_str[r].pair = (int)l;
        s.side = 'L';
        s.pair = (int)r;
    }
    g_str[l] = s;
    rt_log("[snd] v%d stream %u at %u: %u bytes, %u Hz, %.1f s, group %u%s%s\n", g_vblankCount, l, a[4], s.size, rate,
           s.ms / 1000.0, s.group, stereo ? ", stereo" : "", loop ? ", loop" : "");
}

// ------------------------------------------------------------------ playing
static void startPitch(Voice &v, u16 pitch) {
    v.pitch = pitch;
    if (g_groupPause[groupOf(v)]) {
        v.saved = pitch;
        v.pitch = 0;
        v.paused = true;
    }
}
static void playStreamVoice(int n, Stream &s, int pair) {
    Voice &v = g_v[n];
    v = Voice();
    v.str = &s;
    v.pair = pair;
    v.curL = v.tgtL = level(s.volL, s.group, true);
    v.curR = v.tgtR = level(s.volR, s.group, true);
    startPitch(v, s.pitch);
    v.playing = s.playing = true;
}
static void playSound(const u32 *a) {
    u32 l = a[0] >> 16, r = a[0] & 0xffff;
    int n = vindex(a[2]), pn = vindex(a[3]);
    if (n < 0)
        return;
    if (a[1] == 0) {
        if (l >= SOUNDS || !g_snd[l].loaded)
            return;
        stopVoice(n);
        Voice &v = g_v[n];
        v = Voice();
        v.snd = &g_snd[l];
        v.side = (char)a[6];
        if ((int)a[4] != -1)
            v.volL = (s16)a[4];
        if ((int)a[5] != -1)
            v.volR = (s16)a[5];
        v.curL = v.tgtL = level(v.volL, v.snd->group, false);
        v.curR = v.tgtR = level(v.volR, v.snd->group, false);
        startPitch(v, (int)a[7] == -1 ? v.snd->pitch : (u16)a[7]);
        v.playing = true;
        spu_key_on(n, v.snd->addr, v.pitch, 0x000f, 0x1fc0, 0, 0); // libsd's default envelope: full at once, no release
        apply(n);
    } else if (a[1] == 1) {
        if (l >= STREAMS || !g_str[l].loaded || g_str[l].playing)
            return;
        Stream &s = g_str[l];
        bool stereo = s.side == 'L' && s.pair == (int)r;
        if (stereo && pn < 0)
            return;
        s.volL = (int)a[4] < 0 ? 100 : (int)a[4];
        s.volR = (int)a[5] < 0 ? 100 : (int)a[5];
        stopVoice(n);
        if (stereo) {
            stopVoice(pn);
            Stream &t = g_str[r];
            t.volL = 0;
            t.volR = s.volR;
            s.volR = 0;
            playStreamVoice(pn, t, n);
        }
        spu_vag_start((int)l, s.lsn, s.size, stereo, s.loop);
        playStreamVoice(n, s, stereo ? pn : -1);
        apply(n);
    }
}

static void togglePause(Voice &v) {
    if (!v.paused) {
        v.saved = v.pitch;
        v.pitch = 0;
    } else
        v.pitch = v.saved;
    v.paused = !v.paused;
}
static void setTarget(Voice &v, int l, int r) {
    v.tgtL = level(l, groupOf(v), v.str);
    v.tgtR = level(r, groupOf(v), v.str);
}
// a = {ids, relative, time in ms, left, right}
static void volume(int n, const u32 *a) {
    Voice &v = g_v[n], *p = v.pair >= 0 ? &g_v[v.pair] : nullptr;
    int l = (int)a[3], r = (int)a[4], time = (int)a[2];
    if (time > 0) { // fade, both sides to the left value
        int t = a[1] ? v.curL * l / 100 : level(l, groupOf(v), v.str);
        v.rate = (int)((s64)abs(t - v.curL) * 1000 / time);
        v.rem = 0;
        v.tgtL = v.tgtR = t;
        if (t == 0)
            v.stopAtZero = true;
        return;
    }
    for (Voice *q : {&v, p}) {
        if (!q)
            continue;
        if (a[1]) {
            q->tgtL = q->curL * l / 100;
            q->tgtR = q->curR * r / 100;
        } else
            setTarget(*q, l, r);
    }
}
// a[6] relative (percent), a[7] time in ms, a[8] pitch
static void pitch(int n, const u32 *a) {
    Voice &v = g_v[n], *p = v.pair >= 0 ? &g_v[v.pair] : nullptr;
    if (v.paused)
        return;
    int t = a[6] ? (int)v.pitch * (int)a[8] / 100 : (int)a[8];
    t = t < 1 ? 1 : t > FULL ? FULL : t;
    if ((int)a[7] > 0) {
        v.pitchRate = (int)((s64)abs(t - (int)v.pitch) * 1000 / (int)a[7]);
        v.pitchRem = 0;
        v.pitchTgt = (u16)t;
        return;
    }
    v.pitchRate = 0;
    v.pitch = (u16)t;
    if (p)
        p->pitch = (u16)t;
    apply(n);
}

static int toward(int c, int t, int step) {
    return c < t ? (c + step > t ? t : c + step) : (c - step < t ? t : c - step);
}
void ps2snd_tick() { // once a millisecond of sound (ServiceVoices, StreamEntry)
    for (int n = 0; n < VOICES; n++) {
        Voice &v = g_v[n];
        if (!v.playing || (v.str && v.str->side == 'R'))
            continue;
        if (v.str ? !spu_vag_on((int)(v.str - g_str)) : !spu_voice_on(n)) { // played to its end
            stopVoice(n);
            continue;
        }
        Voice *p = v.pair >= 0 ? &g_v[v.pair] : nullptr;
        bool pairStream = v.str && v.str->side == 'L';
        if (v.stopAtZero && v.curL == 0 && v.curR == 0 && (v.str || v.snd->loop)) {
            stopVoice(n);
            continue;
        }
        bool changed = false;
        if (v.pitchRate && !v.paused && v.pitch != v.pitchTgt) {
            int s = v.pitchRate + v.pitchRem;
            v.pitchRem = s % 1000;
            v.pitch = (u16)toward(v.pitch, v.pitchTgt, s / 1000);
            if (p)
                p->pitch = v.pitch;
            changed = true;
        }
        if (v.curL != v.tgtL || (!pairStream && v.curR != v.tgtR) || (pairStream && p && p->curR != p->tgtR)) {
            int step = 0x100;
            if (v.rate) {
                step = (v.rate + v.rem) / 1000;
                v.rem = (v.rate + v.rem) % 1000;
            }
            v.curL = toward(v.curL, v.tgtL, step);
            if (!pairStream)
                v.curR = toward(v.curR, v.tgtR, step);
            else if (p) {
                if (v.rate)
                    p->tgtR = v.tgtL;
                p->curR = toward(p->curR, p->tgtR, step);
            }
            if (v.curL == v.tgtL && (pairStream ? !p || p->curR == p->tgtR : v.curR == v.tgtR))
                v.rate = v.rem = 0;
            changed = true;
        }
        if (changed)
            apply(n);
    }
}

// ------------------------------------------------------------------ commands
static const char *name(u32 f) {
    static const char *N[0x27] = {"?",
                                  "Init",
                                  "MasterReverb",
                                  "MasterVolume",
                                  "LoadSound",
                                  "LoadSoundCD",
                                  "LoadStream",
                                  "LoadStreamCD",
                                  "Play",
                                  "StopVoice",
                                  "PauseVoice",
                                  "StopAll",
                                  "FadeOutAll",
                                  "?",
                                  "ReverbSound",
                                  "Duration",
                                  "Pitch",
                                  "PanVoice",
                                  "PitchVoice",
                                  "VolumeVoice",
                                  "ReverbVoice",
                                  "Settings",
                                  "VolumeGroup",
                                  "PauseGroup",
                                  "StopGroup",
                                  "ReverbGroup",
                                  "InitMovie",
                                  "MovieBuffer",
                                  "StartMovie",
                                  "PauseMovie",
                                  "StopMovie",
                                  "MovieStatus",
                                  "Batch1",
                                  "Batch2",
                                  "?",
                                  "ClearMemory",
                                  "MemoryUsed",
                                  "IsPlaying",
                                  "BatchesWaiting"};
    return f < 0x27 ? N[f] : "?";
}
static u32 exec(u32 f, const u32 *a) {
    static u32 count[0x40];
    if (f < 0x40 && count[f]++ == 0)
        rt_log("[snd] first %s (0x%x): %x %x %x %x %x %x %x %x %x\n", name(f), f, a[0], a[1], a[2], a[3], a[4], a[5],
               a[6], a[7], a[8]);
    else if (g_sndLog && f != 0x1f && f != 0x25 && f != 0x26 && f != 0x15 && f != 5)
        rt_log("[snd] v%d %s %x %x %x %x %x %x %x %x %x\n", g_vblankCount, name(f), a[0], a[1], a[2], a[3], a[4], a[5],
               a[6], a[7], a[8]);
    int n = vindex(a[0] >> 16), grp = a[0] < GROUPS ? (int)a[0] : -1;
    switch (f) {
        case 0x01: // Init(streams)
            g_maxStreams = a[0];
            g_next = 0x15020 + a[0] * 0x6000;
            for (int &g : g_group)
                g = 100;
            memset(g_groupPause, 0, sizeof g_groupPause);
            return 0x221;
        case 0x03: // SetMasterVolume(relative, percent)
            g_master = a[0] ? g_master * (int)a[1] / 100 : (int)a[1] * FULL / 100;
            spu_master(g_master * 2);
            return 0;
        case 0x05: // LoadSoundCD
            if ((a[1] & 0xff) != 1) {
                bool loop = a[3] >> 8 & 0xff;
                loadSound(a[0] >> 16, a[4], a[8], a[10], a[2], loop);
                if ((a[3] & 0xff) == 'S')
                    loadSound(a[0] & 0xffff, a[5], a[9], a[11], a[2], loop);
            }
            return 0;
        case 0x07:
            loadStream(a);
            return 0;
        case 0x08:
            playSound(a);
            return 0;
        case 0x09:
            if (n >= 0)
                stopVoice(n);
            return 0;
        case 0x0a: // PauseVoice: a toggle
            if (n >= 0 && g_v[n].playing) {
                togglePause(g_v[n]);
                if (g_v[n].pair >= 0)
                    togglePause(g_v[g_v[n].pair]);
                apply(n);
            }
            return 0;
        case 0x0b:
            for (int k = 0; k < VOICES; k++)
                stopOne(k);
            return 0;
        case 0x0c: // FadeOutAllVoices: the SPU's own linear sweep, full to silence in 11 s
            for (Voice &v : g_v)
                if (v.playing) {
                    v.tgtL = v.tgtR = 0;
                    v.rate = 1500;
                    v.stopAtZero = true;
                }
            return 0;
        case 0x0f: // GetSoundDuration, ms
            return a[1] == 0 ? (a[0] >> 16 < SOUNDS ? g_snd[a[0] >> 16].ms : 0)
                             : (a[0] >> 16 < STREAMS ? g_str[a[0] >> 16].ms : 0);
        case 0x10: // GetSoundPitch
            return a[1] == 0 ? (a[0] >> 16 < SOUNDS ? g_snd[a[0] >> 16].pitch : 0)
                             : (a[0] >> 16 < STREAMS ? g_str[a[0] >> 16].pitch : 0);
        case 0x11: // PanVoice
            if (n >= 0 && g_v[n].playing) {
                g_v[n].side = (char)a[5];
                setTarget(g_v[n], (int)a[3], (int)a[4]);
                if (g_v[n].pair >= 0)
                    setTarget(g_v[g_v[n].pair], (int)a[3], (int)a[4]);
                apply(n);
            }
            return 0;
        case 0x12:
            if (n >= 0 && g_v[n].playing)
                pitch(n, a);
            return 0;
        case 0x13:
            if (n >= 0 && g_v[n].playing) {
                if ((int)a[2] <= 0 && !a[1]) {
                    g_v[n].volL = (s16)a[3];
                    g_v[n].volR = (s16)a[4];
                } else if ((int)a[2] > 0)
                    g_v[n].volL = g_v[n].volR = (s16)a[3];
                volume(n, a);
            }
            return 0;
        case 0x15: // SettingsVoice: volume, pan and pitch at once
            if (n >= 0 && g_v[n].playing) {
                g_v[n].side = (char)a[5];
                if ((int)a[3] != -1 || (int)a[4] != -1)
                    volume(n, a);
                if ((int)a[8] != -1)
                    pitch(n, a);
                apply(n);
            }
            return 0;
        case 0x16: // VolumeGroup(group, -, percent)
            if (grp < 0)
                return 0;
            g_group[grp] = (int)a[2];
            for (Voice &v : g_v) {
                if (!v.playing || (grp != (v.str ? 1 : 0) && groupOf(v) != grp))
                    continue;
                if (v.str)
                    setTarget(v, v.str->volL, v.str->volR);
                else
                    setTarget(v, v.volL, v.volR);
            }
            return 0;
        case 0x17: // PauseGroup: a toggle
            if (grp < 0)
                return 0;
            g_groupPause[grp] = !g_groupPause[grp];
            for (int k = 0; k < VOICES; k++)
                if (g_v[k].playing && groupOf(g_v[k]) == grp) {
                    togglePause(g_v[k]);
                    apply(k);
                }
            return 0;
        case 0x18:
            for (int k = 0; k < VOICES; k++)
                if (grp >= 0 && g_v[k].playing && groupOf(g_v[k]) == grp)
                    stopVoice(k);
            return 0;
        case 0x1a: // InitMovieSound(stream << 16)
            return 0;
        case 0x1b: // GetMovieSoundBuffer
            spu_stream_reset(STREAM_BUF + (a[0] >> 16 & 15) * 0x6000, 0x6000);
            return STREAM_BUF + (a[0] >> 16 & 15) * 0x6000;
        case 0x1c:
            spu_stream_start();
            return 0;
        case 0x1d:
            spu_stream_pause();
            return 0;
        case 0x1e:
            spu_stream_stop();
            return 0;
        case 0x1f: // the address being played
            return spu_stream_pos();
        case 0x23: // ClearMemory
            g_next = 0x15020 + g_maxStreams * 0x6000;
            for (Stream &s : g_str)
                s.loaded = s.playing = false;
            return 0;
        case 0x24:
        case 0x26: // AreBatchesWaiting: they run at once here
            return 0;
        case 0x25: { // IsPlaying(ids, ..., [4] stereo)
            int p = vindex(a[0] & 0xffff);
            return n >= 0 && g_v[n].playing && (a[4] != 1 || (p >= 0 && g_v[p].playing));
        }
        case 0x04:
        case 0x06: { // by file name: the game uses the disc position versions
            static int k = 0;
            if (k++ < 5)
                rt_log("[snd] %s by name not supported\n", name(f));
            return 0;
        }
        case 0x02:
        case 0x0e:
        case 0x14:
        case 0x19: // reverb: not done yet
            return 0;
    }
    return 0xffffff98;
}

bool ps2snd_rpc(u32 server, u32 fno, u32 send, u32 ssize, u32 recv, u32 rsize) {
    if (server != 0x12346 && server != 0x23456 && server != 0x34567)
        return false;
    enum { ENTRY = 0x114 }; // a batch: count, -, then {command, 0x110 bytes of arguments}
    u32 r = 0, a[16];
    if (fno == 0x20 || fno == 0x21) {
        u32 n = send ? rd32(send) : 0;
        for (u32 k = 0; k < n && 8 + (k + 1) * ENTRY <= ssize; k++) {
            u32 e = send + 8 + k * ENTRY;
            for (int j = 0; j < 16; j++)
                a[j] = rd32(e + 4 + j * 4);
            exec(rd32(e), a);
        }
    } else {
        for (u32 j = 0; j < 16; j++)
            a[j] = send && j * 4 + 4 <= ssize ? rd32(send + j * 4) : 0;
        r = exec(fno, a);
    }
    for (u32 k = 0; recv && k + 4 <= rsize; k += 4)
        wr32(recv + k, k ? 0 : r);
    return true;
}
void ps2snd_sifdma(u32 src, u32 dst, u32 size) { // movie sound goes to the IOP this way
    spu_iop_write(dst, src, size);
}