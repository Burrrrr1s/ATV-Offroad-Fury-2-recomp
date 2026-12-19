// .res archives: see resfile.h.
#include "resfile.h"
#include <algorithm>
#include <cstring>
#include <strings.h>
#include <zlib.h>

enum : u32 { BLOCK = 0x6000, FLAGS = 0x340 }; // 0x40 packed sizes, 0x100 block device, 0x200 one extra byte per block

static u32 r32(const std::vector<u8> &b, size_t o) {
    u32 v = 0;
    if (o + 4 <= b.size())
        memcpy(&v, &b[o], 4);
    return v;
}
static void w32(std::vector<u8> &b, u32 v) {
    const u8 *p = (const u8 *)&v;
    b.insert(b.end(), p, p + 4);
}
bool ResFile::load(const std::vector<u8> &b) {
    files.clear();
    if (b.size() < 24 || r32(b, 0) != 3 || r32(b, 8) != FLAGS)
        return false;
    const size_t dir = 8 + (size_t)r32(b, 4);
    const u32 nBlocks = r32(b, 16) / 2;
    if (20 + (size_t)nBlocks * 2 > b.size() || dir + 8 > b.size())
        return false;
    std::vector<size_t> at(nBlocks + 1);
    size_t p = dir + 8 + r32(b, dir + 4);
    for (u32 k = 0; k < nBlocks; k++) {
        u16 n;
        memcpy(&n, &b[20 + k * 2], 2);
        at[k] = p;
        p += n + 1u;
    }
    at[nBlocks] = p;
    struct Dir {
        std::string name;
        u32 off, size;
    };
    std::vector<Dir> d(r32(b, dir));
    p = dir + 8;
    for (Dir &e : d) {
        u32 n = r32(b, p);
        if (p + 12 + n > b.size())
            return false;
        e.name.assign((const char *)&b[p + 4], n);
        e.name = e.name.c_str();
        e.off = r32(b, p + 4 + n);
        e.size = r32(b, p + 8 + n);
        p += 12 + n;
    }
    for (const Dir &e : d) {
        ResEntry r;
        r.name = e.name;
        r.data.resize(((size_t)e.size + BLOCK - 1) / BLOCK * BLOCK);
        for (size_t done = 0, k = e.off / BLOCK; done < e.size; done += BLOCK, k++) {
            if (e.off % BLOCK || k >= nBlocks || at[k + 1] > b.size() + 1)
                return false;
            size_t n = at[k + 1] - at[k] - 1;
            uLongf got = BLOCK;
            if (n == BLOCK)
                memcpy(&r.data[done], &b[at[k]], BLOCK);
            else {
                int z = uncompress(&r.data[done], &got, &b[at[k]], (uLong)n);
                if (z != Z_OK)
                    return false;
            }
        }
        r.data.resize(e.size);
        files.push_back(std::move(r));
    }
    return true;
}
std::vector<u8> ResFile::save(bool pack) const {
    std::vector<u8> dir, data;
    std::vector<u16> sizes;
    u32 block = 0;
    for (const ResEntry &e : files) {
        w32(dir, (u32)e.name.size());
        dir.insert(dir.end(), e.name.begin(), e.name.end());
        w32(dir, block * BLOCK);
        w32(dir, (u32)e.data.size());
        block += (u32)((e.data.size() + BLOCK - 1) / BLOCK);
        for (size_t o = 0; o < e.data.size(); o += BLOCK) {
            u8 whole[BLOCK] = {}, packed[BLOCK + 256];
            memcpy(whole, &e.data[o], std::min<size_t>(BLOCK, e.data.size() - o)); // zeros to the block's end
            uLongf n = sizeof packed;
            if (pack && compress2(packed, &n, whole, BLOCK, 6) == Z_OK && n < BLOCK)
                data.insert(data.end(), packed, packed + n);
            else
                data.insert(data.end(), whole, whole + (n = BLOCK));
            data.push_back(0); // the extra byte
            sizes.push_back((u16)n);
        }
    }
    std::vector<u8> b;
    w32(b, 3);
    w32(b, 12 + block * 2);
    w32(b, FLAGS);
    w32(b, 0);
    w32(b, block * 2);
    for (u16 n : sizes) {
        b.push_back(n & 255);
        b.push_back(n >> 8);
    }
    w32(b, (u32)files.size());
    w32(b, (u32)dir.size());
    b.insert(b.end(), dir.begin(), dir.end());
    b.insert(b.end(), data.begin(), data.end());
    return b;
}
ResEntry *ResFile::find(const std::string &name) {
    for (ResEntry &e : files)
        if (!strcasecmp(e.name.c_str(), name.c_str()))
            return &e;
    return nullptr;
}
// The game loads a track's materials in one pass forward through the archive (models, then shaders, then textures) and skips
// what it finds out of that order: a new file goes next to those of its folder and kind.
void ResFile::put(const std::string &name, std::vector<u8> data) {
    if (ResEntry *e = find(name)) {
        e->data = std::move(data);
        return;
    }
    auto kind = [](const std::string &s, bool folder) {
        const size_t dot = s.rfind('.'), slash = s.rfind('\\');
        return (folder && slash != std::string::npos ? s.substr(0, slash) : "") +
               (dot == std::string::npos ? "" : s.substr(dot));
    };
    for (bool folder : {true, false})
        for (size_t k = 0; k < files.size(); k++)
            if (!strcasecmp(kind(files[k].name, folder).c_str(), kind(name, folder).c_str())) {
                while (k + 1 < files.size() &&
                       files[k + 1].added) // after those added before: the game asks in that order
                    k++;
                files.insert(files.begin() + k + 1, {name, std::move(data), true});
                return;
            }
    files.push_back({name, std::move(data), true});
}
void ResFile::drop(const std::string &name) {
    files.erase(std::remove_if(files.begin(), files.end(),
                               [&](const ResEntry &e) { return !strcasecmp(e.name.c_str(), name.c_str()); }),
                files.end());
}