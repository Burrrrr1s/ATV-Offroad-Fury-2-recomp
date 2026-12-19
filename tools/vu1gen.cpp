// VU1 microcode -> C++ translator (from the Roadkill port, changed for ATV Offroad Fury).
// usage: vu1gen <outdir> <entries.txt> <game ELF> <first address> <end address>
// The programs are taken from the ELF: the game uploads each one with a chain of VIF "MPG" commands at consecutive micro
// addresses, stored in its microcode block (ATV: 0x2c1740-0x2cb800, after the two VU0 programs). Each chain is a "piece", loaded at its own micro address
// (ATV swaps pieces in and out); each becomes one function, compiled at its absolute addresses. At run time a piece is used
// while its bytes are intact in micro memory (runtime/vu1.cpp). See runtime/vu1_core.h (Vu1Prog).
#include "../runtime/vu1_core.h"
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

struct Pair {
    u32 lo, up;
};
static std::vector<u8> readAll(const char *p) {
    FILE *f = fopen(p, "rb");
    if (!f) {
        fprintf(stderr, "cannot read %s\n", p);
        exit(1);
    }
    std::vector<u8> v;
    u8 b[4096];
    size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0)
        v.insert(v.end(), b, b + n);
    fclose(f);
    return v;
}
// VF registers an instruction pair may write (superset)
static std::set<int> writes(const Pair &p) {
    std::set<int> s;
    int fn = p.up & 63, op2 = ((p.up >> 4) & 0x7c) | (p.up & 3);
    if (!(fn >= 0x3c && op2 == 0x2f)) {
        s.insert((p.up >> 6) & 31);
        s.insert((p.up >> 16) & 31);
    }
    if (!(p.up & 0x80000000u)) {
        u32 op = p.lo >> 25;
        if (op == 0 || (op == 0x40 && (p.lo & 63) >= 0x3c))
            s.insert((p.lo >> 16) & 31);
    }
    s.erase(0);
    return s;
}
static std::set<int> reads(const Pair &p) {
    std::set<int> s;
    VuSrc a = vuUpperSrc(p.up), b = {{0, 0}, {0, 0}};
    if (!(p.up & 0x80000000u))
        b = vuLowerSrc(p.lo);
    for (int k = 0; k < 2; k++) {
        if (a.m[k])
            s.insert(a.r[k]);
        if (b.m[k])
            s.insert(b.r[k]);
    }
    s.erase(0);
    return s;
}

struct Piece {
    u32 addr;
    std::vector<u8> bytes;
};
// Every piece in [va0, va1) of the ELF's first loadable segment: a chain of VIF codes made of MPG (0x4a) commands to
// consecutive micro addresses, with NOPs (0x00) between them.
static std::vector<Piece> piecesInElf(const std::vector<u8> &elf, u32 va0, u32 va1) {
    std::vector<Piece> out;
    auto w32 = [&](size_t p) {
        u32 v;
        memcpy(&v, &elf[p], 4);
        return v;
    };
    u32 ph = w32(0x1c), off = w32(ph + 4), va = w32(ph + 8);
    size_t p0 = va0 - va + off, p1 = std::min<size_t>(va1 - va + off, elf.size());
    for (size_t p = p0; p + 8 <= p1; p += 4) {
        u32 v = w32(p);
        if (((v >> 24) & 0x7f) != 0x4a)
            continue;
        Piece pc{(v & 0xffff) * 8, {}};
        u32 next = pc.addr;
        size_t q = p;
        while (q + 4 <= p1) {
            u32 c = w32(q), cmd = (c >> 24) & 0x7f;
            if (cmd == 0x00) {
                q += 4;
                continue;
            }
            if (cmd != 0x4a)
                break;
            u32 num = (c >> 16) & 0xff, addr = (c & 0xffff) * 8;
            if (!num)
                num = 256;
            if (addr != next || q + 4 + num * 8 > p1 || addr + num * 8 > 16384)
                break;
            pc.bytes.insert(pc.bytes.end(), elf.begin() + q + 4, elf.begin() + q + 4 + num * 8);
            next = addr + num * 8;
            q += 4 + num * 8;
        }
        if (pc.bytes.size() >= 64) {
            bool dup = false;
            for (auto &o : out)
                dup |= o.addr == pc.addr && o.bytes == pc.bytes;
            if (!dup)
                out.push_back(pc);
            p = q - 4;
        }
    }
    return out;
}

int main(int argc, char **argv) {
    if (argc < 6)
        return 1;
    std::vector<Piece> pieces =
        piecesInElf(readAll(argv[3]), strtoul(argv[4], nullptr, 16), strtoul(argv[5], nullptr, 16));
    printf("%s: %zu VU1 microcode pieces\n", argv[3], pieces.size());
    std::string out = argv[1];
    std::vector<u32> seeds;
    if (FILE *f = fopen(argv[2], "r")) {
        u32 x;
        while (fscanf(f, "%x", &x) == 1)
            seeds.push_back(x);
        fclose(f);
    }
    int nprog = (int)pieces.size();
    for (int n = 0; n < nprog; n++) {
        const Piece &pc = pieces[n];
        std::vector<u8> img(pc.addr + pc.bytes.size()); // the piece at its micro address; nothing before it is emitted
        memcpy(&img[pc.addr], pc.bytes.data(), pc.bytes.size());
        const u32 first = pc.addr / 8;
        u32 np = (u32)img.size() / 8;
        std::vector<Pair> c(np);
        memcpy(c.data(), img.data(), np * 8);
        std::set<u32> lab; // pair indices
        bool needMac = false;
        for (u32 e : seeds)
            if (e / 8 < np)
                lab.insert(e / 8);
        for (u32 k = 0; k < np; k++) {
            u32 op = c[k].lo >> 25;
            if (!(c[k].up & 0x80000000u) && op >= 0x14 && op <= 0x1b)
                needMac = true;
            if (c[k].up & 0x40000000u)
                lab.insert(k + 2);
            if (vuIsBranch(c[k].lo, c[k].up)) {
                if (op != 0x24 && op != 0x25)
                    lab.insert(((k * 8 + 8 + vuImm11(c[k].lo) * 8) & 0x3fff) / 8);
                if (op == 0x21 || op == 0x25)
                    lab.insert(k + 2);
            }
        }
        for (u32 k = 0; k < np; k++)
            if (vuIsBranch(c[k].lo, c[k].up) && lab.count(k + 1))
                lab.insert(k + 2);
        for (auto it = lab.begin(); it != lab.end();)
            if (*it >= np || *it < first)
                it = lab.erase(it);
            else
                ++it;

        char fn[512];
        snprintf(fn, sizeof fn, "%s/prog_%d.cpp", out.c_str(), n);
        FILE *o = fopen(fn, "w");
        if (!o)
            return 1;
        fprintf(o, "// Generated by tools/vu1gen.cpp - do not edit.\n#include \"../runtime/vu1_core.h\"\n");
        fprintf(o, "extern const u8 vu1_image_%d[%u] = {", n, (u32)pc.bytes.size());
        for (size_t k = 0; k < pc.bytes.size(); k++)
            fprintf(o, "%s%u,", k % 32 ? "" : "\n", pc.bytes[k]);
        fprintf(o, "\n};\nextern const u8 vu1_label_%d[2048] = {", n);
        for (u32 k = 0; k < 2048; k++)
            fprintf(o, "%s%d,", k % 64 ? "" : "\n", lab.count(k) ? 1 : 0);
        fprintf(o, "\n};\n#define P(pc, lo, up, chk) vuPair(V, lo, up, pc, chk, %s)\n", needMac ? "true" : "false");
        fprintf(o, "int vu1_run_%d(u32 pc) {\n    VU1State &V = g_vu1;\ndispatch:\n    switch (pc) {\n", n);
        for (u32 l : lab)
            fprintf(o, "    case 0x%04x: goto L_%04x;\n", l * 8, l * 8);
        fprintf(o, "    default: return (int)pc;\n    }\n");

        std::vector<u32> hist;
        bool dead = true; // pairs executed since the last label
        auto emitPair = [&](u32 k, const char *pre, const char *post) {
            bool chk = false;
            auto r = reads(c[k]);
            if (hist.size() < 3)
                chk = !r.empty();
            else
                for (size_t h = hist.size() - 3; h < hist.size(); h++)
                    for (int w : writes(c[hist[h]]))
                        if (r.count(w))
                            chk = true;
            fprintf(o, "%sP(0x%04x, 0x%08xu, 0x%08xu, %s)%s", pre, k * 8, c[k].lo, c[k].up, chk ? "true" : "false",
                    post);
            hist.push_back(k);
        };
        auto gotoLabel = [&](u32 l) {
            if (lab.count(l))
                fprintf(o, "goto L_%04x;", l * 8);
            else
                fprintf(o, "return 0x%04x;", (l * 8) & 0x3fff);
        };
        for (u32 k = 0; k < np; k++) {
            if (lab.count(k)) {
                fprintf(o, "L_%04x:\n", k * 8);
                hist.clear();
                dead = false;
            }
            if (dead)
                continue;
            bool br = vuIsBranch(c[k].lo, c[k].up), e = c[k].up & 0x40000000u;
            if (k + 1 >= np && (br || e)) {
                fprintf(o, "    return 0x%04x;\n", k * 8);
                dead = true;
                continue;
            }
            if (e) {
                emitPair(k, "    ", ";\n");
                emitPair(k + 1, "    ", ";\n");
                fprintf(o, "    return ~0x%04x;\n", ((k + 2) * 8) & 0x3fff);
                dead = true;
                continue;
            }
            if (!br) {
                emitPair(k, "    ", ";\n");
                continue;
            }
            const Pair &d = c[k + 1];
            if (vuIsBranch(d.lo, d.up) || (d.up & 0x40000000u)) {
                fprintf(o, "    return 0x%04x;\n", k * 8);
                dead = true;
                continue;
            }
            u32 op = c[k].lo >> 25, tgt = ((k * 8 + 8 + vuImm11(c[k].lo) * 8) & 0x3fff) / 8;
            if (op == 0x24 || op == 0x25) {
                emitPair(k, "    ", ";");
                emitPair(k + 1, " pc = V.target; ", "; goto dispatch;\n");
                dead = true;
                k++;
            } else if (op == 0x20 || op == 0x21) {
                emitPair(k, "    ", ";");
                emitPair(k + 1, " ", "; ");
                gotoLabel(tgt);
                fprintf(o, "\n");
                dead = true;
                k++;
            } else {
                emitPair(k, "    { bool t = ", "; ");
                emitPair(k + 1, "", "; if (t) ");
                gotoLabel(tgt);
                fprintf(o, " }\n");
                if (lab.count(k + 1)) {
                    fprintf(o, "    ");
                    gotoLabel(k + 2);
                    fprintf(o, "\n");
                    dead = true;
                } else {
                    k++;
                    continue;
                }
                k++;
            }
            // k is now the delay slot; emit it again if something jumps straight to it
            if (lab.count(k)) {
                fprintf(o, "L_%04x:\n", k * 8);
                hist.clear();
                dead = false;
                emitPair(k, "    ", ";\n");
            }
        }
        if (!dead)
            fprintf(o, "    return 0x%04x;\n", (np * 8) & 0x3fff);
        fprintf(o, "}\n");
        fclose(o);
        printf("prog %d: %04x-%04x, %zu labels, mac flags %s\n", n, pc.addr, (u32)(pc.addr + pc.bytes.size()),
               lab.size(), needMac ? "used" : "unused");
    }
    FILE *o = fopen((out + "/table.cpp").c_str(), "w");
    if (!o)
        return 1;
    fprintf(o, "// Generated by tools/vu1gen.cpp - do not edit.\n#include \"../runtime/vu1_core.h\"\n");
    for (int n = 0; n < nprog; n++)
        fprintf(o, "extern const u8 vu1_image_%d[], vu1_label_%d[]; int vu1_run_%d(u32);\n", n, n, n);
    fprintf(o, "extern const Vu1Prog g_vu1Progs[] = {\n");
    for (int n = 0; n < nprog; n++)
        fprintf(o, "    {\"prog_%d\", vu1_image_%d, %u, vu1_label_%d, vu1_run_%d, 0x%04x},\n", n, n,
                (u32)pieces[n].bytes.size(), n, n, pieces[n].addr);
    fprintf(o, "};\nextern const int g_vu1ProgCount = %d;\n", nprog);
    fclose(o);
    return 0;
}
// the generator never executes microcode, but the shared header references these
u8 *g_vu1Data, *g_vu1Micro;
u32 g_vu1Top, g_vu1Itop;
VU1State g_vu1;
u64 g_perf[4];
void vu1_xgkick(u32) {}
