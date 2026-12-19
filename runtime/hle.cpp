// High-level replacements for Sony library entry points (bring-up set): CD and file I/O over the disc image, SIF/IOP (module
// loads and RPC are stubs), pads in pad.cpp, memory card in memcard.cpp, MPEG in mpeg.cpp.
// HLE(name) names the guest function by its symbol; tools/hlegen.ps1 turns the names into addresses (hle_names.h) and
// writes overrides.txt, so the recompiler leaves those functions to this file.
#include "rt.h"
#include "hle_names.h"
#include <map>
#include <ctime>
#include <vector>
#include <algorithm>

#define HLE(name) void H_##name(R5900 *c)
#define A(n) arg(c, n)
template <class... T> static void logN(int &n, int max, const char *f, T... a) {
    if (n++ < max)
        rt_log(f, a...);
}
static void toGuest(u32 dst, const u8 *src, u32 n) {
    if (dst < RAM_SIZE && dst + n <= RAM_SIZE)
        memcpy(g_ram + dst, src, n);
    else
        for (u32 k = 0; k < n; k++)
            wr8(dst + k, src[k]);
}
static void bcdClock(u32 p) {
    time_t t = time(nullptr);
    tm lt = *localtime(&t);
    auto bcd = [](int v) {
        return (u8)(((v / 10) << 4) | (v % 10));
    };
    wr8(p + 0, 0);
    wr8(p + 1, bcd(lt.tm_sec));
    wr8(p + 2, bcd(lt.tm_min));
    wr8(p + 3, bcd(lt.tm_hour));
    wr8(p + 4, 0);
    wr8(p + 5, bcd(lt.tm_mday));
    wr8(p + 6, bcd(lt.tm_mon + 1));
    wr8(p + 7, bcd(lt.tm_year % 100));
}

// =============================================================== libcdvd (reads complete at once)
static u32 g_cdLastSectors;
HLE(sceCdInit) {
    rt_log("[cd] sceCdInit(%d)\n", A(0));
    ret(c, 1);
}
HLE(sceCdMmode) {
    ret(c, 1);
}
HLE(sceCdDiskReady) { // SCECdComplete
    ret(c, 2);
}
HLE(sceCdNcmdDiskReady) {
    ret(c, 2);
}
HLE(sceCdSync) { // 0: complete
    ret(c, 0);
}
HLE(sceCdSyncS) {
    ret(c, 0);
}
HLE(sceCdGetDiskType) { // SCECdPS2DVD
    ret(c, 0x14);
}
HLE(sceCdGetError) {
    ret(c, 0);
}
HLE(sceCdStatus) { // paused
    ret(c, 0x0a);
}
HLE(sceCdBreak) {
    ret(c, 1);
}
HLE(sceCdStandby) {
    ret(c, 1);
}
HLE(sceCdStop) {
    ret(c, 1);
}
HLE(sceCdPause) {
    ret(c, 1);
}
HLE(sceCdSeek) {
    ret(c, 1);
}
HLE(sceCdCallback) { // returns the old callback; reads complete at once, so the callback is never needed
    ret(c, 0);
}
HLE(sceCdReadClock) {
    bcdClock(A(0));
    ret(c, 1);
}
HLE(sceCdGetReadPos) { // sectors transferred by the last read
    ret(c, g_cdLastSectors);
}
HLE(sceCdSearchFile) { // (sceCdlFILE *fp, const char *name)
    std::string n = guest_str(A(1));
    u32 lsn, size;
    bool ok = iso_find(n, lsn, size);
    rt_log("[cd] SearchFile(\"%s\") -> %s lsn=%u size=%u\n", n.c_str(), ok ? "ok" : "NOT FOUND", ok ? lsn : 0,
           ok ? size : 0);
    if (ok) {
        wr32(A(0), lsn);
        wr32(A(0) + 4, size);
    }
    ret(c, ok ? 1 : 0);
}
HLE(sceCdRead) { // (lsn, sectors, buf, mode)
    static int n = 0;
    static u8 buf[2048 * 64];
    u32 lsn = A(0), cnt = A(1), dst = A(2);
    static const int most = getenv("ATV_CDLOG") ? 1 << 30 : 20;
    logN(n, most, "[cd] Read lsn=%u n=%u -> %08x\n", lsn, cnt, dst);
    for (u32 done = 0; done < cnt;) {
        u32 k = std::min<u32>(cnt - done, 64);
        if (!iso_read(lsn + done, k, buf))
            rt_fatal(c, "ISO read failed lsn=%u", lsn + done);
        toGuest(dst + done * 2048, buf, k * 2048);
        done += k;
    }
    g_cdLastSectors = cnt;
    ret(c, 1);
}
// streaming (movies)
static u32 g_stPos;
HLE(sceCdStInit) {
    ret(c, 1);
}
HLE(sceCdStStart) {
    g_stPos = A(0);
    rt_log("[cd] StStart lsn=%u\n", g_stPos);
    ret(c, 1);
}
HLE(sceCdStSeek) {
    g_stPos = A(0);
    ret(c, 1);
}
HLE(sceCdStStop) {
    ret(c, 1);
}
HLE(sceCdStPause) {
    ret(c, 1);
}
HLE(sceCdStResume) {
    ret(c, 1);
}
HLE(sceCdStStat) {
    ret(c, 64);
}
HLE(sceCdStRead) { // (sectors, buf, mode, err*)
    static u8 buf[2048 * 64];
    u32 cnt = std::min<u32>(A(0), 64);
    if (!iso_read(g_stPos, cnt, buf))
        cnt = 0;
    toGuest(A(1), buf, cnt * 2048);
    g_stPos += cnt;
    if (A(3))
        wr32(A(3), 0);
    ret(c, cnt);
}

// =============================================================== SIF / IOP
HLE(sceSifInitRpc) {}
HLE(sceSifExitRpc) {}
static std::map<u32, u32> g_rpcId; // client -> server id
bool ps2snd_rpc(u32 server, u32 fno, u32 send, u32 ssize, u32 recv, u32 rsize); // ps2snd.cpp
HLE(sceSifBindRpc) { // (client, rpc_id, mode)
    rt_log("[sif] BindRpc(client=%08x, id=0x%x)\n", A(0), A(1));
    g_rpcId[A(0)] = A(1);
    wr32(A(0) + 0x24, 0x00001000); // client->server != 0: bound
    ret(c, 0);
}
// (client, fno, mode, send, ssize, recv, rsize, endfunc, endparam): no IOP side yet; replies are zero. A no-wait call's end
// function is called at once.
HLE(sceSifCallRpc) {
    static std::map<u32, int> n;
    u32 client = A(0), fno = A(1), mode = A(2), recv = A(5), rsize = A(6), endfn = A(7);
    u32 endparam = rd32(c->r[29].w[0]); // 9th argument: on the stack (EABI: 8 in registers)
    if (ps2snd_rpc(g_rpcId[client], fno, A(3), A(4), recv, rsize)) { // the sound driver
        if ((mode & 1) && endfn) {
            c->r[4].sd[0] = (s32)endparam;
            rt_call_indirect(c, endfn, c->pc);
        }
        ret(c, 0);
        return;
    }
    if (n[client]++ < 5)
        rt_log("[sif] CallRpc(client=%08x, fno=0x%x, mode=%u, ssize=%u, rsize=%u, end=%08x) (stub)\n", client, fno,
               mode, A(4), rsize, endfn);
    if (recv && rsize && rsize < 0x10000)
        for (u32 k = 0; k < rsize; k++)
            wr8(recv + k, 0);
    if ((mode & 1) && endfn) {
        c->r[4].sd[0] = (s32)endparam;
        rt_call_indirect(c, endfn, c->pc);
    }
    ret(c, 0);
}
HLE(sceSifCheckStatRpc) { // not busy
    ret(c, 0);
}
HLE(sceFsReset) {}
HLE(sceFsInit) {
    ret(c, 0);
}
static u32 g_iopHeap = 0x00100000;
HLE(sceSifInitIopHeap) {
    ret(c, 0);
}
HLE(sceSifAllocIopHeap) {
    u32 p = g_iopHeap;
    g_iopHeap += (A(0) + 255) & ~255u;
    ret(c, p);
}
HLE(sceSifFreeIopHeap) {
    ret(c, 0);
}
HLE(sceSifLoadIopHeap) {
    rt_log("[iop] LoadIopHeap(\"%s\", %08x)\n", guest_str(A(0)).c_str(), A(1));
    ret(c, 0);
}
HLE(sceSifLoadModule) {
    static int id = 1;
    rt_log("[iop] LoadModule(\"%s\")\n", guest_str(A(0)).c_str());
    ret(c, id++);
}
HLE(sceSifSyncIop) {
    ret(c, 1);
}
HLE(sceSifRebootIop) {
    rt_log("[iop] RebootIop(\"%s\")\n", guest_str(A(0)).c_str());
    ret(c, 1);
}
HLE(sceSifResetIop) {
    ret(c, 1);
}
HLE(sceSifIsAliveIop) {
    ret(c, 1);
}

// =============================================================== file I/O (sceOpen & co): cdrom0: from the disc image, host0: from a folder
struct OpenFile {
    bool iso;
    u32 lsn, size, pos;
    FILE *f;
};
static std::map<int, OpenFile> g_files;
static int g_nextFd = 3;
std::string g_hostDir;
HLE(sceOpen) { // (name, flags)
    std::string n = guest_str(A(0));
    u32 flags = A(1);
    OpenFile of{};
    if (n.rfind("cdrom0:", 0) == 0 || n.rfind("cdrom:", 0) == 0) {
        if (!iso_find(n, of.lsn, of.size)) {
            rt_log("[io] open(\"%s\") -> not found\n", n.c_str());
            ret(c, -1);
            return;
        }
        of.iso = true;
    } else {
        std::string p = n;
        auto col = p.find(':');
        if (col != std::string::npos)
            p = p.substr(col + 1);
        for (auto &ch : p)
            if (ch == '\\')
                ch = '/';
        while (!p.empty() && p[0] == '/')
            p.erase(0, 1);
        p = g_hostDir + "/" + p;
        const char *mode = (flags & 0x200) ? ((flags & 0x100) ? "ab" : "wb") : ((flags & 3) == 3 ? "r+b" : "rb");
        of.f = fopen(p.c_str(), mode);
        if (!of.f) {
            rt_log("[io] open(\"%s\") host %s -> fail\n", n.c_str(), p.c_str());
            ret(c, -1);
            return;
        }
    }
    int fd = g_nextFd++;
    g_files[fd] = of;
    rt_log("[io] open(\"%s\", %x) -> %d\n", n.c_str(), flags, fd);
    ret(c, fd);
}
HLE(sceClose) {
    auto it = g_files.find(A(0));
    if (it != g_files.end()) {
        if (it->second.f)
            fclose(it->second.f);
        g_files.erase(it);
    }
    ret(c, 0);
}
HLE(sceLseek) { // (fd, off, whence)
    auto it = g_files.find(A(0));
    if (it == g_files.end()) {
        ret(c, -1);
        return;
    }
    auto &f = it->second;
    s32 off = (s32)A(1);
    int wh = A(2);
    if (f.iso) {
        u32 base = wh == 0 ? 0 : wh == 1 ? f.pos : f.size;
        f.pos = base + off;
        ret(c, f.pos);
    } else {
        fseek(f.f, off, wh);
        ret(c, ftell(f.f));
    }
}
HLE(sceRead) { // (fd, buf, n)
    auto it = g_files.find(A(0));
    if (it == g_files.end()) {
        ret(c, -1);
        return;
    }
    auto &f = it->second;
    u32 n = A(2), dst = A(1);
    std::vector<u8> tmp(n);
    if (f.iso) {
        if (f.pos >= f.size) {
            ret(c, 0);
            return;
        }
        n = std::min(n, f.size - f.pos);
        u32 s0 = f.pos / 2048, s1 = (f.pos + n + 2047) / 2048;
        std::vector<u8> sec((s1 - s0) * 2048);
        iso_read(f.lsn + s0, s1 - s0, sec.data());
        memcpy(tmp.data(), sec.data() + (f.pos % 2048), n);
        f.pos += n;
    } else
        n = (u32)fread(tmp.data(), 1, n, f.f);
    toGuest(dst, tmp.data(), n);
    ret(c, n);
}
HLE(sceWrite) { // (fd, buf, n)
    u32 fd = A(0), src = A(1), n = A(2);
    std::string s;
    s.resize(n);
    for (u32 k = 0; k < n; k++)
        s[k] = (char)rd8(src + k);
    if (fd == 1 || fd == 2) {
        rt_log("%s", s.c_str());
        ret(c, n);
        return;
    }
    auto it = g_files.find(fd);
    if (it == g_files.end() || !it->second.f) {
        ret(c, -1);
        return;
    }
    ret(c, (s32)fwrite(s.data(), 1, n, it->second.f));
}
HLE(sceIoctl) {
    ret(c, 0);
}
HLE(sceTtyWrite) { // (buf, len): debug console -> log
    u32 n = A(1);
    std::string s;
    for (u32 k = 0; k < n; k++)
        s += (char)rd8(A(0) + k);
    rt_log("[tty] %s", s.c_str());
    if (!s.empty() && s.back() != '\n')
        rt_log("\n");
    ret(c, n);
}

// memory card: memcard.cpp
