// VU1 execution: recompiled microcode (gen_vu1/, made by tools/vu1gen from the game's ELF) with an interpreter fallback.
// Semantics live in vu1_core.h. ATV loads its microcode in pieces at different micro addresses and swaps them; each piece is
// compiled at its own addresses and is used while its bytes are intact in micro memory (checked after every MPG change).
// ATV_VU1=interp forces the interpreter.
#include "vu1_core.h"
#include <map>
#include <cstdlib>

u32 g_vu1Pc, g_vu1Top, g_vu1Itop;
bool g_vu1MicroDirty = true; // set by MPG when micro memory changes
VU1State g_vu1;

static inline u32 mword(u32 a) {
    u32 w;
    memcpy(&w, g_vu1Micro + (a & 0x3fff), 4);
    return w;
}

void vu1_xgkick(u32 addr) {
    static u128 buf[0x400 * 4];
    u32 a = addr & 0x3ff, n = 0;
    bool eop = false;
    while (!eop && n < 0x400) {
        u64 t;
        memcpy(&t, g_vu1Data + ((a + n) & 0x3ff) * 16, 8);
        u32 nloop = t & 0x7fff, flg = (t >> 58) & 3, nreg = (t >> 60) & 15;
        if (!nreg)
            nreg = 16;
        n += 1 + (flg == 0 ? nloop * nreg : flg == 1 ? (nloop * nreg + 1) / 2 : nloop);
        eop = (t >> 15) & 1;
    }
    if (n > 0x400)
        n = 0x400;
    if (a + n <= 0x400) {
        gif_path(1, (const u128 *)(g_vu1Data + a * 16), n);
        return;
    }
    for (u32 k = 0; k < n; k++)
        memcpy(&buf[k], g_vu1Data + ((a + k) & 0x3ff) * 16, 16);
    gif_path(1, buf, n);
}

static std::map<u32, std::pair<u64, u64>> g_prof; // start pc -> calls, cycles
static u64 g_calls, g_cycles, g_interpPairs, g_compiledCalls;
static u8 g_owner[2048]; // micro pair -> 1 + index of the intact piece holding it, 0 = none
static __attribute__((noinline)) bool interpPair(u32 lo, u32 up, u32 pc) {
    return vuPair(g_vu1, lo, up, pc, true, true);
}

static void selectPrograms() {
    g_vu1MicroDirty = false;
    memset(g_owner, 0, sizeof g_owner);
    static const bool off = [] {
        const char *e = getenv("ATV_VU1");
        return e && !strcmp(e, "interp");
    }();
    if (off)
        return;
    for (int k = 0; k < g_vu1ProgCount; k++) {
        const Vu1Prog &p = g_vu1Progs[k];
        if (p.addr + p.size <= 0x4000 && !memcmp(g_vu1Micro + p.addr, p.image, p.size))
            for (u32 i = p.addr / 8; i < (p.addr + p.size) / 8; i++)
                g_owner[i] = (u8)(k + 1);
    }
}
static inline const Vu1Prog *progAt(u32 pc) { // a compiled piece that can be entered at pc
    u8 o = g_owner[(pc >> 3) & 2047];
    if (!o)
        return nullptr;
    const Vu1Prog *p = &g_vu1Progs[o - 1];
    return p->label[(pc >> 3) & 2047] ? p : nullptr;
}

void vu1_exec(u32 startPc) {
    static bool init = false;
    if (!init) {
        init = true;
        g_vu1.vf[0] = _mm_set_ps(1.0f, 0, 0, 0);
        g_vu1.R = 0x3f800000;
    }
    PerfScope perf{1};
    VU1State &V = g_vu1;
    const u32 csr = _mm_getcsr();
    // flush-to-zero, denormals-are-zero, and round toward zero as the VU does (the PS2 truncates): multi-pass geometry such
    // as the track decals is drawn again at the same depth with ZTST GEQUAL, and round-to-nearest leaves it 1 short in places
    // (the decal breaks into streaks). ATV_VU1ROUND=near keeps the PC's rounding, for comparison.
    static const u32 round = getenv("ATV_VU1ROUND") && !strcmp(getenv("ATV_VU1ROUND"), "near") ? 0 : 0x6000;
    _mm_setcsr((csr & ~0x6000u) | 0x8040 | round);
    if (g_vu1MicroDirty)
        selectPrograms();
    V.cycle = 64;
    V.viOldReg = 0;
    memset(V.rdy, 0, sizeof V.rdy);
    g_calls++;

    u32 pc = startPc & 0x3ff8;
    for (bool done = false; !done;) {
        if (const Vu1Prog *p = progAt(pc)) {
            g_compiledCalls++;
            int r = p->run(pc);
            if (r < 0) {
                g_vu1Pc = (u32)~r;
                break;
            }
            pc = (u32)r & 0x3ff8;
            const Vu1Prog *q = progAt(pc);
            if (q && q != p)
                continue; // into another piece
            if (!q) {
                static std::map<u32, int> seen; // add these to vu1/entries.txt and run make vu1
                if (seen.size() < 64 && !seen[pc]++)
                    rt_log("[vu1] %s: no entry at %04x (from %04x)\n", p->name, pc, startPc);
            }
        }
        bool ending = false, branch = false;
        u32 target = 0;
        // ATV_VU1TRACE=startpc (hex, with ATV_VU1=interp): logs the branches of the first runs entered there
        static const u32 traceAt = getenv("ATV_VU1TRACE") ? (u32)strtoul(getenv("ATV_VU1TRACE"), nullptr, 16) : ~0u;
        static int traced = 0;
        const bool trace = startPc == traceAt && traced < 6;
        if (trace) {
            traced++;
            rt_log("[vu1t] run from %04x, top %03x itop %03x, code at 0580: %08x %08x\n", startPc, g_vu1Top, g_vu1Itop,
                   mword(0x580), mword(0x584));
            for (int q = 0; q < 0x70; q++) {
                const u32 *m = (const u32 *)(g_vu1Data + q * 16);
                rt_log("[vu1t]   %02x: %08x %08x %08x %08x  %g %g %g %g\n", q, m[0], m[1], m[2], m[3],
                       (double)((float *)m)[0], (double)((float *)m)[1], (double)((float *)m)[2],
                       (double)((float *)m)[3]);
            }
        }
        for (u64 guard = 0;; guard++) { // at least one pair, until the program ends or reaches compiled code
            u32 lo = mword(pc), up = mword(pc + 4);
            bool taken = interpPair(lo, up, pc);
            if (trace && (taken || (up & 0x40000000u)) && guard < 4000)
                rt_log("[vu1t] %04x %s %04x cyc %u vi1 %04x vi5 %04x vi6 %04x vi7 %04x vi8 %04x vi10 %04x vi11 %04x "
                       "clip %06x\n",
                       pc, taken ? "->" : "end", V.target, V.cycle - 64, V.vi[1], V.vi[5], V.vi[6], V.vi[7], V.vi[8],
                       V.vi[10], V.vi[11], V.clip);
            g_interpPairs++;
            u32 next = (pc + 8) & 0x3fff;
            if (ending) {
                g_vu1Pc = next;
                done = true;
                break;
            }
            if (up & 0x40000000u)
                ending = true;
            pc = branch ? target : next;
            branch = taken;
            if (taken)
                target = V.target;
            if (!branch && !ending && progAt(pc))
                break;
            if (guard > 4000000) {
                static int warn = 0;
                if (warn++ < 5) {
                    rt_log("[vu1] program at %04x did not end (pc %04x)\n", startPc, pc);
                    for (int k = 0; k < g_vu1ProgCount; k++) // which piece, and its input
                        if (!memcmp(g_vu1Micro + g_vu1Progs[k].addr, g_vu1Progs[k].image, g_vu1Progs[k].size))
                            rt_log("[vu1]   %s at %04x is loaded\n", g_vu1Progs[k].name, g_vu1Progs[k].addr);
                    for (int q = 0; warn == 1 && q < 40; q++) {
                        const u32 *m = (const u32 *)(g_vu1Data + ((q < 8 ? 40 + q : g_vu1Top + q - 8) & 0x3ff) * 16);
                        rt_log("[vu1]   %03x: %08x %08x %08x %08x\n", q < 8 ? 40 + q : g_vu1Top + q - 8, m[0], m[1],
                               m[2], m[3]);
                    }
                    rt_log("[vu1]   vi: %04x %04x %04x %04x %04x %04x %04x %04x %04x %04x %04x %04x %04x %04x %04x\n",
                           V.vi[1], V.vi[2], V.vi[3], V.vi[4], V.vi[5], V.vi[6], V.vi[7], V.vi[8], V.vi[9], V.vi[10],
                           V.vi[11], V.vi[12], V.vi[13], V.vi[14], V.vi[15]);
                }
                g_vu1Pc = pc;
                done = true;
                break;
            }
        }
    }
    g_cycles += V.cycle - 64;
    auto &e = g_prof[startPc];
    e.first++;
    e.second += V.cycle - 64;
    V.cycle += 64;
    vuDrain(V);
    vuReadQ(V);
    vuReadP(V);
    _mm_setcsr(csr);
}

void vu1_stats(u64 &calls, u64 &pairs, u64 &unk) {
    calls = g_calls;
    pairs = g_cycles;
    unk = g_vu1.unk;
    rt_log("[vu1] compiled runs %llu, interpreted pairs %llu\n", (unsigned long long)g_compiledCalls,
           (unsigned long long)g_interpPairs);
    for (auto &kv : g_prof)
        rt_log("[vu1]   entry %04x: %llu calls, avg %llu cycles\n", kv.first, (unsigned long long)kv.second.first,
               (unsigned long long)(kv.second.second / std::max<u64>(1, kv.second.first)));
    g_compiledCalls = g_interpPairs = 0;
}
