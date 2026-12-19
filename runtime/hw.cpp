// EE hardware registers for ATV Offroad Fury (adapted from the Roadkill runtime).
// - DMA controller: every transfer completes at once. VIF0/VIF1/GIF go through vif1.cpp (VU0/VU1, GIF) to gs.cpp.
// - Timers 0-3: count from host time at the clock their MODE selects; overflow interrupts (INTC 9-12) when enabled.
//   ATV's main sets T0 and T1 to BUSCLK/256 with the overflow interrupt; timeGetTime builds a 32-bit clock from T0.
// - GS privileged registers, VBLANK at 59.94 Hz: delivered when the game polls (timer/Count reads, INTC_STAT, GS CSR).
#include "rt.h"
#include "gfx.h"
#include <chrono>
#include <thread>
#include <map>
#include <algorithm>
#include <cstring>

static u32 g_eeRegs[0x10000 / 4]; // 0x10000000-0x1000ffff
u64 g_gsPriv[0x2000 / 8];          // 0x12000000-0x12001fff
static std::map<u32, int> g_dmaKicks;
void ipu_write(u32 a, u32 v); // ipu.cpp
u32 ipu_read(u32 a);
void ipu_dma_to(u32 chcr, u32 &madr, u32 qwc, u32 &tadr);
void gs_download(u32 madr, u32 qwc);
void ipu_dma_from(u32 madr, u32 qwc);
int g_vblankCount = 0;
static int g_flips; // DISPFB1 writes: the game's frames
static int g_flipGap[6], g_lastFlip; // how many VBLANKs each frame stayed up (0: two flips in one; 5: five or more)
using Clock = std::chrono::steady_clock;

static u32 &ee(u32 a) {
    return g_eeRegs[(a & 0xffff) / 4];
}

static const u32 CHCR[10] = {0x10008000, 0x10009000, 0x1000a000, 0x1000b000, 0x1000b400,
                             0x1000c000, 0x1000c400, 0x1000c800, 0x1000d000, 0x1000d400};
static const char *CHNAME[10] = {"VIF0", "VIF1", "GIF", "fromIPU", "toIPU", "SIF0", "SIF1", "SIF2", "fromSPR", "toSPR"};

// ------------------------------------------------------------------ timers
// MODE bits: 0-1 clock (0 BUSCLK 147.456 MHz, 1 /16, 2 /256, 3 HBLANK 15.734 kHz), 6 zero return (COUNT goes back to 0
// on reaching COMP), 7 count enable, 8 compare interrupt, 9 overflow interrupt, 10 compare flag, 11 overflow flag (flags
// are write-1-clear). ATV Offroad Fury 2 times fades with T0 at BUSCLK/256, COMP 0xe100 and a compare interrupt that counts 100 ms.
struct Timer {
    Clock::time_point start; // when COUNT was last written (or the mode set)
    u32 base = 0;            // COUNT written then
    u64 lastOverflows = 0;   // overflows already signalled
    u64 lastCompares = 0;    // compare matches already signalled
};
static Timer g_tm[4];
static u32 timerBase(int n) {
    return 0x10000000u + n * 0x800u;
}
static double timerHz(u32 mode) {
    switch (mode & 3) {
        case 0:
            return 147456000.0;
        case 1:
            return 147456000.0 / 16;
        case 2:
            return 147456000.0 / 256;
        default:
            return 15734.0;
    }
}
static u64 timerTicks(int n) { // ticks since start, plus the base
    u32 mode = ee(timerBase(n) + 0x10);
    if (!(mode & 0x80))
        return g_tm[n].base;
    double s = std::chrono::duration<double>(Clock::now() - g_tm[n].start).count();
    return g_tm[n].base + (u64)(s * timerHz(mode));
}
static u32 timerComp(int n) {
    u32 c = ee(timerBase(n) + 0x20) & 0xffff;
    return c ? c : 0x10000;
}
static u32 timerCount(int n) { // what COUNT reads: wraps at COMP in zero-return mode, else at 0x10000
    u64 t = timerTicks(n);
    u32 mode = ee(timerBase(n) + 0x10);
    if ((mode & 0x40) && t >= g_tm[n].base)
        return (u32)(t % ((u64)timerComp(n) + 1) & 0xffff);
    return (u32)(t & 0xffff);
}
static void timerRestart(int n, u32 count) {
    g_tm[n].start = Clock::now();
    g_tm[n].base = count & 0xffff;
    g_tm[n].lastOverflows = 0;
    g_tm[n].lastCompares = 0;
}
// raise the overflow interrupt once per wrap that has happened (at most one per poll)
void timer_advance(int n, u32 ticks) {
    timerRestart(n, (u32)timerTicks(n) + ticks);
}
static void timersPoll() {
    for (int n = 0; n < 4; n++) {
        u32 &mode = ee(timerBase(n) + 0x10);
        if (!(mode & 0x80))
            continue;
        if (mode & 0x100) { // compare: once on reaching COMP, or once per period in zero-return mode
            u64 t = timerTicks(n), comp = timerComp(n);
            u64 m = t < comp ? 0 : (mode & 0x40) ? (t - comp) / (comp + 1) + 1 : (t - comp) / 0x10000 + 1;
            if (m > g_tm[n].lastCompares) {
                g_tm[n].lastCompares = m;
                mode |= 0x400;
                intc_raise(9 + n);
            }
        }
        if (!(mode & 0x200))
            continue;
        u64 ov = timerTicks(n) >> 16;
        if (ov > g_tm[n].lastOverflows) {
            g_tm[n].lastOverflows = ov;
            mode |= 0x800;
            intc_raise(9 + n);
        }
    }
}

// ------------------------------------------------------------------ VBLANK
static Clock::time_point g_nextVblank = Clock::now();
extern "C" __declspec(dllimport) unsigned __stdcall timeBeginPeriod(unsigned ms);
static void vblankNow();

void hw_init() {
    memset(g_eeRegs, 0, sizeof g_eeRegs);
    memset(g_gsPriv, 0, sizeof g_gsPriv);
    g_gsPriv[0x1000 / 8] = 0x551b0000ull; // GS CSR: revision/id bits
    g_gsPriv[0x1010 / 8] = 0x7f00;        // GS IMR: every GS interrupt masked
    for (int n = 0; n < 4; n++)
        timerRestart(n, 0);
}

// Deliver VBLANK if it is due (no waiting). Called from timer and Count reads, semaphore waits, DMA kicks.
void hw_poll_vblank() {
    timersPoll();
    if (Clock::now() >= g_nextVblank)
        vblankNow();
}
// wait for the next VBLANK, then deliver it
void hw_wait_vblank() {
    static const bool fine = timeBeginPeriod(1) == 0; // 1 ms sleeps
    (void)fine;
    auto early = g_nextVblank - std::chrono::milliseconds(2);
    if (Clock::now() < early)
        std::this_thread::sleep_until(early);
    while (Clock::now() < g_nextVblank)
        std::this_thread::yield();
    vblankNow();
}
static void vblankNow() {
    using namespace std::chrono;
    auto now = Clock::now();
    g_nextVblank = std::max(g_nextVblank + nanoseconds(16683333), now - milliseconds(50));
    g_vblankCount++;
    // development: ATV_POKE=addr=value[,addr=value...] (hex words) holds guest memory at those values
    static const char *const poke = getenv("ATV_TEST") ? getenv("ATV_POKE") : nullptr;
    for (const char *p = poke; p;) {
        u32 at, v;
        if (sscanf(p, "%x=%x", &at, &v) == 2 && at < RAM_SIZE - 3)
            memcpy(g_ram + (at & ~3u), &v, 4);
        p = strchr(p, ',');
        if (p)
            p++;
    }
    ee(0x1000f000) |= 4 | 8;                                           // INTC_STAT: VBLANK_S, VBLANK_E
    __atomic_fetch_or(&g_gsPriv[0x1000 / 8], 0x8, __ATOMIC_SEQ_CST);   // CSR.VSINT
    __atomic_fetch_xor(&g_gsPriv[0x1000 / 8], 0x2000, __ATOMIC_SEQ_CST); // CSR.FIELD toggles
    intc_raise(2); // VBLANK start: GUIMaster's loading icon
    intc_raise(3); // VBLANK end: PSXVideoCard's VSyncComplete counter
    if (!(g_gsPriv[0x1010 / 8] & 0x800))
        intc_raise(
            0); // GS VSINT unmasked (IMR.VSMSK clear): ATV Offroad Fury 2 counts frames in a GS interrupt handler
    gs_vsync();    // show the display buffer
    void spu_vblank();
    spu_vblank();    // one VBLANK of sound
    if ((g_vblankCount % 600) == 0) {
        vif1_stats_dump();
        std::string k;
        for (auto &kv : g_dmaKicks) {
            char b[48];
            snprintf(b, sizeof b, " %s=%d", CHNAME[kv.first], kv.second);
            k += b;
        }
        rt_log("[hw] vblank %d, %.1f game frames/s, DMA kicks:%s\n", g_vblankCount, g_flips / 10.0, k.c_str());
        rt_log("[hw] frames shown for 1/2/3/4/5+ vblanks: %d %d %d %d %d (0: %d)\n", g_flipGap[1], g_flipGap[2],
               g_flipGap[3], g_flipGap[4], g_flipGap[5], g_flipGap[0]);
        memset(g_flipGap, 0, sizeof g_flipGap);
        g_flips = 0;
    }
}

// ------------------------------------------------------------------ DMA
void dmac_complete(int ch) {
    ee(0x1000e010) |= 1u << ch; // D_STAT.CIS
    if (ee(0x1000e010) & (1u << (16 + ch)))
        intc_raise(1); // INTC_DMAC (CIM set)
    extern void kernel_dmac_handlers(int ch);
    kernel_dmac_handlers(ch);
}

static void dmaKick(int ch, u32 chcr) {
    u32 base = CHCR[ch];
    u32 madr = ee(base + 0x10), qwc = ee(base + 0x20), tadr = ee(base + 0x30);
    ee(base) = chcr & ~0x100u; // transfers run to completion here: a handler run from inside sees the channel idle
    int n = ++g_dmaKicks[ch];
    if (n <= 5 || (n % 1000) == 0)
        rt_log("[dma] %s kick #%d chcr=%08x madr=%08x qwc=%x tadr=%08x\n", CHNAME[ch], n, chcr, madr, qwc, tadr);
    if (ch == 0)
        dma_vif0(chcr, madr, qwc, tadr);
    else if (ch == 1 && !(chcr & 1)) // VIF1 to memory: a GS download (FDR / BUSDIR set by the game)
        gs_download(madr, qwc);
    else if (ch == 1)
        dma_vif1(chcr, madr, qwc, tadr);
    else if (ch == 2)
        dma_gif(chcr, madr, qwc, tadr);
    else if (ch == 3)
        ipu_dma_from(madr, qwc);
    else if (ch == 4) {
        ipu_dma_to(chcr, madr, qwc, tadr);
        ee(base + 0x10) = madr;
        ee(base + 0x30) = tadr;
    }
    if (ch == 8 || ch == 9) { // scratchpad DMA, normal mode: copy now
        u32 sadr = ee(base + 0x80) & 0x3ff0;
        for (u32 k = 0; k < qwc; k++) {
            u32 m = (madr & 0x7fffffff) + k * 16, s = (sadr + k * 16) & 0x3ff0;
            if (ch == 8)
                wr128(m, *(u128 *)(g_spr + s));
            else
                *(u128 *)(g_spr + s) = rd128(m);
        }
    }
    ee(base) = chcr & ~0x100u; // STR cleared: done
    ee(base + 0x20) = 0;
    dmac_complete(ch);
    hw_poll_vblank();
}

// ------------------------------------------------------------------ register access
u32 hw_read32(u32 a) {
    if (a >= 0x12000000u)
        return (u32)(hw_read64(a & ~7u) >> ((a & 4) * 8));
    if (a < 0x10002000u) { // timers
        int n = (a >> 11) & 3;
        switch (a & 0x7f0) {
            case 0x000: // COUNT
                hw_poll_vblank();
                return timerCount(n);
            case 0x010:
                timersPoll();
                return ee(a);
        }
        return ee(a);
    }
    switch (a) {
        case 0x10003020:
            return 0; // GIF_STAT: idle
        case 0x10003c00:
            return 0; // VIF1_STAT: idle
        case 0x10003800:
            return 0; // VIF0_STAT
        case 0x10002000: // IPU_CMD, IPU_CTRL, IPU_BP, IPU_TOP: never busy
        case 0x10002010:
        case 0x10002020:
        case 0x10002030:
            return ipu_read(a);
        case 0x1000f000: // INTC_STAT: sceGsSyncV clears bit 2 and polls it; wait for a real VBLANK
            if (!(ee(a) & 4))
                hw_wait_vblank();
            return ee(a);
    }
    return ee(a);
}

void hw_write32(u32 a, u32 v) {
    if (a >= 0x12000000u) {
        hw_write64(a & ~7u, (a & 4) ? ((hw_read64(a & ~7u) & 0xffffffffull) | ((u64)v << 32)) : v);
        return;
    }
    if (a < 0x10002000u) { // timers
        int n = (a >> 11) & 3;
        switch (a & 0x7f0) {
            case 0x000:
                timerRestart(n, v);
                ee(a) = v & 0xffff;
                return;
            case 0x010: { // MODE: flags write-1-clear; enabling the count restarts it from COUNT
                u32 old = ee(a);
                u32 flags = (old & 0xc00) & ~(v & 0xc00);
                if ((v & 0x80) && !(old & 0x80))
                    timerRestart(n, (u32)timerTicks(n));
                ee(a) = (v & 0x3ff) | flags;
                if (n < 2) {
                    static int logged = 0;
                    if (logged++ < 8)
                        rt_log("[hw] T%d_MODE = %03x\n", n, v);
                }
                return;
            }
        }
        ee(a) = v;
        return;
    }
    for (int ch = 0; ch < 10; ch++) {
        if (a == CHCR[ch]) {
            ee(a) = v;
            if (v & 0x100)
                dmaKick(ch, v);
            return;
        }
    }
    switch (a) {
        case 0x1000e010: { // D_STAT: low bits write-1-clear, high bits toggle
            u32 s = ee(a);
            s &= ~(v & 0xffff);
            s ^= (v & 0xffff0000u);
            ee(a) = s;
            return;
        }
        case 0x1000f000:
            ee(a) &= ~v;
            return; // INTC_STAT write-1-clear
        case 0x1000f010:
            ee(a) ^= v;
            return; // INTC_MASK toggles
        case 0x10003c10:
        case 0x10003810:
            return; // VIF FBRST
        case 0x10002000:
        case 0x10002010:
        case 0x10007010:
        case 0x10007014:
        case 0x10007018:
        case 0x1000701c:
            ipu_write(a, v);
            return;
        case 0x10003000:
            ee(a) = v & ~1u;
            return; // GIF_CTRL reset bit self-clears
    }
    ee(a) = v;
}

u64 hw_read64(u32 a) {
    if (a >= 0x12000000u) {
        u32 r = (a - 0x12000000u) / 8;
        if (a == 0x12001000u) { // CSR: polling for VSINT drives VBLANK
            // ATV Offroad Fury 2 also polls it for FINISH after sending a packet: when the GS still has work queued, let it run
            // (that sets FINISH) rather than waiting a whole frame. With FINISH already up there is nothing to wait for:
            // sleeping here cost a VBLANK in every frame whose drawing was done before the game asked.
            extern bool gs_drain();
            static const bool oldWait = getenv("ATV_OLDWAIT") != nullptr; // development: the old behaviour
            if (!(g_gsPriv[r] & 8) && !gs_drain()) {
                if ((__atomic_load_n(&g_gsPriv[r], __ATOMIC_ACQUIRE) & 2) && !oldWait)
                    hw_poll_vblank();
                else
                    hw_wait_vblank();
            }
            return g_gsPriv[r];
        }
        return g_gsPriv[r];
    }
    return (u64)hw_read32(a) | ((u64)hw_read32(a + 4) << 32);
}

void hw_write64(u32 a, u64 v) {
    if (a >= 0x12000000u) {
        u32 r = (a - 0x12000000u) / 8;
        if (a == 0x12001000u) { // CSR: write-1-clear for interrupt bits, RESET bit (0x200) ignored
            __atomic_fetch_and(&g_gsPriv[r], ~(v & 0x1f), __ATOMIC_SEQ_CST);
            return;
        }
        static int logged = 0;
        if (logged++ < 40)
            rt_log("[gs] priv %08x = %016llx\n", a, (unsigned long long)v);
        if (a == 0x12000070u)
            g_flips++, g_flipGap[std::clamp(g_vblankCount - g_lastFlip, 0, 5)]++, g_lastFlip = g_vblankCount;
        g_gsPriv[r] = v;
        return;
    }
    hw_write32(a, (u32)v);
    hw_write32(a + 4, (u32)(v >> 32));
}

u32 g_spinCount;
void rt_spin_slow() {
    hw_poll_vblank();
}

// VU0 micro mode (VCALLMS, VIF0 MSCAL): not yet (needs the VU core on VU0 memory)
void vu0_exec(u32 pc) {
    static int n = 0;
    if (n++ < 5)
        rt_log("[vu0] micro program at %x (micro mode not implemented yet; skipped)\n", pc);
}
void rt_vu0_callms(R5900 *c, u32 addr) {
    static int n = 0;
    if (n++ < 5)
        rt_log("[vu0] VCALLMS %x from %s\n", addr, rt_funcname(c->pc).c_str());
    vu0_exec(addr);
}
