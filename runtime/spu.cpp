// Sound output: a small SPU2 voice mixer (2 x 24 ADPCM voices, 48 kHz) plus the movie sound stream, mixed on the game thread
// one VBLANK at a time (so it follows game time) and played by an output thread through waveOut. Mixer core from Roadkill.
// What drives it is the sound driver (ps2snd.cpp). IOP memory is modelled only as far as SIF DMA writes reach it.
// ATV_MUTE=1 silences the speakers, ATV_WAV=<file> also writes everything mixed to a WAV file. Test runs (ATV_TEST) never
// open an audio device.
#include "rt.h"
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

static const u32 SPU_SIZE = 0x200000, IOP_SIZE = 0x200000;
u8 g_spuRam[SPU_SIZE], g_iopRam[IOP_SIZE];
static std::mutex g_mx; // the output queue, shared with the audio thread

enum { OFF, ATTACK, DECAY, SUSTAIN, RELEASE };
struct Voice {
    s16 volL = 0, volR = 0;
    u16 pitch = 0, adsr1 = 0, adsr2 = 0;
    u32 ssa = 0, lsa = 0, nax = 0;
    int phase = OFF, env = 0, envWait = 0;
    s16 pcm[28] = {};
    int idx = 28;
    u8 flags = 0;
    s16 h[4] = {};
    int s1 = 0, s2 = 0;
    u32 frac = 0;
};
struct Core {
    Voice v[24];
    u32 endx = 0;
};
static Core g_core[2];
static u32 g_statKon;
static int g_statPeak;

// ---- movie sound: a ring in IOP memory of 1 KB blocks (256 left, then 256 right 16-bit samples, 48 kHz), played while
// the game has filled it; blocks it was late for are silent
static struct {
    bool on = false;
    u32 addr = 0, size = 0, pos = 0; // pos: byte offset of the block playing
    int frame = 0;
    s64 avail = 0; // bytes written and not yet played
    s16 vol = 0x7fff;
    bool dry = false; // the block playing was not refilled in time
} g_blk;

static void decodeBlock(Voice &v) {
    static const int F0[5] = {0, 60, 115, 98, 122}, F1[5] = {0, 0, -52, -55, -60};
    const u8 *b = g_spuRam + (v.nax & (SPU_SIZE - 16));
    int shift = b[0] & 15, f = std::min(b[0] >> 4, 4);
    if (shift > 12)
        shift = 9;
    v.flags = b[1];
    if (v.flags & 4)
        v.lsa = v.nax;
    for (int k = 0; k < 28; k++) {
        int n = (b[2 + k / 2] >> ((k & 1) * 4)) & 15;
        int s = ((s16)(n << 12) >> shift) + ((v.s1 * F0[f] + v.s2 * F1[f] + 32) >> 6);
        s = std::max(-32768, std::min(32767, s));
        v.s2 = v.s1;
        v.s1 = s;
        v.pcm[k] = (s16)s;
    }
    v.idx = 0;
}
static void nextSample(Core &co, int n, Voice &v) {
    if (v.idx >= 28) { // block used up: follow its flags
        if (v.flags & 1) {
            co.endx |= 1u << n;
            v.nax = v.lsa;
            if (!(v.flags & 2)) {
                v.phase = OFF;
                v.env = 0;
                return;
            }
        } else
            v.nax = (v.nax + 16) & (SPU_SIZE - 16);
        decodeBlock(v);
    }
    v.h[0] = v.h[1];
    v.h[1] = v.h[2];
    v.h[2] = v.h[3];
    v.h[3] = v.pcm[v.idx++];
}

// One 48 kHz step of the ADSR envelope. rate 0..127: the step shrinks, then the interval grows, by 2 every 4 rates.
static void envStep(Voice &v, int rate, bool expo, bool down) {
    if (rate >= 0x7f)
        return;
    if (expo && !down && v.env > 0x6000)
        rate = std::min(rate + 8, 0x7f);
    int sh = rate >> 2, st = down ? -8 + (rate & 3) : 7 - (rate & 3);
    int step = st * (1 << std::max(0, 11 - sh)), wait = 1 << std::max(0, sh - 11);
    if (expo && down)
        step = (step * v.env) >> 15;
    if (++v.envWait < wait)
        return;
    v.envWait = 0;
    v.env = std::max(0, std::min(0x7fff, v.env + step));
}
static void envelope(Voice &v) {
    switch (v.phase) {
        case ATTACK:
            envStep(v, (v.adsr1 >> 8) & 0x7f, v.adsr1 & 0x8000, false);
            if (v.env >= 0x7fff)
                v.phase = DECAY;
            break;
        case DECAY: {
            int target = std::min(((v.adsr1 & 15) + 1) << 11, 0x7fff);
            if (v.env > target)
                envStep(v, ((v.adsr1 >> 4) & 15) << 2, true, true);
            if (v.env <= target)
                v.phase = SUSTAIN;
            break;
        }
        case SUSTAIN:
            envStep(v, (v.adsr2 >> 6) & 0x7f, v.adsr2 & 0x8000, v.adsr2 & 0x4000);
            break;
        case RELEASE:
            envStep(v, (v.adsr2 & 31) << 2, v.adsr2 & 0x20, true);
            if (v.env == 0)
                v.phase = OFF;
            break;
    }
}
static bool voiceSample(Core &co, int n, int &e) {
    Voice &v = co.v[n];
    if (v.phase == OFF)
        return false;
    v.frac += std::min<u32>(v.pitch, 0x3fff);
    while (v.frac >= 0x1000 && v.phase != OFF) {
        v.frac -= 0x1000;
        nextSample(co, n, v);
    }
    if (v.phase == OFF)
        return false;
    envelope(v);
    // 4-point cubic (Catmull-Rom) interpolation between h[1] and h[2]
    float t = v.frac / 4096.f, a = v.h[0], b = v.h[1], cc = v.h[2], d = v.h[3];
    float s = b + 0.5f * t * (cc - a + t * (2 * a - 5 * b + 4 * cc - d + t * (3 * (b - cc) + d - a)));
    e = (int)(s * v.env) >> 15;
    return true;
}
static u32 g_statDry; // blocks of movie sound the game was too late for
static void blockSample(int &l, int &r) {
    // The ring runs on when the game is behind, as the PS2's DMA does: the game takes a play position that has stopped on its
    // write position for a full ring and never writes again. What was not refilled in time is silent.
    if (g_blk.frame == 0 && (g_blk.dry = g_blk.avail < 1024))
        g_statDry++;
    if (!g_blk.dry) {
        const u8 *p = g_iopRam + ((g_blk.addr + g_blk.pos + g_blk.frame * 2) & (IOP_SIZE - 2));
        s16 a, b;
        memcpy(&a, p, 2);
        memcpy(&b, p + 512, 2);
        l += (a * g_blk.vol) >> 15;
        r += (b * g_blk.vol) >> 15;
    }
    if (++g_blk.frame == 256) {
        g_blk.frame = 0;
        if (!g_blk.dry)
            g_blk.avail -= 1024;
        if ((g_blk.pos += 1024) >= g_blk.size)
            g_blk.pos = 0;
    }
}
static int g_master = 0x7fff;
void spu_master(int vol) {
    g_master = std::max(0, std::min(0x7fff, vol));
}
static void mixStreams(s64 &L, s64 &R);
static void mix(s16 *out, int frames, bool mono) {
    for (int i = 0; i < frames; i++) {
        s64 L = 0, R = 0;
        for (Core &co : g_core) {
            int l = 0, r = 0;
            for (int n = 0; n < 24; n++) {
                Voice &v = co.v[n];
                int e;
                if (!voiceSample(co, n, e))
                    continue;
                l += (e * v.volL) >> 15;
                r += (e * v.volR) >> 15;
            }
            if (&co == g_core && g_blk.on)
                blockSample(l, r);
            L += l;
            R += r;
        }
        mixStreams(L, R);
        L = L * g_master >> 15;
        R = R * g_master >> 15;
        if (mono)
            L = R = (L + R) / 2;
        out[i * 2] = (s16)std::max<s64>(-32768, std::min<s64>(32767, L));
        out[i * 2 + 1] = (s16)std::max<s64>(-32768, std::min<s64>(32767, R));
        g_statPeak = std::max(g_statPeak, std::max(abs(out[i * 2]), abs(out[i * 2 + 1])));
    }
}

// --------------------------------------------------------------- voice API (ps2snd.cpp): voices 0-47 = core * 24 + voice.
// Volumes are signed, 0x7fff = full (negative: phase inverted); pitch 0x1000 = 48 kHz.
void spu_upload(u32 addr, const u8 *p, u32 n) {
    for (u32 k = 0; k < n; k++)
        g_spuRam[(addr + k) & (SPU_SIZE - 1)] = p[k];
}
static Voice &voice(int n) {
    return g_core[(n / 24) & 1].v[n % 24];
}
void spu_key_on(int n, u32 ssa, u16 pitch, u16 adsr1, u16 adsr2, s16 vl, s16 vr) {
    Voice &v = voice(n);
    v.ssa = ssa & (SPU_SIZE - 16);
    v.nax = v.lsa = v.ssa;
    v.pitch = pitch;
    v.adsr1 = adsr1;
    v.adsr2 = adsr2;
    v.volL = vl;
    v.volR = vr;
    v.s1 = v.s2 = 0;
    v.frac = 0;
    memset(v.h, 0, sizeof v.h);
    v.phase = ATTACK;
    v.env = 0;
    v.envWait = 0;
    g_core[(n / 24) & 1].endx &= ~(1u << (n % 24));
    decodeBlock(v);
    g_statKon++;
}
void spu_key_off(int n) {
    Voice &v = voice(n);
    if (v.phase != OFF)
        v.phase = RELEASE;
}
void spu_voice_kill(int n) {
    Voice &v = voice(n);
    v.phase = OFF;
    v.env = 0;
}
void spu_set_vol(int n, s16 vl, s16 vr) {
    voice(n).volL = vl;
    voice(n).volR = vr;
}
void spu_set_pitch(int n, u16 pitch) {
    voice(n).pitch = pitch;
}
bool spu_voice_on(int n) {
    return voice(n).phase != OFF;
}

// --------------------------------------------------------------- VAG streams (music, speech): ADPCM read from the disc as it
// plays. Mono: blocks from 0x40. Stereo: from 0x800, one left and one right 16-byte block in turn.
struct VagCh {
    int idx = 28, s1 = 0, s2 = 0;
    s16 pcm[28] = {}, h[4] = {};
    void next() {
        h[0] = h[1];
        h[1] = h[2];
        h[2] = h[3];
        h[3] = pcm[idx++];
    }
};
struct VagStream {
    bool on = false, stereo = false, loop = false, end = false;
    u32 lsn = 0, start = 0, size = 0, pos = 0; // bytes from the start of the file
    std::vector<u8> buf;
    u32 bufAt = 0;
    VagCh ch[2];
    u32 pitch = 0, frac = 0;
    s16 vl = 0, vr = 0;
    const u8 *block(u32 at) {
        enum : u32 { CHUNK = 0x10000 };
        if (buf.empty() || at < bufAt || at + 16 > bufAt + buf.size()) {
            bufAt = at & ~(CHUNK - 1);
            u32 sectors = (std::min<u32>(CHUNK, size - bufAt) + 2047) / 2048;
            buf.assign(sectors * 2048, 0);
            if (!iso_read(lsn + bufAt / 2048, sectors, buf.data()))
                std::fill(buf.begin(), buf.end(), 0);
        }
        return &buf[at - bufAt];
    }
    void decode() { // the next block of each channel
        static const int F0[5] = {0, 60, 115, 98, 122}, F1[5] = {0, 0, -52, -55, -60};
        const u32 n = stereo ? 2 : 1;
        if (!end && loop && pos + 16 * n > size)
            pos = start;
        if (end || pos + 16 * n > size) {
            on = false;
            return;
        }
        for (u32 c = 0; c < n; c++) {
            VagCh &v = ch[c];
            const u8 *b = block(pos + c * 16);
            int shift = b[0] & 15, f = std::min(b[0] >> 4, 4);
            if (shift > 12)
                shift = 9;
            bool mark = (b[1] & 1) != 0; // the file's end block: silent, or the last one before the end
            if (mark && !loop)
                end = true;
            for (int k = 0; k < 28; k++) {
                int q = mark && b[1] == 7 ? 0 : (b[2 + k / 2] >> ((k & 1) * 4)) & 15;
                int s = ((s16)(q << 12) >> shift) + ((v.s1 * F0[f] + v.s2 * F1[f] + 32) >> 6);
                s = std::max(-32768, std::min(32767, s));
                v.s2 = v.s1;
                v.s1 = s;
                v.pcm[k] = (s16)s;
            }
            v.idx = 0;
        }
        pos += 16 * n;
    }
};
enum { VSTREAMS = 16 };
static VagStream g_vs[VSTREAMS];
static void streamSample(VagStream &s, int &l, int &r) {
    if (!s.on || !s.pitch)
        return;
    s.frac += s.pitch;
    while (s.frac >= 0x1000) {
        s.frac -= 0x1000;
        if (s.ch[0].idx >= 28)
            s.decode();
        if (!s.on)
            return;
        s.ch[0].next();
        if (s.stereo)
            s.ch[1].next();
    }
    float t = s.frac / 4096.f;
    auto cub = [t](const s16 *h) {
        float a = h[0], b = h[1], cc = h[2], d = h[3];
        return b + 0.5f * t * (cc - a + t * (2 * a - 5 * b + 4 * cc - d + t * (3 * (b - cc) + d - a)));
    };
    float a = cub(s.ch[0].h), b = s.stereo ? cub(s.ch[1].h) : a;
    l += (int)(a * s.vl) >> 15;
    r += (int)(b * s.vr) >> 15;
}
static void mixStreams(s64 &L, s64 &R) {
    int l = 0, r = 0;
    for (VagStream &s : g_vs)
        streamSample(s, l, r);
    L += l;
    R += r;
}
void spu_vag_start(int n, u32 lsn, u32 bytes, bool stereo, bool loop) {
    VagStream &s = g_vs[n];
    s = VagStream();
    s.lsn = lsn;
    s.size = bytes;
    s.start = s.pos = stereo ? 0x800 : 0x40;
    s.stereo = stereo;
    s.loop = loop;
    s.on = bytes > s.start;
}
void spu_vag_stop(int n) {
    g_vs[n].on = false;
}
void spu_vag_set(int n, u16 pitch, s16 vl, s16 vr) {
    g_vs[n].pitch = pitch;
    g_vs[n].vl = vl;
    g_vs[n].vr = vr;
}
bool spu_vag_on(int n) {
    return g_vs[n].on;
}
// --------------------------------------------------------------- movie stream API (ps2snd.cpp)
void spu_iop_write(u32 dst, u32 src, u32 size) { // SIF DMA from EE memory
    for (u32 k = 0; k < size; k++)
        g_iopRam[(dst + k) & (IOP_SIZE - 1)] = rd8(src + k);
    if (g_blk.size && dst >= g_blk.addr && dst < g_blk.addr + g_blk.size)
        g_blk.avail = std::min<s64>(g_blk.avail + size, g_blk.size);
}
void spu_stream_reset(u32 addr, u32 size) {
    g_blk = {};
    g_blk.addr = addr;
    g_blk.size = size & ~1023u;
    g_blk.vol = 0x7fff;
}
void spu_stream_start() {
    g_blk.on = g_blk.size != 0;
}
void spu_stream_pause() {
    g_blk.on = !g_blk.on;
}
void spu_stream_stop() {
    g_blk.on = false;
}
u32 spu_stream_pos() { // IOP address of the block playing
    return g_blk.addr + g_blk.pos;
}
// --------------------------------------------------------------- mixed on the game thread, one VBLANK at a time
enum { QCAP = 16384, QMAX = 6000 }; // queue size; above QMAX frames (125 ms) the oldest are dropped
static s16 g_q[QCAP][2];
static u32 g_qHead, g_qLen; // g_mx held
static bool g_started;
static void startOutput();
void spu_vblank() {
    if (!g_started)
        startOutput();
    static u32 acc = 0;
    acc += 8008;
    int n = acc / 10;
    acc %= 10; // 48000 Hz / 59.94 = 800.8 frames
    static s16 tmp[1024 * 2];
    void ps2snd_tick();
    static int toTick = 0; // the driver's loop runs once a millisecond: 48 frames
    for (int at = 0; at < n;) {
        if (toTick == 0) {
            ps2snd_tick();
            toTick = 48;
        }
        int k = std::min(toTick, n - at);
        mix(tmp + at * 2, k, false);
        at += k;
        toTick -= k;
    }
    std::lock_guard<std::mutex> lk(g_mx);
    for (int i = 0; i < n; i++) {
        if (g_qLen == QMAX) {
            g_qHead = (g_qHead + 1) % QCAP;
            g_qLen--;
        }
        memcpy(g_q[(g_qHead + g_qLen++) % QCAP], tmp + i * 2, 4);
    }
}
static u32 g_statGaps; // times the queue ran dry
// The game mixes a VBLANK at a time and not on the dot, so some sound is kept in reserve: playing starts (and starts again
// after a gap) once the reserve is there, and a rate change of at most 0.5% brings it back when the clocks drift apart.
static void takeQueued(s16 *out, int frames) { // g_mx held
    enum { RESERVE = 2000 };
    static bool playing = false;
    static double avg = RESERVE, frac = 0;
    avg += (g_qLen - avg) * 0.02; // over about half a second
    double off = (avg - RESERVE) / RESERVE, step = fabs(off) < 0.25 ? 1 : 1 + std::clamp(off * 0.005, -0.005, 0.005);
    for (int i = 0; i < frames; i++) {
        if (!playing && g_qLen >= RESERVE) {
            playing = true;
            avg = g_qLen;
        }
        if (playing && g_qLen < 5) {
            playing = false;
            g_statGaps++;
        }
        if (!playing) {
            memset(out + i * 2, 0, 4);
            continue;
        }
        float t = (float)frac;
        for (int c = 0; c < 2; c++) {
            auto q = [c](u32 k) {
                return (float)g_q[(g_qHead + k) % QCAP][c];
            };
            float a = q(0), b = q(1), cc = q(2), d = q(3);
            float s = b + 0.5f * t * (cc - a + t * (2 * a - 5 * b + 4 * cc - d + t * (3 * (b - cc) + d - a)));
            out[i * 2 + c] = (s16)std::clamp(lrintf(s), -32768l, 32767l);
        }
        for (frac += step; frac >= 1; frac -= 1) {
            g_qHead = (g_qHead + 1) % QCAP;
            g_qLen--;
        }
    }
}
// --------------------------------------------------------------- output thread
static void audioThread() {
    enum { FRAMES = 480, NBUF = 6 }; // 10 ms each, 60 ms queued
    static s16 pcm[NBUF][FRAMES * 2];
    static WAVEHDR hdr[NBUF];
    FILE *wav = getenv("ATV_WAV") ? fopen(getenv("ATV_WAV"), "wb") : nullptr;
    if (wav) {
        struct {
            char r[4];
            u32 n;
            char w[8];
            u32 fn;
            u16 fmt, ch;
            u32 hz, bps;
            u16 al, bits;
            char d[4];
            u32 dn;
        } h = {
            {'R', 'I', 'F', 'F'}, 0x7fffff00, {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '}, 16, 1, 2, 48000, 192000, 4, 16,
            {'d', 'a', 't', 'a'}, 0x7ffffe00};
        fwrite(&h, 44, 1, wav);
    }
    const bool mute = getenv("ATV_MUTE") || getenv("ATV_TEST");
    HWAVEOUT wo = nullptr;
    HANDLE ev = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    if (!mute) {
        WAVEFORMATEX wf = {WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0};
        MMRESULT r = waveOutOpen(&wo, WAVE_MAPPER, &wf, (DWORD_PTR)ev, 0, CALLBACK_EVENT);
        if (r != MMSYSERR_NOERROR) {
            wo = nullptr;
            rt_log("[snd] no audio output (error %u)\n", (unsigned)r);
        } else
            for (int k = 0; k < NBUF; k++) {
                hdr[k].lpData = (LPSTR)pcm[k];
                hdr[k].dwBufferLength = FRAMES * 4;
                waveOutPrepareHeader(wo, &hdr[k], sizeof hdr[k]);
                hdr[k].dwFlags |= WHDR_DONE;
            }
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    rt_log("[snd] audio thread running%s\n", wo ? "" : " (silent)");
    auto next = std::chrono::steady_clock::now();
    u64 total = 0;
    for (int k = 0;; k = (k + 1) % NBUF) {
        if (wo)
            while (!(*(volatile DWORD *)&hdr[k].dwFlags & WHDR_DONE))
                WaitForSingleObject(ev, 100);
        else {
            next += std::chrono::milliseconds(10);
            std::this_thread::sleep_until(next);
        }
        {
            std::lock_guard<std::mutex> lk(g_mx);
            takeQueued(pcm[k], FRAMES);
        }
        if (wav) {
            fwrite(pcm[k], FRAMES * 4, 1, wav);
            if (total % 48000 == 0)
                fflush(wav);
        }
        if (wo) {
            hdr[k].dwFlags &= ~WHDR_DONE;
            waveOutWrite(wo, &hdr[k], sizeof hdr[k]);
        }
        total += FRAMES;
        if (total % 480000 == 0) {
            rt_log("[snd] 10 s: %u key-ons, peak %d, movie stream %s, %u late blocks, %u gaps\n", g_statKon, g_statPeak,
                   g_blk.on ? "on" : "off", g_statDry, g_statGaps);
            g_statGaps = 0;
            g_statDry = 0;
            g_statKon = 0;
            g_statPeak = 0;
        }
    }
}
static void startOutput() {
    g_started = true;
    std::thread(audioThread).detach();
}
