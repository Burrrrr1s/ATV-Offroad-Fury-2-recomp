// ISO 9660 reader over the user's disc images (2048-byte sectors): ATV Offroad Fury 2, and ATV Offroad Fury if present.
// Files made at run time (g1content.cpp) are served in front of the disc: they get sector numbers above any real disc's.
#include "rt.h"
#include "iso.h"
#include <cctype>
#include <map>

static std::string upper(std::string s) {
    for (auto &ch : s)
        ch = (char)toupper((unsigned char)ch);
    return s;
}
// name like "\DATA.POD;1", "cdrom0:\VIDEO\INTRO.PSS;1", "/video/intro.pss" -> {"VIDEO", "INTRO.PSS"}
static std::vector<std::string> split(const std::string &nameIn) {
    std::string name = nameIn;
    auto colon = name.find(':');
    if (colon != std::string::npos)
        name = name.substr(colon + 1);
    std::vector<std::string> parts;
    std::string cur;
    for (char ch : name + "\\") {
        if (ch != '\\' && ch != '/') {
            cur += ch;
            continue;
        }
        if (!cur.empty())
            parts.push_back(upper(cur.substr(0, cur.find(';'))));
        cur.clear();
    }
    return parts;
}

bool Iso::read(u32 lsn, u32 sectors, u8 *dst) {
    std::lock_guard<std::mutex> lk(mx);
    return f && !_fseeki64(f, (long long)lsn * 2048, SEEK_SET) && fread(dst, 2048, sectors, f) == sectors;
}
bool Iso::open(const std::string &path) {
    if (f)
        fclose(f);
    f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    u8 pvd[2048];
    if (!read(16, 1, pvd) || memcmp(pvd + 1, "CD001", 5) != 0) {
        fclose(f);
        f = nullptr;
        return false;
    }
    memcpy(&rootLsn, pvd + 156 + 2, 4);
    memcpy(&rootSize, pvd + 156 + 10, 4);
    return true;
}
bool Iso::find(const std::string &name, u32 &lsn, u32 &size) {
    auto parts = split(name);
    u32 dirLsn = rootLsn, dirSize = rootSize;
    for (size_t p = 0; p < parts.size(); p++) {
        std::vector<u8> d(((dirSize + 2047) / 2048) * 2048);
        if (!read(dirLsn, (u32)(d.size() / 2048), d.data()))
            return false;
        bool found = false;
        for (u32 o = 0; o < dirSize;) {
            u8 len = d[o];
            if (len == 0) {
                o = (o / 2048 + 1) * 2048;
                continue;
            }
            std::string n((const char *)&d[o + 33], d[o + 32]);
            n = n.substr(0, n.find(';'));
            if (!n.empty() && n.back() == '.')
                n.pop_back();
            if (upper(n) == parts[p]) {
                memcpy(&lsn, &d[o + 2], 4);
                memcpy(&size, &d[o + 10], 4);
                if (p + 1 < parts.size()) {
                    if (!(d[o + 25] & 2))
                        return false;
                    dirLsn = lsn;
                    dirSize = size;
                }
                found = true;
                break;
            }
            o += len;
        }
        if (!found)
            return false;
    }
    return !parts.empty();
}
std::vector<u8> Iso::file(const std::string &name) {
    u32 lsn, size;
    std::vector<u8> v;
    if (!find(name, lsn, size))
        return v;
    v.resize((size + 2047) / 2048 * 2048);
    v.resize(read(lsn, (u32)(v.size() / 2048), v.data()) ? size : 0);
    return v;
}

// ------------------------------------------------------------------ the game's disc, with run-time files in front
Iso g_disc;
enum : u32 { OVERLAY = 0x00800000 }; // first sector number of run-time files (a dual-layer DVD ends below it)
struct Overlay {
    u32 lsn, size;
    std::vector<u8> data;
    IsoMaker make; // in place of data: the bytes are made when they are read
};
static std::map<std::string, Overlay> g_over;
static u32 g_overNext = OVERLAY;
static std::mutex g_overMx;

static std::string joined(const std::string &name) {
    std::string s;
    for (auto &p : split(name))
        s += (s.empty() ? "" : "\\") + p;
    return s;
}
void iso_overlay(const std::string &name, std::vector<u8> data) {
    std::lock_guard<std::mutex> lk(g_overMx);
    Overlay &o = g_over[joined(name)];
    o.lsn = g_overNext;
    o.data = std::move(data);
    o.size = (u32)o.data.size();
    o.make = nullptr;
    g_overNext += o.size / 2048 + 16;
}
void iso_overlay_made(const std::string &name, u32 size, IsoMaker make) {
    std::lock_guard<std::mutex> lk(g_overMx);
    Overlay &o = g_over[joined(name)];
    o.lsn = g_overNext;
    o.data.clear();
    o.size = size;
    o.make = std::move(make);
    g_overNext += size / 2048 + 16;
}
void iso_overlay_drop(const std::string &name) {
    std::lock_guard<std::mutex> lk(g_overMx);
    g_over.erase(joined(name));
}
bool iso_overlaid(const std::string &name, u32 &lsn, u32 &size) {
    return iso_find(name, lsn, size) && lsn >= OVERLAY;
}
bool iso_open(const std::string &path) {
    return g_disc.open(path);
}
bool iso_find(const std::string &name, u32 &lsn, u32 &size) {
    std::string n = joined(name);
    {
        std::lock_guard<std::mutex> lk(g_overMx);
        auto it = g_over.find(n);
        if (it != g_over.end()) {
            lsn = it->second.lsn;
            size = it->second.size;
            return true;
        }
    }
    return g_disc.find(name, lsn, size);
}
bool iso_read(u32 lsn, u32 sectors, u8 *dst) {
    if (lsn < OVERLAY)
        return g_disc.read(lsn, sectors, dst);
    std::lock_guard<std::mutex> lk(g_overMx);
    for (auto &kv : g_over) {
        const Overlay &o = kv.second;
        if (lsn < o.lsn || lsn >= o.lsn + o.size / 2048 + 16)
            continue;
        size_t at = (size_t)(lsn - o.lsn) * 2048, n = (size_t)sectors * 2048,
               have = at < o.size ? std::min(n, (size_t)o.size - at) : 0;
        if (have && o.make)
            o.make((u32)at, (u32)have, dst);
        else if (have)
            memcpy(dst, o.data.data() + at, have);
        memset(dst + have, 0, n - have);
        return true;
    }
    return false;
}