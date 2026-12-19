// ATV Offroad Fury 2 PC runtime entry: load the program into guest RAM and run the recompiled entry point.
// Usage: atv2.exe [--iso <ATV Offroad Fury 2 (USA) disc image>] [--elf <SCUS_972.11>] [--host <dir>]
//   Without --iso: iso= in atv.cfg, else a file dialog asks for the image (and atv.cfg keeps it).
//   The program is read from the disc image unless --elf is given. ATV_SECONDS=n: exit after n seconds (test runs).
#include <map>
#include <algorithm>
#include "rt.h"
#include "gfx.h"
#include <vector>
#include <cstdlib>
#include <thread>
#include <chrono>
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

extern const u32 g_elf_entry;
static const char *const PROGRAM = "SCUS_972.11";

static std::vector<u8> readFile(const std::string &p) {
    FILE *f = fopen(p.c_str(), "rb");
    if (!f)
        return {};
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<u8> v(n);
    size_t r = fread(v.data(), 1, n, f);
    fclose(f);
    v.resize(r);
    return v;
}
static std::vector<u8> readDiscFile(const char *name) {
    u32 lsn, size;
    std::vector<u8> v;
    if (!iso_find(name, lsn, size))
        return v;
    v.resize((size + 2047) / 2048 * 2048);
    if (iso_read(lsn, (u32)(v.size() / 2048), v.data()))
        v.resize(size);
    else
        v.clear();
    return v;
}

int main(int argc, char **argv) {
    std::string elf, iso;
    g_hostDir = "host";
    if (!getenv("ATV_TEST")) { // the played exe keeps atv.cfg, atv.log and host\ (memory card) beside itself
        char exe[MAX_PATH];
        DWORD n = GetModuleFileNameA(nullptr, exe, MAX_PATH);
        if (n && n < MAX_PATH) {
            std::string d(exe, n);
            d = d.substr(0, d.find_last_of("\\/"));
            SetCurrentDirectoryA(d.c_str());
        }
    }
    for (int k = 1; k + 1 < argc; k += 2) {
        std::string a = argv[k];
        if (a == "--elf")
            elf = argv[k + 1];
        else if (a == "--iso")
            iso = argv[k + 1];
        else if (a == "--host")
            g_hostDir = argv[k + 1];
    }
    g_log = fopen("atv.log", "w");
    std::string window_iso_path();
    void window_forget_iso();
    if (iso.empty()) { // atv.cfg, or ask
        iso = window_iso_path();
        if (!iso.empty() && !iso_open(iso)) {
            window_forget_iso();
            iso = window_iso_path();
        }
    }
    if (iso.empty() || !iso_open(iso)) {
        rt_log("[load] cannot open the disc image (--iso): %s\n", iso.c_str());
        return 1;
    }
    rt_log("[load] disc image %s\n", iso.c_str());
    void g1_find(const std::string &gameTwo);
    g1_find(iso); // ATV Offroad Fury's disc image
    g_ram = (u8 *)calloc(RAM_SIZE, 1);
    g_spr = (u8 *)calloc(0x4000, 1);
    hw_init();
    gs_init(); // GS thread and the window

    std::vector<u8> e = elf.empty() ? readDiscFile(PROGRAM) : readFile(elf);
    if (e.size() < 0x34) {
        rt_log("[load] cannot read the program %s\n", elf.empty() ? PROGRAM : elf.c_str());
        return 1;
    }
    u32 phoff;
    u16 phnum;
    memcpy(&phoff, &e[0x1c], 4);
    memcpy(&phnum, &e[0x2c], 2);
    for (int k = 0; k < phnum; k++) {
        u32 b = phoff + k * 32, type, off, vaddr, filesz, memsz;
        memcpy(&type, &e[b], 4);
        memcpy(&off, &e[b + 4], 4);
        memcpy(&vaddr, &e[b + 8], 4);
        memcpy(&filesz, &e[b + 16], 4);
        memcpy(&memsz, &e[b + 20], 4);
        if (type != 1 || vaddr + memsz > RAM_SIZE)
            continue;
        memcpy(g_ram + vaddr, &e[off], filesz);
        rt_log("[load] segment %08x filesz=%x memsz=%x\n", vaddr, filesz, memsz);
    }

    void g1_init();
    g1_init(); // ATV Offroad Fury's content, if that disc is there
    void menus_texts();
    menus_texts(); // no i.LINK in the port

    R5900 *c = &g_ctx;
    memset(c, 0, sizeof *c);
    c->vf[0].f[3] = 1.0f;
    c->cop0[12] = 0x70030c13;
    c->cop0[15] = 0x2e20;
    c->fcr31 = 0x01000001;
    std::thread([] { // watchdog: report where the guest is
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(5));
            rt_log("[watchdog] in %s  ra=%s  sp=%08x\n", rt_funcname(g_ctx.pc).c_str(),
                   rt_funcname(g_ctx.r[31].w[0]).c_str(), g_ctx.r[29].w[0]);
            if (getenv("ATV_STACKSCAN")) { // words on the stack that follow a jal/jalr: a rough call chain
                u32 sp = g_ctx.r[29].w[0] & 0x01fffffcu;
                std::string chain;
                int n = 0;
                for (u32 a = sp; a < sp + 0x2000 && a < 0x02000000u && n < 14; a += 4) {
                    u32 w;
                    memcpy(&w, g_ram + a, 4);
                    if (w < 0x00100008u || w >= 0x00460000u || (w & 3))
                        continue;
                    u32 call;
                    memcpy(&call, g_ram + w - 8, 4);
                    if ((call >> 26) != 3 && (call & 0xfc00003fu) != 9)
                        continue;
                    chain += "\n    " + rt_funcname(w);
                    n++;
                }
                rt_log("[watchdog] stack:%s\n", chain.c_str());
            }
        }
    })
        .detach();
    if (getenv("ATV_PROF")) { // development: sample the guest's current function every ms, top 15 every 10 s
        HANDLE ee = nullptr;
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &ee, 0, FALSE,
                        DUPLICATE_SAME_ACCESS);
        std::thread([ee] { // native: where the EE thread really is (resolve with addr2line -e atv2.exe)
            std::map<u64, int> hits;
            auto last = std::chrono::steady_clock::now();
            u64 base = (u64)GetModuleHandleA(nullptr);
            for (;;) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                if (SuspendThread(ee) == (DWORD)-1)
                    continue;
                CONTEXT cx = {};
                cx.ContextFlags = CONTEXT_CONTROL;
                if (GetThreadContext(ee, &cx))
                    hits[cx.Rip - base + 0x140000000ull]++;
                ResumeThread(ee);
                if (std::chrono::steady_clock::now() - last > std::chrono::seconds(10)) {
                    last = std::chrono::steady_clock::now();
                    std::vector<std::pair<int, u64>> v;
                    int total = 0;
                    for (auto &k : hits)
                        v.push_back({k.second, k.first}), total += k.second;
                    std::sort(v.rbegin(), v.rend());
                    std::string s;
                    for (size_t i = 0; i < v.size() && i < 25; i++) {
                        char b[48];
                        snprintf(b, sizeof b, " %llx:%.1f", (unsigned long long)v[i].second,
                                 100.0 * v[i].first / total);
                        s += b;
                    }
                    rt_log("[nprof]%s\n", s.c_str());
                    hits.clear();
                }
            }
        })
            .detach();
        std::thread([] {
            std::map<u32, int> hits;
            auto last = std::chrono::steady_clock::now();
            for (;;) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                hits[g_ctx.pc]++;
                if (std::chrono::steady_clock::now() - last > std::chrono::seconds(10)) {
                    last = std::chrono::steady_clock::now();
                    std::vector<std::pair<int, u32>> v;
                    int total = 0;
                    for (auto &k : hits)
                        v.push_back({k.second, k.first}), total += k.second;
                    std::sort(v.rbegin(), v.rend());
                    for (size_t i = 0; i < v.size() && i < 15; i++)
                        rt_log("[prof] %5.1f%% %s\n", 100.0 * v[i].first / total, rt_funcname(v[i].second).c_str());
                    hits.clear();
                }
            }
        }).detach();
    }
    if (const char *s = getenv("ATV_SECONDS")) { // test runs: stop after n seconds
        int n = atoi(s);
        std::thread([n] {
            std::this_thread::sleep_for(std::chrono::seconds(n));
            rt_log("[run] ATV_SECONDS=%d reached: exit\n", n);
            if (g_log)
                fflush(g_log);
            _Exit(0);
        }).detach();
    }
    rt_log("[run] entry %08x\n", g_elf_entry);
    rt_call_indirect(c, g_elf_entry, 0);
    rt_log("[run] entry point returned (v0=%d)\n", c->r[2].sw[0]);
    if (g_log)
        fclose(g_log);
    return 0;
}
