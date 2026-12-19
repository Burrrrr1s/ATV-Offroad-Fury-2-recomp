// Memory card: the libmc (sceMc*) API on top of a host directory (from Roadkill's memcard.cpp).
// Port 1 (port 0 to the game) is a formatted 8 MB PS2 card stored in <host dir>/memcard0; port 2 is empty.
// ATV_MEMCARD=<dir> uses another directory, ATV_MEMCARD=off means no card at all.
// Commands complete immediately; sceMcSync hands out the result (as on the PS2, only one may be outstanding).
// ATV's MemoryCard class changes into its save directory (sceMcChdir) and then opens plain file names, so the current
// directory is tracked here.
#include "rt.h"
#include "hle_names.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <map>
#include <vector>
namespace fs = std::filesystem;

#define HLE(name) void H_##name(R5900 *c)
#define A(n) arg(c, n)

enum {
    McOK = 0,
    McChangedCard = -1,
    McFullDevice = -3,
    McNoEntry = -4,
    McDenied = -5,
    McNotEmpty = -6,
    McNoCard = -10,
    McBusy = -200,
    McBadName = -210
};
static const u32 CARD_KB = 8000;

static int g_cmd, g_result;    // outstanding command (0 = none)
static std::map<int, FILE *> g_fds;
static bool g_seen;            // the first sceMcGetInfo reports "card changed"
static std::string g_cwd = "/"; // the card's current directory, always absolute and ending in '/'

static const fs::path &cardDir() {
    static fs::path d;
    static bool init = false;
    if (!init) {
        init = true;
        const char *e = getenv("ATV_MEMCARD");
        if (e && !strcmp(e, "off")) {
            rt_log("[mc] no card (ATV_MEMCARD=off)\n");
            return d;
        }
        d = e && *e ? fs::path(e) : fs::path(g_hostDir) / "memcard0";
        std::error_code ec;
        fs::create_directories(d, ec);
        if (!fs::is_directory(d, ec)) {
            rt_log("[mc] cannot create %s: no card\n", d.string().c_str());
            d.clear();
        } else
            rt_log("[mc] card directory: %s\n", fs::absolute(d, ec).string().c_str());
    }
    return d;
}
static bool present(u32 port, u32 slot) {
    return port == 0 && slot == 0 && !cardDir().empty();
}

// guest path (absolute, or relative to the current directory) -> normalised absolute guest path; false for illegal names
static bool guestAbs(const std::string &guest, std::string &out) {
    std::string full = !guest.empty() && guest[0] == '/' ? guest : g_cwd + guest;
    std::vector<std::string> parts;
    for (size_t p = 0; p < full.size();) {
        size_t q = full.find('/', p);
        if (q == std::string::npos)
            q = full.size();
        std::string part = full.substr(p, q - p);
        p = q + 1;
        if (part.empty() || part == ".")
            continue;
        if (part == "..") {
            if (!parts.empty())
                parts.pop_back();
            continue;
        }
        if (part.back() == '.' || part.size() > 31 || part.find_first_of("\\:\"<>|") != std::string::npos)
            return false;
        parts.push_back(part);
    }
    out = "/";
    for (size_t k = 0; k < parts.size(); k++)
        out += parts[k] + (k + 1 < parts.size() ? "/" : "");
    return true;
}
static bool hostPath(const std::string &guest, fs::path &out) {
    std::string a;
    if (!guestAbs(guest, a))
        return false;
    out = cardDir();
    if (a.size() > 1)
        out /= a.substr(1);
    return true;
}
static u32 usedKB() {
    u32 kb = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(cardDir(), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        kb += it->is_directory(e2) ? 2 : (u32)((it->file_size(e2) + 1023) / 1024);
    }
    return std::min(kb, CARD_KB);
}
static bool wild(const char *p, const char *s) { // '*' and '?'
    for (; *p; p++, s++) {
        if (*p == '*') {
            do
                if (wild(p + 1, s))
                    return true;
            while (*s++);
            return false;
        }
        if (!*s || (*p != '?' && *p != *s))
            return false;
    }
    return !*s;
}

static bool begin(R5900 *c, int cmd) { // false: a command is still outstanding
    if (g_cmd) {
        ret(c, McBusy);
        return false;
    }
    g_cmd = cmd;
    ret(c, 0);
    return true;
}
static void done(int r) {
    g_result = r;
}
static FILE *fd(u32 n) {
    auto it = g_fds.find((int)n);
    return it == g_fds.end() ? nullptr : it->second;
}

HLE(sceMcInit) {
    rt_log("[mc] sceMcInit\n");
    cardDir();
    ret(c, 0);
}

HLE(sceMcGetSlotMax) { // (port): ATV Offroad Fury 2 asks before sceMcGetInfo; the card sits in slot A of port 1
    ret(c, A(0) == 0 ? 1 : 0);
}

HLE(sceMcSync) { // (mode, int *cmd, int *result): 1 = finished, -1 = nothing outstanding
    if (!g_cmd) {
        ret(c, -1);
        return;
    }
    if (A(1))
        wr32(A(1), g_cmd);
    if (A(2))
        wr32(A(2), (u32)g_result);
    g_cmd = 0;
    ret(c, 1);
}
HLE(sceMcGetInfo) { // (port, slot, *type, *freeKB, *format)
    if (!begin(c, 1))
        return;
    bool ok = present(A(0), A(1));
    if (A(2))
        wr32(A(2), ok ? 2 : 0);
    if (A(3))
        wr32(A(3), ok ? CARD_KB - usedKB() : 0);
    if (A(4))
        wr32(A(4), ok ? 1 : 0);
    if (!ok) {
        done(McNoCard);
        return;
    }
    done(g_seen ? McOK : McChangedCard);
    g_seen = true;
}
HLE(sceMcOpen) { // (port, slot, name, flags): 1 read, 2 write, 3 both, 0x200 create
    std::string n = guest_str(A(2));
    u32 flags = A(3);
    fs::path p;
    if (n.empty()) {
        ret(c, McBadName);
        return;
    }
    if (!begin(c, 2))
        return;
    int r;
    std::error_code ec;
    if (!present(A(0), A(1)))
        r = McNoCard;
    else if (!hostPath(n, p) || fs::is_directory(p, ec))
        r = McNoEntry;
    else if (g_fds.size() >= 3)
        r = -7; // the PS2 allows three open files
    else if (FILE *f = fopen(p.string().c_str(), (flags & 0x200) ? "w+b" : (flags & 2) ? "r+b" : "rb")) {
        r = 0;
        while (g_fds.count(r))
            r++;
        g_fds[r] = f;
    } else
        r = McNoEntry;
    rt_log("[mc] open(\"%s\" in %s, %x) -> %d\n", n.c_str(), g_cwd.c_str(), flags, r);
    done(r);
}
HLE(sceMcMkdir) { // (port, slot, name)
    std::string n = guest_str(A(2));
    fs::path p;
    std::error_code ec;
    if (n.empty()) {
        ret(c, McBadName);
        return;
    }
    if (!begin(c, 11))
        return;
    int r = !present(A(0), A(1))          ? McNoCard
            : !hostPath(n, p)             ? McDenied
            : fs::exists(p, ec)           ? McNoEntry // already there: -4, as libmc says
            : fs::create_directory(p, ec) ? McOK
                                          : McNoEntry;
    rt_log("[mc] mkdir(\"%s\") -> %d\n", n.c_str(), r);
    done(r);
}
HLE(sceMcClose) { // (fd)
    if (!begin(c, 3))
        return;
    FILE *f = fd(A(0));
    if (!f) {
        done(McNoEntry);
        return;
    }
    g_fds.erase((int)A(0));
    done(fclose(f) == 0 ? McOK : McDenied);
}
HLE(sceMcSeek) { // (fd, offset, whence)
    if (!begin(c, 4))
        return;
    FILE *f = fd(A(0));
    done(f && A(2) < 3 && fseek(f, (s32)A(1), (int)A(2)) == 0 ? (int)ftell(f) : McNoEntry);
}
HLE(sceMcRead) { // (fd, buf, size)
    if (!begin(c, 5))
        return;
    FILE *f = fd(A(0));
    u32 n = A(2);
    if (!f || (s32)n < 0 || n > RAM_SIZE) {
        done(McNoEntry);
        return;
    }
    std::vector<u8> b(n);
    fseek(f, 0, SEEK_CUR);
    n = (u32)fread(b.data(), 1, n, f);
    for (u32 k = 0; k < n; k++)
        wr8(A(1) + k, b[k]);
    done((int)n);
}
HLE(sceMcWrite) { // (fd, buf, size)
    if (!begin(c, 6))
        return;
    FILE *f = fd(A(0));
    u32 n = A(2);
    if (!f || (s32)n < 0 || n > RAM_SIZE) {
        done(McNoEntry);
        return;
    }
    std::vector<u8> b(n);
    for (u32 k = 0; k < n; k++)
        b[k] = rd8(A(1) + k);
    fseek(f, 0, SEEK_CUR);
    u32 w = (u32)fwrite(b.data(), 1, n, f);
    fflush(f);
    if (w != n)
        rt_log("[mc] short write: %u of %u\n", w, n);
    done(w == n ? (int)n : McFullDevice);
}
HLE(sceMcFlush) { // (fd)
    if (!begin(c, 10))
        return;
    FILE *f = fd(A(0));
    done(f && fflush(f) == 0 ? McOK : McNoEntry);
}
HLE(sceMcDelete) { // (port, slot, name): a file or an empty directory
    std::string n = guest_str(A(2));
    fs::path p;
    std::error_code ec;
    if (n.empty()) {
        ret(c, McBadName);
        return;
    }
    if (!begin(c, 15))
        return;
    int r;
    if (!present(A(0), A(1)))
        r = McNoCard;
    else if (!hostPath(n, p) || p == cardDir() || !fs::exists(p, ec))
        r = McNoEntry;
    else if (fs::is_directory(p, ec) && !fs::is_empty(p, ec))
        r = McNotEmpty;
    else
        r = fs::remove(p, ec) ? McOK : McDenied;
    rt_log("[mc] delete(\"%s\" in %s) -> %d\n", n.c_str(), g_cwd.c_str(), r);
    done(r);
}
HLE(sceMcChdir) { // (port, slot, dir, pwd*): pwd gets the old directory
    std::string n = guest_str(A(2));
    fs::path p;
    std::string a;
    std::error_code ec;
    if (n.empty()) {
        ret(c, McBadName);
        return;
    }
    if (!begin(c, 12))
        return;
    if (!present(A(0), A(1))) {
        done(McNoCard);
        return;
    }
    if (A(3)) {
        std::string old = g_cwd.size() > 1 ? g_cwd.substr(0, g_cwd.size() - 1) : g_cwd;
        for (size_t k = 0; k <= old.size() && k < 1024; k++)
            wr8(A(3) + (u32)k, k < old.size() ? (u8)old[k] : 0);
    }
    int r = guestAbs(n, a) && hostPath(a, p) && fs::is_directory(p, ec) ? McOK : McNoEntry;
    if (r == McOK)
        g_cwd = a.size() > 1 ? a + "/" : a;
    rt_log("[mc] chdir(\"%s\") -> %d, now %s\n", n.c_str(), r, g_cwd.c_str());
    done(r);
}
HLE(sceMcFormat) { // (port, slot): the old contents are set aside, never erased
    if (!begin(c, 16))
        return;
    if (!present(A(0), A(1))) {
        done(McNoCard);
        return;
    }
    for (auto &kv : g_fds)
        fclose(kv.second);
    g_fds.clear();
    std::error_code ec;
    fs::path bak = cardDir();
    bak += ".before-format-" + std::to_string((long long)time(nullptr));
    fs::rename(cardDir(), bak, ec);
    if (!ec)
        fs::create_directories(cardDir(), ec);
    g_cwd = "/";
    rt_log("[mc] format -> %s (old contents in %s)\n", ec ? "failed" : "ok", bak.string().c_str());
    done(ec ? McDenied : McOK);
}

// sceMcTblGetDir: create time[8], modify time[8], size u32, attr u16, pad, name[32] at 32; 64 bytes
static void putTime(u8 *d, const fs::path &p) {
    time_t t = time(nullptr);
    std::error_code ec;
    auto ft = fs::last_write_time(p, ec);
    if (!ec)
        t += (time_t)std::chrono::duration_cast<std::chrono::seconds>(ft - fs::file_time_type::clock::now()).count();
    tm lt = *localtime(&t);
    int y = lt.tm_year + 1900;
    u8 v[8] = {0,     (u8)lt.tm_sec, (u8)lt.tm_min, (u8)lt.tm_hour, (u8)lt.tm_mday, (u8)(lt.tm_mon + 1),
               (u8)y, (u8)(y >> 8)};
    memcpy(d, v, 8);
}
HLE(sceMcGetDir) { // (port, slot, pattern, mode, maxent, table): mode 0 starts a listing, 1 continues it
    static std::vector<std::vector<u8>> list;
    static size_t pos;
    std::string n = guest_str(A(2));
    s32 maxent = (s32)A(4);
    u32 tbl = A(5);
    if (n.empty()) {
        ret(c, McBadName);
        return;
    }
    if (!begin(c, 13))
        return;
    if (!present(A(0), A(1))) {
        done(McNoCard);
        return;
    }
    if ((A(3) & 1) == 0) {
        list.clear();
        pos = 0;
        size_t sl = n.rfind('/');
        std::string dir = sl == std::string::npos ? "" : n.substr(0, sl + 1),
                    pat = sl == std::string::npos ? n : n.substr(sl + 1);
        std::string adir;
        fs::path hd;
        std::error_code ec;
        if (!guestAbs(dir, adir) || !hostPath(adir, hd) || !fs::is_directory(hd, ec)) {
            rt_log("[mc] dir(\"%s\") -> no such directory\n", n.c_str());
            done(McNoEntry);
            return;
        }
        auto add = [&](const std::string &name, const fs::path &p, bool isDir) {
            if (name.size() > 31 || !wild(pat.c_str(), name.c_str()))
                return;
            std::vector<u8> e(64);
            std::error_code e2;
            putTime(&e[0], p);
            putTime(&e[8], p);
            u32 size = isDir ? 0 : (u32)fs::file_size(p, e2);
            u16 attr = isDir ? 0x8427 : 0x8497;
            memcpy(&e[16], &size, 4);
            memcpy(&e[20], &attr, 2);
            memcpy(&e[32], name.c_str(), name.size());
            list.push_back(e);
        };
        if (adir != "/") {
            add(".", hd, true);
            add("..", hd, true);
        }
        std::vector<fs::path> names;
        for (fs::directory_iterator it(hd, ec), end; !ec && it != end; it.increment(ec))
            names.push_back(it->path());
        std::sort(names.begin(), names.end());
        for (auto &p : names) {
            std::error_code e2;
            add(p.filename().string(), p, fs::is_directory(p, e2));
        }
        rt_log("[mc] dir(\"%s\" in %s) -> %zu\n", n.c_str(), g_cwd.c_str(), list.size());
    }
    int k = 0;
    for (; k < maxent && pos < list.size(); k++, pos++)
        for (u32 b = 0; b < 64; b++)
            wr8(tbl + k * 64 + b, list[pos][b]);
    done(k);
}
