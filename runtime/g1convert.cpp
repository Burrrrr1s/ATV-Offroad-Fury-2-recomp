// ATV Offroad Fury file formats -> ATV Offroad Fury 2 file formats: see g1convert.h.
#include "g1convert.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef near
#undef far
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>

namespace {
struct Reader {
    const Bytes &b;
    size_t o = 0;
    bool ok = true;
    template <class T> T get() {
        T v{};
        if (o + sizeof(T) <= b.size())
            memcpy(&v, &b[o], sizeof(T));
        else
            ok = false;
        o += sizeof(T);
        return v;
    }
};
template <class T> void put(Bytes &b, T v) {
    const u8 *p = (const u8 *)&v;
    b.insert(b.end(), p, p + sizeof(T));
}
void putName(Bytes &b, const std::string &s, size_t n) {
    for (size_t k = 0; k < n; k++)
        b.push_back(k < s.size() && k + 1 < n ? (u8)s[k] : 0);
}
void align(Bytes &b, size_t from, size_t n) {
    while ((b.size() - from) % n)
        b.push_back(0);
}
std::string noExt(const std::string &s) {
    return s.substr(0, s.rfind('.'));
}
Bytes bytes(const std::string &s) {
    return Bytes(s.begin(), s.end());
}
} // namespace

// ------------------------------------------------------------------ models
bool G1Model::loadSlx(const Bytes &b) {
    Reader r{b};
    r.get<u32>();
    const u32 nMat = r.get<u32>();
    std::vector<std::string> mat;
    for (u32 k = 0; k < nMat && r.ok; k++) { // name, 15 words, a 16-bit blend mode, a word
        if (r.o + 64 > b.size())
            return false;
        mat.push_back(noExt(std::string((const char *)&b[r.o], strnlen((const char *)&b[r.o], 64))));
        r.o += 64 + 15 * 4 + 2 + 4;
    }
    const u32 nLod = r.get<u32>();
    if (!r.ok || !nLod || nLod > 16)
        return false;
    for (u32 k = 0; k + 1 < nLod; k++)
        sizes.push_back(r.get<float>());
    for (u32 l = 0; l < nLod; l++) {
        lods.emplace_back();
        const u32 nMesh = r.get<u32>();
        for (u32 m = 0; m < nMesh && r.ok; m++) {
            Mesh mesh;
            const u32 index = r.get<u32>(), nStrips = r.get<u32>();
            mesh.texture = index < mat.size() ? mat[index] : "";
            for (u32 s = 0; s < nStrips && r.ok; s++) {
                const u32 n = r.get<u32>();
                if (n > 65536)
                    return false;
                std::vector<Vertex> v(n);
                for (Vertex &x : v) {
                    for (float &f : x.pos)
                        f = r.get<float>();
                    r.o += 12;
                    for (float &f : x.uv)
                        f = r.get<float>();
                }
                for (Vertex &x : v)
                    for (float &f : x.normal)
                        f = r.get<float>();
                if (n >= 3)
                    mesh.strips.push_back(std::move(v));
            }
            if (!mesh.strips
                     .empty()) // the game sends an empty one's data to VU1 as it is and breaks everything drawn after it
                lods.back().push_back(std::move(mesh));
        }
    }
    return r.ok;
}
bool G1Model::loadSlt(const Bytes &b) { // one level of detail per [LOD n], one mesh per surface
    std::string texture, section;
    std::vector<std::string> mat;
    std::vector<Vertex> v;
    std::string line;
    for (size_t k = 0; k <= b.size(); k++) {
        if (k < b.size() && b[k] != '\n') {
            if (b[k] != '\r')
                line += (char)b[k];
            continue;
        }
        if (!line.empty() && line[0] == '[') {
            section = line;
            int l;
            if (sscanf(line.c_str(), "[LOD %d]", &l) == 1 && line.find('-') == std::string::npos)
                lods.emplace_back();
            if (line.find("- Vertices]") != std::string::npos) {
                v.clear();
                if (lods.empty())
                    return false;
                lods.back().emplace_back();
                lods.back().back().texture = mat.empty() ? "" : mat[0];
            }
        } else if (line.rfind("TextureMap=", 0) == 0)
            mat.push_back(noExt(line.substr(11)));
        else if (line.rfind("Material#0=", 0) == 0)
            texture = line.substr(11);
        else if (section.find("- Vertices]") != std::string::npos) {
            Vertex x;
            if (sscanf(line.c_str(), "%f,%f,%f,%f,%f,%f,%f,%f", &x.pos[0], &x.pos[1], &x.pos[2], &x.normal[0],
                       &x.normal[1], &x.normal[2], &x.uv[0], &x.uv[1]) == 8)
                v.push_back(x);
        } else if (section.find("- Faces]") != std::string::npos) {
            unsigned i[3];
            if (sscanf(line.c_str(), "%u,%u,%u", &i[0], &i[1], &i[2]) == 3 && i[0] != i[1] && i[1] != i[2] &&
                i[0] != i[2] && std::max({i[0], i[1], i[2]}) < v.size())
                lods.back().back().strips.push_back({v[i[0]], v[i[1]], v[i[2]]});
        }
        line.clear();
    }
    sizes.assign(lods.empty() ? 0 : lods.size() - 1, 0.2f);
    return !lods.empty() && !lods[0].empty();
}
bool G1Model::loadSlb(const Bytes &b) {
    Reader r{b};
    const u32 n = r.get<u32>();
    if (n == 0 || n > 64 || 4 + n * 256 > b.size())
        return false;
    for (u32 k = 0; k < n; k++) { // name, matrix, 60 bytes of boxes and spheres
        Part p;
        p.name = std::string((const char *)&b[r.o], strnlen((const char *)&b[r.o], 128));
        memcpy(p.m, &b[r.o + 128], 64);
        r.o += 252;
        parts.push_back(p);
    }
    for (Part &p : parts)
        p.parent = r.get<s32>();
    r.o += 8; // 0x8001, 1
    const u32 nMat = r.get<u32>();
    std::vector<std::string> mat;
    for (u32 k = 0; k < nMat && r.ok; k++) {
        if (r.o + 130 > b.size())
            return false;
        mat.push_back(noExt(std::string((const char *)&b[r.o], strnlen((const char *)&b[r.o], 64))));
        r.o += 130;
    }
    const u32 nLod = r.get<u32>();
    r.get<u32>();
    if (!r.ok || !nLod || nLod > 16)
        return false;
    for (u32 k = 0; k + 1 < nLod; k++)
        sizes.push_back(r.get<float>());
    for (u32 l = 0; l < nLod; l++) {
        lods.emplace_back();
        const u32 nMesh = r.get<u32>();
        for (u32 m = 0; m < nMesh && r.ok; m++) {
            Mesh mesh;
            r.get<u32>();
            const u32 nVerts = r.get<u32>(), nStrips = r.get<u32>();
            r.get<u32>();
            if (!r.ok || nVerts > 65536 || nStrips > nVerts)
                return false;
            std::vector<Vertex> v(nVerts);
            for (Vertex &x : v) {
                for (float &f : x.pos)
                    f = r.get<float>();
                const u32 part = r.get<u32>();
                r.o += 8; // a second part, never used
                if (part >= n)
                    return false;
                x.part = (u8)part;
                for (float &f : x.uv)
                    f = r.get<float>();
            }
            for (Vertex &x : v)
                for (float &f : x.normal)
                    f = r.get<float>();
            size_t at = 0;
            for (u32 s = 0; s < nStrips && r.ok; s++) {
                const u16 len = r.get<u16>();
                if (at + len > v.size())
                    return false;
                if (len >= 3)
                    mesh.strips.emplace_back(v.begin() + at, v.begin() + at + len);
                at += len;
            }
            const u32 index = r.get<u32>();
            mesh.texture = index < mat.size() ? mat[index] : "";
            if (!mesh.strips.empty())
                lods.back().push_back(std::move(mesh));
        }
    }
    return r.ok;
}
void G1Model::straighten() {
    const float a = -22.5f * 3.14159265f / 180, c = cosf(a), s = sinf(a);
    float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
    auto all = [&](auto f) {
        for (auto &l : lods)
            for (auto &m : l)
                for (auto &t : m.strips)
                    for (Vertex &v : t)
                        f(v);
    };
    all([&](Vertex &v) {
        for (float *p : {v.pos, v.normal}) {
            const float x = p[0] * c - p[2] * s, z = p[0] * s + p[2] * c;
            p[0] = -x, p[2] = -z;
        }
        lo[0] = std::min(lo[0], v.pos[0]), hi[0] = std::max(hi[0], v.pos[0]);
        lo[1] = std::min(lo[1], v.pos[2]), hi[1] = std::max(hi[1], v.pos[2]);
    });
    all([&](Vertex &v) {
        v.pos[0] -= (lo[0] + hi[0]) / 2, v.pos[2] -= (lo[1] + hi[1]) / 2 + 0.12f;
    }); // as ATV Offroad Fury 2's stand
}
bool G1Model::asQuad(const Bytes &like) {
    u32 n = 0;
    if (like.size() > 12)
        memcpy(&n, &like[8], 4);
    if (!n || n > 64 || 12 + n * 0xe0 > like.size() || parts.empty())
        return false;
    // ATV Offroad Fury's body has its origin at the seat, ATV Offroad Fury 2's on the ground
    float up[3];
    memcpy(up, &parts[0].m[12], 12);
    for (size_t p = 0; p < parts.size(); p++)
        for (int k = 0; k < 3; k++)
            if (!p)
                parts[p].m[12 + k] = 0;
            else if (parts[p].parent == 0)
                parts[p].m[12 + k] += up[k];
    for (auto &l : lods)
        for (auto &m : l)
            for (auto &s : m.strips)
                for (Vertex &v : s)
                    for (int k = 0; k < 3 && !v.part; k++)
                        v.pos[k] += up[k];
    std::vector<Part> all;
    std::vector<int> now(parts.size(), -1);
    for (u32 k = 0; k < n; k++) {
        const u8 *q = &like[12 + k * 0xe0];
        Part p;
        p.name = std::string((const char *)q, strnlen((const char *)q, 128));
        memcpy(p.m, q + 128, 64);
        memcpy(&p.parent, q + 0xdc, 4);
        for (size_t o = 0; o < parts.size(); o++)
            if (!strcasecmp(parts[o].name.c_str(), p.name.c_str()))
                memcpy(p.m, parts[o].m, 64), now[o] = (int)k;
        all.push_back(p);
    }
    for (size_t o = 0; o < parts.size(); o++) // the same tree in both games
        if (now[o] < 0 || (parts[o].parent >= 0 && all[now[o]].parent != now[parts[o].parent]))
            return false;
    for (auto &l : lods)
        for (auto &m : l)
            for (auto &s : m.strips)
                for (Vertex &v : s)
                    v.part = (u8)now[v.part];
    parts = all;
    return true;
}
// For a model that it shows, the game keeps one record per mesh of the first level of detail and uses these for the meshes
// of whichever level it draws (0x1b3a90), so no level may have more meshes than the first: a quad of ATV Offroad Fury with one mesh
// there and two in the next had the record after the last written, over the next block of the heap, and the game stopped
// when it freed that block as the race ended. In such a model the meshes of one texture in a level become one mesh; if
// that is not enough, the first level gets meshes of one triangle without area.
static std::vector<std::vector<G1Model::Mesh>> fitted(std::vector<std::vector<G1Model::Mesh>> l) {
    auto most = [&] {
        size_t n = 0;
        for (auto &lod : l)
            n = std::max(n, lod.size());
        return n;
    };
    if (l.empty() || l[0].empty() || most() <= l[0].size())
        return l;
    auto verts = [](const G1Model::Mesh &m) {
        size_t n = 0;
        for (auto &s : m.strips)
            n += s.size();
        return n;
    };
    for (auto &lod : l)
        for (size_t a = 0; a < lod.size(); a++)
            for (size_t b = a + 1; b < lod.size();)
                if (lod[b].texture == lod[a].texture &&
                    verts(lod[a]) + verts(lod[b]) < 30000) { // a mesh says its size in 16 bits
                    lod[a].strips.insert(lod[a].strips.end(), lod[b].strips.begin(), lod[b].strips.end());
                    lod.erase(lod.begin() + b);
                } else
                    b++;
    for (const size_t n = most(); l[0].size() < n;) {
        G1Model::Mesh m;
        m.texture = l[0][0].texture;
        G1Model::Vertex v{};
        for (auto &s : l[0][0].strips)
            if (!s.empty()) {
                v = s[0];
                break;
            }
        m.strips.push_back({v, v, v});
        l[0].push_back(std::move(m));
    }
    return l;
}
Bytes G1Model::psg(const std::string &name) const {
    const std::vector<std::vector<Mesh>> lods = fitted(this->lods);
    struct Box {
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, far = 0;
    };
    std::vector<Box> box(std::max<size_t>(1, parts.size()));
    float most = 1e-3f, uvMost = 0;
    u32 nMat = 0;
    for (auto &l : lods)
        for (auto &m : l) {
            nMat++;
            for (auto &s : m.strips)
                for (const Vertex &v : s) {
                    auto &[lo, hi, far] = box[v.part];
                    for (int k = 0; k < 3; k++) {
                        lo[k] = std::min(lo[k], v.pos[k]);
                        hi[k] = std::max(hi[k], v.pos[k]);
                        most = std::max(most, fabsf(v.pos[k]));
                    }
                    far = std::max(far, sqrtf(v.pos[0] * v.pos[0] + v.pos[1] * v.pos[1] + v.pos[2] * v.pos[2]));
                    uvMost = std::max({uvMost, fabsf(v.uv[0]), fabsf(v.uv[1])});
                }
        }
    Bytes b = bytes(std::string("psg\0", 4));
    put<u32>(b, 3);
    put<u32>(b, (u32)box.size()); // parts: name, matrix, box centre, half size, radius, parent
    for (size_t p = 0; p < box.size(); p++) {
        const auto &[lo, hi, far] = box[p];
        const bool empty = lo[0] > hi[0];
        putName(b, parts.empty() ? name : parts[p].name, 0x80);
        for (int k = 0; k < 16; k++)
            put<float>(b, !parts.empty() ? parts[p].m[k] : k % 5 ? 0.f : 1.f);
        for (int k = 0; k < 3; k++)
            put<float>(b, empty ? 0 : (lo[k] + hi[k]) / 2);
        for (int k = 0; k < 3; k++)
            put<float>(b, empty ? 0 : (hi[k] - lo[k]) / 2);
        put<float>(b, far);
        put<s32>(b, parts.empty() ? -1 : parts[p].parent);
    }
    put<u32>(b, nMat); // the materials of every level of detail, in order
    for (auto &l : lods)
        for (auto &m : l)
            putName(b, m.texture, 0x40);
    const float posScale = most / 32767, uvScale = std::max(1 / 2048.f, uvMost / 32767);
    put(b, posScale);
    put(b, 1 / 127.f);
    put(b, uvScale);
    put(b, uvScale);
    for (int k = 0; k < 4; k++)
        put<u32>(b, 0);
    put<u32>(b, (u32)lods.size());
    for (size_t l = 0; l < lods.size(); l++) {
        u32 always = 0x7f7fffff;
        if (l + 1 < lods.size())
            put<float>(b, sizes[l]);
        else
            put(b, always);
        put<u32>(b, (u32)lods[l].size());
        for (auto &m : lods[l]) {
            // VU1 batches of up to 16 vertices: GIF tag (strip; ST, RGBAQ, XYZF), positions (16-bit; w < 0: no triangle ends
            // here), normals (8-bit), texture coordinates (16-bit), MSCNT
            Bytes d;
            std::vector<std::pair<const Vertex *, bool>> batch;
            u32 nVerts = 0, nStrips = 0;
            float world = 0, tex = 0;
            auto flush = [&] {
                const u32 n = (u32)batch.size();
                if (!n)
                    return;
                put<u32>(d, 0x6c018000);
                put<u32>(d, 0x8000 | n);
                put<u32>(d, 0x30024000);
                put<u32>(d, 0x412);
                put<u32>(d, 0);
                put<u32>(d, 0x6d008001 | n << 16);
                for (auto &x : batch) {
                    for (float f : x.first->pos)
                        put<s16>(d, (s16)lrintf(f / posScale));
                    const s16 part = (s16)((x.first->part + 1) * 16);
                    put<s16>(d, x.second ? part : -part);
                }
                put<u32>(d, 0x6a008000 | n << 16 | (1 + n));
                for (auto &x : batch)
                    for (float f : x.first->normal)
                        put<s8>(d, (s8)lrintf(std::clamp(f, -1.f, 1.f) * 127));
                align(d, 0, 4);
                put<u32>(d, 0x65008000 | n << 16 | (1 + 2 * n));
                for (auto &x : batch)
                    for (float f : x.first->uv)
                        put<s16>(d, (s16)lrintf(f / uvScale));
                put<u32>(d, 0x17000000);
                nVerts += n;
                batch.clear();
            };
            for (auto &s : m.strips) {
                for (size_t k = 1; k < s.size(); k++) {
                    const Vertex &p = s[k - 1], &q = s[k];
                    world += sqrtf((p.pos[0] - q.pos[0]) * (p.pos[0] - q.pos[0]) +
                                   (p.pos[1] - q.pos[1]) * (p.pos[1] - q.pos[1]) +
                                   (p.pos[2] - q.pos[2]) * (p.pos[2] - q.pos[2]));
                    tex += hypotf(p.uv[0] - q.uv[0], p.uv[1] - q.uv[1]);
                }
                for (size_t at = 0; at + 3 <= s.size();) { // a strip cut in two repeats its last two vertices
                    if (batch.size() + 3 > 16)
                        flush();
                    const size_t n = std::min(s.size() - at, 16 - batch.size());
                    for (size_t k = 0; k < n; k++)
                        batch.push_back({&s[at + k], k >= 2});
                    nStrips++;
                    if (at + n >= s.size())
                        break;
                    at += n - 2;
                }
            }
            flush();
            align(d, 0, 16);
            put<u32>(b, 0);
            put<u8>(b, 7); // positions, normals, texture coordinates
            put<u8>(b, 1);
            put<u16>(b, parts.empty() ? 0xff : 0);
            put<float>(b, tex > 1e-4f ? world / tex : 100.f);
            put<u16>(b, (u16)nVerts);
            put<u16>(b, (u16)nStrips);
            put<u32>(b, (u32)d.size());
            b.insert(b.end(), d.begin(), d.end());
        }
    }
    if (!parts.empty()) { // which parts the meshes use: all
        put<u32>(b, 1);
        put<u32>(b, (u32)parts.size() + 1);
        for (size_t k = 0; k < parts.size(); k++)
            put<u8>(b, (u8)k);
        put<u8>(b, 0);
        put<u32>(b, (u32)parts.size());
    }
    return b;
}

// ------------------------------------------------------------------ collision
namespace {
struct ColNode {
    float size, box[6];
    u16 child[2];
};
struct ColFace {
    float d, normal[3];
    u16 v[3];
};
// ATV Offroad Fury: a tree written depth first (size >= 0: box and two children; < 0: a face); ATV Offroad Fury 2: a list of nodes and one of faces,
// a child number with bit 15 is a face
u16 readTree(Reader &r, std::vector<ColNode> &nodes, std::vector<ColFace> &faces, int depth) {
    const float size = r.get<float>();
    if (!r.ok || depth > 200)
        return 0x8000;
    if (size < 0) {
        ColFace f;
        f.d = r.get<float>();
        for (float &x : f.normal)
            x = r.get<float>();
        for (u16 &x : f.v)
            x = r.get<u16>();
        faces.push_back(f);
        return (u16)(0x8000 | (faces.size() - 1));
    }
    const size_t at = nodes.size();
    ColNode n;
    n.size = size;
    for (float &x : n.box)
        x = r.get<float>();
    nodes.push_back(n);
    for (int k = 0; k < 2; k++) {
        u16 c = readTree(r, nodes, faces, depth + 1);
        nodes[at].child[k] = c;
    }
    return (u16)at;
}
} // namespace
Bytes g1Collision(const Bytes &col) {
    Reader r{col};
    if (r.get<u32>() != 0)
        return {};
    float m[12];
    for (float &f : m)
        f = r.get<float>();
    r.get<u32>();
    if (!r.get<u32>())
        return {};
    const u32 nVerts = r.get<u32>();
    if (!r.ok || nVerts > 60000)
        return {};
    std::vector<float> v(nVerts * 3);
    for (float &f : v)
        f = r.get<float>();
    std::vector<ColNode> nodes;
    std::vector<ColFace> faces;
    readTree(r, nodes, faces, 0);
    if (!r.ok || nodes.empty())
        return {};
    Bytes b;
    put<u32>(b, 0x4d2);
    put<u32>(b, 0x006c6f63); // "col"
    put<u32>(b, 1);
    put<u32>(b, 0);
    for (float f : m)
        put(b, f);
    put<u32>(b, 0);
    put<u32>(b, nVerts);
    put<u32>(b, (u32)nodes.size());
    put<u32>(b, (u32)faces.size());
    put<u32>(b, 0); // float vertices
    for (float f : v)
        put(b, f);
    put<u32>(b, 1); // vertex normals: the mean of the faces'
    std::vector<float> n(v.size());
    for (const ColFace &f : faces)
        for (u16 i : f.v)
            for (int k = 0; k < 3 && i < nVerts; k++)
                n[i * 3 + k] += f.normal[k];
    for (u32 i = 0; i < nVerts; i++) {
        float l = sqrtf(n[i * 3] * n[i * 3] + n[i * 3 + 1] * n[i * 3 + 1] + n[i * 3 + 2] * n[i * 3 + 2]);
        for (int k = 0; k < 3; k++)
            put<float>(b, l > 1e-6f ? n[i * 3 + k] / l : k == 1);
    }
    for (const ColNode &x : nodes) {
        put(b, x.size);
        for (float f : x.box)
            put(b, f);
        put(b, x.child[0]);
        put(b, x.child[1]);
    }
    for (const ColFace &x : faces) {
        put(b, x.d);
        for (float f : x.normal)
            put(b, f);
        for (u16 i : x.v)
            put(b, i);
    }
    return b;
}

// ------------------------------------------------------------------ textures
bool ipu_picture(const u8 *data, size_t size, int w, int h, std::vector<u8> &rgba); // ipu.cpp
namespace {
struct Picture {
    int w = 0, h = 0;
    Bytes px; // RGBA, top row first
};
bool readIpu(
    const Bytes &b,
    Picture &
        p) { // {33, size, w, h, sizes, 0, a word for each size}, then per size (smallest first) {bytes, "ipum" picture}
    Reader r{b};
    if (r.get<u32>() != 33)
        return false;
    r.o = 16;
    const u32 n = r.get<u32>();
    r.o = 0x18 + n * 4;
    for (u32 k = 0; k < n; k++) {
        const u32 size = r.get<u32>();
        if (!r.ok || r.o + size > b.size() || size < 17 || memcmp(&b[r.o], "ipum", 4))
            return false;
        if (k + 1 == n) {
            u16 wh[2];
            memcpy(wh, &b[r.o + 8], 4);
            p.w = wh[0], p.h = wh[1];
            return ipu_picture(&b[r.o + 16], size - 16, p.w, p.h, p.px);
        }
        r.o += size;
    }
    return false;
}
bool readTga(const Bytes &b, Picture &p) { // 24-bit ones: magenta is transparent
    if (b.size() < 18 || b[2] != 2 || (b[16] != 16 && b[16] != 24 && b[16] != 32))
        return false;
    p.w = b[12] | b[13] << 8, p.h = b[14] | b[15] << 8;
    const int n = b[16] / 8;
    const size_t at = 18 + b[0];
    if (at + (size_t)p.w * p.h * n > b.size())
        return false;
    p.px.resize((size_t)p.w * p.h * 4);
    for (int y = 0; y < p.h; y++)
        for (int x = 0; x < p.w; x++) {
            const u8 *s = &b[at + ((b[17] & 0x20 ? y : p.h - 1 - y) * (size_t)p.w + x) * n];
            u8 *d = &p.px[(y * (size_t)p.w + x) * 4];
            if (n == 2) { // 5 bits each
                const int v = s[0] | s[1] << 8;
                for (int k = 0; k < 3; k++)
                    d[k] = (u8)((v >> (10 - 5 * k) & 31) * 255 / 31);
                d[3] = (v & 0x7fff) == 0x7c1f ? 0 : 255;
                continue;
            }
            d[0] = s[2], d[1] = s[1], d[2] = s[0];
            d[3] = n == 4 ? s[3] : s[2] == 255 && s[1] == 0 && s[0] == 255 ? 0 : 255;
        }
    return true;
}
void bleed(
    Picture &p) { // transparent pixels take the colour of their neighbours: no rim of the key colour when filtered
    for (int pass = 0; pass < 8; pass++) {
        Bytes q = p.px;
        for (int y = 0; y < p.h; y++)
            for (int x = 0; x < p.w; x++) {
                u8 *d = &q[(y * (size_t)p.w + x) * 4];
                if (p.px[(y * (size_t)p.w + x) * 4 + 3])
                    continue;
                int sum[3] = {}, n = 0;
                for (int v = -1; v <= 1; v++)
                    for (int u = -1; u <= 1; u++) {
                        const u8 *s = &p.px[(((y + v + p.h) % p.h) * (size_t)p.w + (x + u + p.w) % p.w) * 4];
                        if (s[3])
                            for (int k = 0; k < 3; k++)
                                sum[k] += s[k], n += k == 0;
                    }
                if (n) {
                    for (int k = 0; k < 3; k++)
                        d[k] = (u8)(sum[k] / n);
                    d[3] = 1; // filled; counts as transparent below
                }
            }
        p.px = q;
    }
    for (size_t k = 3; k < p.px.size(); k += 4)
        if (p.px[k] <= 1)
            p.px[k] = 0;
}
Picture half(const Picture &p) {
    Picture q;
    q.w = p.w / 2, q.h = p.h / 2;
    q.px.resize((size_t)q.w * q.h * 4);
    for (int y = 0; y < q.h; y++)
        for (int x = 0; x < q.w; x++) {
            int sum[4] = {}, a = 0;
            for (int k = 0; k < 4; k++) {
                const u8 *s = &p.px[((y * 2 + k / 2) * (size_t)p.w + x * 2 + k % 2) * 4];
                const int weight = s[3] + 1;
                a += weight, sum[3] += s[3];
                for (int c = 0; c < 3; c++)
                    sum[c] += s[c] * weight;
            }
            u8 *d = &q.px[(y * (size_t)q.w + x) * 4];
            for (int c = 0; c < 3; c++)
                d[c] = (u8)(sum[c] / a);
            d[3] = (u8)(sum[3] / 4);
        }
    return q;
}
// up to 256 colours by median cut over the picture's colours
std::vector<std::array<u8, 4>> palette(const Picture &p) {
    struct Colour {
        u8 c[4];
        u32 n;
    };
    std::map<u32, u32> count;
    for (size_t k = 0; k < p.px.size(); k += 4) {
        u32 v;
        memcpy(&v, &p.px[k], 4);
        count[v & 0xfcfcfcfc]++;
    }
    std::vector<Colour> all;
    for (auto &c : count) {
        Colour x;
        memcpy(x.c, &c.first, 4);
        x.n = c.second;
        all.push_back(x);
    }
    struct Box {
        size_t from, to;
        int axis;
        double score;
    };
    auto box = [&](size_t from, size_t to) {
        Box b{from, to, 0, 0};
        for (int k = 0; k < 4; k++) {
            double s = 0, s2 = 0, n = 0;
            for (size_t i = from; i < to; i++)
                s += all[i].c[k] * (double)all[i].n, s2 += all[i].c[k] * (double)all[i].c[k] * all[i].n, n += all[i].n;
            const double spread = s2 - s * s / n;
            if (spread > b.score)
                b.score = spread, b.axis = k;
        }
        return b;
    };
    std::vector<Box> boxes{box(0, all.size())};
    while (boxes.size() < 256) {
        auto it =
            std::max_element(boxes.begin(), boxes.end(), [](const Box &a, const Box &b) { return a.score < b.score; });
        if (it->to - it->from < 2 || it->score <= 0)
            break;
        const Box b = *it;
        std::sort(all.begin() + b.from, all.begin() + b.to,
                  [&](const Colour &x, const Colour &y) { return x.c[b.axis] < y.c[b.axis]; });
        double s = 0, n = 0;
        for (size_t i = b.from; i < b.to; i++)
            s += all[i].c[b.axis] * (double)all[i].n, n += all[i].n;
        size_t mid = b.from + 1;
        while (mid + 1 < b.to && all[mid].c[b.axis] <= s / n)
            mid++;
        *it = box(b.from, mid);
        boxes.push_back(box(mid, b.to));
    }
    std::vector<std::array<u8, 4>> out;
    for (const Box &b : boxes) {
        double s[4] = {}, n = 0;
        for (size_t i = b.from; i < b.to; i++) {
            n += all[i].n;
            for (int k = 0; k < 4; k++)
                s[k] += all[i].c[k] * (double)all[i].n;
        }
        std::array<u8, 4> c;
        for (int k = 0; k < 4; k++) {
            const int v = (int)(s[k] / n);
            c[k] = (u8)(v + (v >> 6)); // the two bits dropped above
        }
        out.push_back(c);
    }
    return out;
}
Bytes pst(const std::vector<Picture> &size) { // largest first
    const auto pal = palette(size[0]);
    Bytes b;
    put<u32>(b, 1);
    put<u32>(b, 1); // 256 colours
    put<u32>(b, (u32)size.size());
    for (int k = 0; k < 256; k++) {
        const int i =
            (k & 0xe7) | (k & 8) << 1 | (k & 16) >> 1; // the GS's order: entries 8-15 and 16-23 of every 32 swapped
        for (int c = 0; c < 4; c++)
            b.push_back(i < (int)pal.size() ? pal[i][c] : 0);
    }
    std::map<u32, u8> nearest;
    for (auto p = size.rbegin(); p != size.rend(); ++p) { // smallest first
        put<u32>(b, p->h); // height first
        put<u32>(b, p->w);
        put<u32>(b, 0);
        put<u32>(b, 0);
        for (size_t k = 0; k < p->px.size(); k += 4) {
            u32 v;
            memcpy(&v, &p->px[k], 4);
            auto it = nearest.find(v & 0xfcfcfcfc);
            if (it == nearest.end()) {
                int best = 1 << 30, at = 0;
                for (size_t i = 0; i < pal.size(); i++) {
                    int d = 0;
                    for (int c = 0; c < 4; c++) {
                        const int e = p->px[k + c] - pal[i][c];
                        d += e * e * (c == 3 ? 4 : 1);
                    }
                    if (d < best)
                        best = d, at = (int)i;
                }
                it = nearest.emplace(v & 0xfcfcfcfc, (u8)at).first;
            }
            b.push_back(it->second);
        }
    }
    return b;
}
} // namespace
Bytes g1Texture(const Bytes &file) {
    std::vector<Picture> size(1);
    if (!readIpu(file, size[0]) &&
        !readTga(file, size[0])) { // grey: the game waits for ever for a texture without pixels
        size[0].w = size[0].h = 16;
        size[0].px.assign(16 * 16 * 4, 128);
    }
    bleed(size[0]);
    while (size.back().w > 16 && size.back().h > 16 && size.size() < 5)
        size.push_back(half(size.back()));
    return pst(size);
}
Bytes g1Picture(int w, int h, const Bytes &rgba) {
    Picture p;
    p.w = w, p.h = h, p.px = rgba;
    return pst({p});
}
Bytes g1Screen(const Bytes &tga, const int (&from)[4], const int (&to)[4], int pw, int ph, bool framed) {
    Picture p, q;
    if (!readTga(tga, p) || from[0] + from[2] > p.w || from[1] + from[3] > p.h || to[0] + to[2] > pw ||
        to[1] + to[3] > ph)
        return {};
    q.w = pw, q.h = ph;
    q.px.resize((size_t)pw * ph * 4);
    for (int y = 0; y < to[3]; y++)
        for (int x = 0; x < to[2]; x++) { // the mean of the pixels under this one, 4 x 4 samples
            int sum[3] = {};
            for (int k = 0; k < 16; k++) {
                const int u = from[0] + (int)((x + (k % 4 + .5f) / 4) * from[2] / to[2]),
                          v = from[1] + (int)((y + (k / 4 + .5f) / 4) * from[3] / to[3]);
                for (int c = 0; c < 3; c++)
                    sum[c] += p.px[(v * (size_t)p.w + u) * 4 + c];
            }
            u8 *d = &q.px[((y + to[1]) * (size_t)pw + x + to[0]) * 4];
            for (int c = 0; c < 3; c++)
                d[c] = (u8)(sum[c] / 16);
            d[3] = 255;
        }
    if (framed) { // a black line around it and round corners, as around this game's small pictures
        static const u8 CORNER[5][5] = {{0, 0, 0x5c, 0xab, 0xe6},
                                        {0, 0x80, 255, 255, 255},
                                        {0x5c, 255, 255, 255, 255},
                                        {0xab, 255, 255, 255, 255},
                                        {0xe6, 255, 255, 255, 255}};
        for (int y = 0; y < to[3]; y++)
            for (int x = 0; x < to[2]; x++) {
                const int ex = std::min(x, to[2] - 1 - x), ey = std::min(y, to[3] - 1 - y);
                u8 *d = &q.px[((y + to[1]) * (size_t)pw + x + to[0]) * 4];
                if (!ex || !ey || ex + ey <= 3)
                    d[0] = d[1] = d[2] = 0;
                if (ex < 5 && ey < 5)
                    d[3] = CORNER[ey][ex];
            }
    }
    return pst({q});
}
static Bytes shader(const char *program, const std::string &texture, int alpha) {
    std::string a = std::to_string(alpha);
    return bytes("[General]\r\nTotalShaderPasses = 1\r\n\r\n[ShaderPass_1]\r\nmicroProgramName = " +
                 std::string(program) + "\r\ntotalTextureMaps = 1\r\nTextureMap_1 = " + texture +
                 "\r\nTextureCoordinateIndex_1 = 0\r\ninputColorA = 0\r\ninputColorB = 1\r\ninputAlphaC = "
                 "0\r\ninputAlphaD = 1\r\n"
                 "foggingOnOff = 1\r\nalphaBlendingOnOff = 1\r\nalphaTestOnOff = 1\r\nalphaTestMethod = "
                 "5\r\nalphaReferenceValue = " +
                 a + "\r\nprocessingMethodWhenFailedInAlphaTest = 1\r\n");
}
Bytes g1Shader(const std::string &texture) {
    return shader("diffusecompressed", texture, 100);
}
Bytes g1QuadShader(const std::string &texture, const std::string &dirt) {
    const std::string
        pass = "microProgramName = TriStripDiffuseScaledCompressed\r\ntotalTextureMaps = 1\r\nTextureMap_1 = ",
        blend = "\r\nTextureCoordinateIndex_1 = 0\r\ninputColorA = 0\r\ninputColorB = 1\r\ninputAlphaC = "
                "0\r\ninputAlphaD = 1\r\nalphaBlendingOnOff = 1\r\n";
    // as ATV Offroad Fury 2's quads, but their first pass has no holes (a low limit: after a crash the quad fades in); "unique": every quad collects its own dirt
    return bytes("[General]\r\nTotalShaderPasses = 2\r\n\r\n[ShaderPass_1]\r\n" + pass + texture + blend +
                 "alphaTestOnOff = 1\r\nalphaTestMethod = 5\r\nalphaReferenceValue = "
                 "12\r\nprocessingMethodWhenFailedInAlphaTest = 0\r\n\r\n[ShaderPass_2]\r\n" +
                 pass + dirt + blend +
                 "alphaTestOnOff = 1\r\nalphaTestMethod = 3\r\nalphaReferenceValue = "
                 "0\r\nprocessingMethodWhenFailedInAlphaTest = 0\r\n"
                 "destinationAlphaTestOnOff = 0\r\ndestinationAlphaTestMode = 0\r\nPixelAnimation = unique\r\n");
}
Bytes g1Dirt(const Bytes &texture) {
    Picture p, q;
    if (!readIpu(texture, p) && !readTga(texture, p))
        return {};
    while (p.w > 128)
        p = half(p);
    q = p;
    u32 seed = 1;
    std::vector<float> noise((size_t)p.w * p.h);
    for (int step = 32, weight = 4; step >= 1;
         step /= 2, weight = std::max(2, weight - 1)) { // patches of several sizes
        const int n = 128 / step + 2;
        std::vector<float> g(n * n);
        for (float &f : g)
            f = (float)((seed = seed * 1103515245 + 12345) >> 16 & 255) / 255 * weight;
        for (int y = 0; y < p.h; y++)
            for (int x = 0; x < p.w; x++) {
                const int i = y / step * n + x / step;
                const float u = (float)(x % step) / step, v = (float)(y % step) / step;
                noise[(size_t)y * p.w + x] +=
                    (g[i] * (1 - u) + g[i + 1] * u) * (1 - v) + (g[i + n] * (1 - u) + g[i + n + 1] * u) * v;
            }
    }
    const auto [lo, hi] = std::minmax_element(noise.begin(), noise.end());
    const float from = *lo, range = std::max(1e-3f, *hi - *lo);
    for (size_t k = 0; k < noise.size();
         k++) { // as in ATV Offroad Fury 2's: two fifths stay clean, a tenth gets fully covered
        const float f = std::clamp(((noise[k] - from) / range - 0.46f) / 0.22f, 0.f, 1.f);
        const u8 c[4] = {(u8)(82 + 16 * f), (u8)(73 + 14 * f), (u8)(63 + 12 * f),
                         (u8)(p.px[k * 4 + 3] < 128 ? 0 : 250 * f)};
        memcpy(&q.px[k * 4], c, 4);
    }
    return pst({q});
}
Bytes g1MenuShader(const std::string &texture) {
    return bytes("[General]\r\nTotalShaderPasses = 1\r\n\r\n[ShaderPass_1]\r\nmicroProgramName = "
                 "DiffuseScaledCompressed\r\ntotalTextureMaps = 1\r\nTextureMap_1 = " +
                 texture +
                 "\r\nTextureCoordinateIndex_1 = 0\r\ninputColorA = 0\r\ninputColorB = 1\r\ninputAlphaC = "
                 "0\r\ninputAlphaD = 1\r\nalphaBlendingOnOff = 1\r\n"
                 "alphaTestOnOff = 1\r\nalphaTestMethod = 5\r\nalphaReferenceValue = "
                 "100\r\nprocessingMethodWhenFailedInAlphaTest = 0\r\n");
}
Bytes g1QuadPicture(const G1Model &m, const Bytes &texture) {
    const int W = 256, H = 128, S = 3; // S x S samples
    const int LEFT = 8, TOP = 7, WIDE = 142, HIGH = 112; // where this game's quads are in their pictures
    Picture t, p;
    if (m.lods.empty() || (!readIpu(texture, t) && !readTga(texture, t)))
        return {};
    const float turn = -0.75f, down = 0.3f, cy = cosf(turn), sy = sinf(turn), cx = cosf(down), sx = sinf(down);
    struct At {
        float x, y, z, u, v, light;
    };
    auto see = [&](const G1Model::Vertex &v) {
        auto spin = [&](const float *f, float *o) {
            const float x = f[0] * cy - f[2] * sy, z = f[0] * sy + f[2] * cy;
            o[0] = -x, o[1] = f[1] * cx - z * sx, o[2] = f[1] * sx + z * cx; // the front towards the eye
        };
        float a[3], n[3];
        spin(v.pos, a), spin(v.normal, n);
        const float d = 22 / (22 - a[2]);
        return At{a[0] * d, a[1] * d, a[2],
                  v.uv[0],  v.uv[1],  0.45f + 0.65f * std::max(0.f, 0.3f * n[0] + 0.75f * n[1] + 0.6f * n[2])};
    };
    float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
    for (auto &me : m.lods[0])
        for (auto &s : me.strips)
            for (auto &v : s) {
                const At a = see(v);
                lo[0] = std::min(lo[0], a.x), hi[0] = std::max(hi[0], a.x), lo[1] = std::min(lo[1], a.y),
                hi[1] = std::max(hi[1], a.y);
            }
    const float scale = std::min(WIDE / (hi[0] - lo[0]), HIGH / (hi[1] - lo[1])) * S, mx = (LEFT + WIDE / 2.f) * S,
                my = (TOP + HIGH / 2.f) * S;
    std::vector<float> depth((size_t)W * S * H * S, -1e9f);
    Bytes big(depth.size() * 4);
    for (auto &me : m.lods[0])
        for (auto &s : me.strips)
            for (size_t k = 2; k < s.size(); k++) {
                At a[3] = {see(s[k - 2]), see(s[k - 1]), see(s[k])};
                for (At &q : a)
                    q.x = (q.x - (lo[0] + hi[0]) / 2) * scale + mx, q.y = my - (q.y - (lo[1] + hi[1]) / 2) * scale;
                const float area = (a[1].x - a[0].x) * (a[2].y - a[0].y) - (a[2].x - a[0].x) * (a[1].y - a[0].y);
                if (fabsf(area) < 1e-4f)
                    continue;
                const int x0 = std::max(0, (int)std::min({a[0].x, a[1].x, a[2].x})),
                          x1 = std::min(W * S - 1, (int)std::max({a[0].x, a[1].x, a[2].x}) + 1),
                          y0 = std::max(0, (int)std::min({a[0].y, a[1].y, a[2].y})),
                          y1 = std::min(H * S - 1, (int)std::max({a[0].y, a[1].y, a[2].y}) + 1);
                for (int y = y0; y <= y1; y++)
                    for (int x = x0; x <= x1; x++) {
                        const float w1 = ((x - a[0].x) * (a[2].y - a[0].y) - (a[2].x - a[0].x) * (y - a[0].y)) / area,
                                    w2 = ((a[1].x - a[0].x) * (y - a[0].y) - (x - a[0].x) * (a[1].y - a[0].y)) / area,
                                    w0 = 1 - w1 - w2;
                        if (w0 < 0 || w1 < 0 || w2 < 0)
                            continue;
                        const float z = w0 * a[0].z + w1 * a[1].z + w2 * a[2].z;
                        const size_t at = (size_t)y * W * S + x;
                        if (z <= depth[at])
                            continue;
                        const float u = w0 * a[0].u + w1 * a[1].u + w2 * a[2].u,
                                    v = w0 * a[0].v + w1 * a[1].v + w2 * a[2].v,
                                    light = w0 * a[0].light + w1 * a[1].light + w2 * a[2].light;
                        const u8 *c = &t.px[(((size_t)(int)floorf(v * t.h) & (t.h - 1)) * t.w +
                                             ((size_t)(int)floorf(u * t.w) & (t.w - 1))) *
                                            4];
                        if (c[3] < 128)
                            continue;
                        depth[at] = z;
                        for (int i = 0; i < 3; i++)
                            big[at * 4 + i] = (u8)std::min(255.f, c[i] * light);
                        big[at * 4 + 3] = 255;
                    }
            }
    p.w = W, p.h = H;
    p.px.resize((size_t)W * H * 4);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int sum[4] = {};
            for (int k = 0; k < S * S; k++) {
                const u8 *c = &big[(((size_t)y * S + k / S) * W * S + x * S + k % S) * 4];
                for (int i = 0; i < 4; i++)
                    sum[i] += i == 3 ? c[3] : c[i] * (c[3] / 255);
            }
            const int n = sum[3] / 255;
            for (int i = 0; i < 3; i++)
                p.px[((size_t)y * W + x) * 4 + i] = (u8)(n ? sum[i] / n : 0);
            p.px[((size_t)y * W + x) * 4 + 3] = (u8)(sum[3] / (S * S));
        }
    return pst({p});
}
Bytes g1Logo(const std::string &words, u32 rgb) {
    const int W = 256, H = 64, S = 4;
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO info = {};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), W * S, -H * S, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void *bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dc || !bmp) {
        DeleteDC(dc);
        return {};
    }
    SelectObject(dc, bmp);
    HFONT font = nullptr;
    SIZE size = {};
    for (int h = 46 * S; h > 10; h -= S) { // as large as fits
        HFONT f = CreateFontA(-h, 0, 0, 0, FW_HEAVY, TRUE, FALSE, FALSE, ANSI_CHARSET, OUT_TT_PRECIS,
                              CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Arial Black");
        SelectObject(dc, f);
        if (font)
            DeleteObject(font);
        font = f;
        GetTextExtentPoint32A(dc, words.c_str(), (int)words.size(), &size);
        if (size.cx < (W - 20) * S)
            break;
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, 0xffffff);
    const int x0 = (W * S - size.cx) / 2, y0 = (H * S - size.cy) / 2;
    TextOutA(dc, x0, y0, words.c_str(), (int)words.size());
    GdiFlush();
    std::vector<u8> ink((size_t)W * S * H * S);
    for (size_t k = 0; k < ink.size(); k++)
        ink[k] = ((const u8 *)bits)[k * 4] > 127;
    SelectObject(dc, GetStockObject(SYSTEM_FONT));
    DeleteObject(font);
    DeleteDC(dc);
    DeleteObject(bmp);
    Picture p;
    p.w = W, p.h = H;
    p.px.resize((size_t)W * H * 4);
    const int R = 6; // white edge
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int in = 0, edge = 0;
            for (int k = 0; k < S * S; k++) {
                const int u = x * S + k % S, v = y * S + k / S;
                if (ink[(size_t)v * W * S + u]) {
                    in++;
                    continue;
                }
                bool near = false;
                for (int dy = -R; dy <= R && !near; dy += 2)
                    for (int dx = -R; dx <= R && !near; dx += 2)
                        near = dx * dx + dy * dy <= R * R && u + dx >= 0 && v + dy >= 0 && u + dx < W * S &&
                               v + dy < H * S && ink[(size_t)(v + dy) * W * S + u + dx];
                edge += near;
            }
            u8 *d = &p.px[((size_t)y * W + x) * 4];
            for (int i = 0; i < 3 && in + edge; i++)
                d[i] = (u8)((in * (rgb >> (16 - i * 8) & 255) + edge * 235) / (in + edge));
            d[3] = (u8)((in + edge) * 255 / (S * S));
        }
    return pst({p});
}
Bytes g1PlantShader(const std::string &texture) {
    // exactly the settings of ATV Offroad Fury 2's own one
    return bytes("[General]\r\nTotalShaderPasses = 1\r\n\r\n[ShaderPass_1]\r\nmicroProgramName = "
                 "EcoSystemCode2D\r\ntotalTextureMaps = 1\r\n"
                 "TextureMap_1 = " +
                 texture +
                 "\r\nTextureCoordinateIndex_1 = 0\r\ninputColorA = 0\r\ninputColorB = 1\r\ninputAlphaC = 0\r\n"
                 "inputAlphaD = 1\r\nalphaTestOnOff = 1\r\nalphaReferenceValue = 16\r\nalphaBlendingOnOff = 1\r\n");
}

// ------------------------------------------------------------------ gates and racing line
bool G1Track::load(const Bytes &b) {
    // value sizes by tag (TrackType::ReadTrackFromDisk)
    static const u8 size[0x18] = {0, 4, 4, 4, 4, 4, 4, 4, 0, 12, 12, 12, 4, 4, 8, 40, 40, 0, 4, 4, 4, 4, 4, 4};
    data = b;
    float x0 = 0, z0 = 0, edge[2] = {};
    for (size_t o = 0; o < b.size();) {
        const u8 tag = b[o++];
        if (tag >= sizeof size || tag == 0 || tag == 0x11 || o + size[tag] > b.size())
            return false;
        float f[10];
        memcpy(f, &b[o], size[tag]);
        if (tag == 2)
            x0 = f[0];
        else if (tag == 3)
            z0 = f[0];
        else if (tag == 4)
            scale = f[0];
        else if (tag == 9)
            centre.push_back({x0 + f[0] * scale, z0 + f[2] * scale});
        else if (tag == 10 && !width)
            edge[0] = f[0], edge[1] = f[2];
        else if (tag == 11 && !width)
            width = hypotf(f[0] - edge[0], f[2] - edge[1]) * scale;
        else if (tag == 15 || tag == 16) {
            float *p = tag == 15 ? startPos : finishPos;
            p[0] = x0 + f[0] * scale;
            p[1] = f[1] * scale;
            p[2] = z0 + f[2] * scale;
            if (tag == 15)
                start = o, memcpy(startLook, f + 3, 12);
            else {
                memcpy(finishLook, f + 3, 12);
                finishWidth = f[9] * scale;
            }
        }
        o += size[tag];
    }
    if (start) {
        // ATV Offroad Fury puts the grid just before the finish line and does not count the first crossing; ATV Offroad Fury 2 starts past the line
        // (a camera's length, so that the gate is behind it). Supercross starts elsewhere: that stays.
        const float past = 25;
        float f[10], move = 0;
        memcpy(f, &data[start], sizeof f);
        if (finishWidth) {
            const float d = (startPos[0] - finishPos[0]) * finishLook[0] + (startPos[2] - finishPos[2]) * finishLook[2];
            const float away = hypotf(startPos[0] - finishPos[0], startPos[2] - finishPos[2]);
            if (away < 20 && d < past)
                move = past - d;
        }
        const float look[2] = {f[3], f[5]};
        f[0] += look[0] * move / scale;
        f[2] += look[1] * move / scale;
        memcpy(&data[start], f, 12);
        startPos[0] = x0 + f[0] * scale, startPos[2] = z0 + f[2] * scale;
    }
    return !centre.empty();
}
void G1Track::startHeight(float y) {
    startPos[1] = y;
    y /= scale;
    if (start)
        memcpy(&data[start + 4], &y, 4);
}
Bytes g1Map(const G1Track &t, const Bytes &like, float &left, float &bottom, float &size) {
    enum { W = 128, HEAD = 92 }; // .pst, 4 bits: {1, 0, 1 size}, 16 colours, {w, h, 0, 0}, pixels (low half first)
    if (like.size() != HEAD + W * W / 2 || t.centre.size() < 3)
        return {};
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    for (auto &p : t.centre) {
        lo[0] = std::min(lo[0], p.x), hi[0] = std::max(hi[0], p.x);
        lo[1] = std::min(lo[1], p.z), hi[1] = std::max(hi[1], p.z);
    }
    size = std::max(hi[0] - lo[0], hi[1] - lo[1]) * 1.2f;
    left = (lo[0] + hi[0] - size) / 2;
    bottom = (lo[1] + hi[1] - size) / 2;
    Bytes b(like.begin(), like.begin() + HEAD);
    b.resize(like.size());
    auto near = [](float x, float y, float ax, float ay, float bx, float by) {
        float dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy;
        float u = l > 0 ? std::clamp(((x - ax) * dx + (y - ay) * dy) / l, 0.f, 1.f) : 0;
        return hypotf(ax + dx * u - x, ay + dy * u - y);
    };
    auto px = [&](float x) {
        return (x - left) / size * W;
    };
    auto py = [&](float z) {
        return W - (z - bottom) / size * W;
    };
    for (int y = 0; y < W; y++)
        for (int x = 0; x < W; x++) {
            float d = 1e9f;
            for (size_t k = 0; k < t.centre.size(); k++) {
                auto &p = t.centre[k], &q = t.centre[(k + 1) % t.centre.size()];
                d = std::min(d, near(x + .5f, y + .5f, px(p.x), py(p.z), px(q.x), py(q.z)));
            }
            int c = d < 2.6f ? 1 : d < 5.2f ? (int)lrintf(12 * (1 - std::min(1.f, fabsf(d - 3.9f) / 1.3f))) : 0;
            if (t.finishWidth) {
                const float s = 5.5f, ex = t.finishLook[2] * s, ey = t.finishLook[0] * s, fx = px(t.finishPos[0]),
                            fy = py(t.finishPos[2]);
                if (near(x + .5f, y + .5f, fx - ex, fy - ey, fx + ex, fy + ey) < 1.3f)
                    c = 14;
            }
            b[HEAD + (y * W + x) / 2] |= (u8)(std::clamp(c, 0, 14) << ((x & 1) * 4));
        }
    return b;
}

// ------------------------------------------------------------------ terrain heights
namespace {
// LZW, most significant bit first, after a 32-bit length: codes of 9 bits and up; 0x100 end, 0x101 one more bit, 0x102 start again
Bytes unpack(const u8 *d, size_t n, size_t most) {
    Bytes out;
    size_t pos = 32;
    u32 width = 9;
    auto code = [&]() -> u32 {
        u32 v = 0;
        for (u32 k = 0; k < width; k++, pos++)
            v = v << 1 | (pos / 8 < n ? d[pos / 8] >> (7 - pos % 8) & 1 : 0);
        return pos > n * 8 + 32 ? 0x100 : v;
    };
    std::vector<std::pair<size_t, size_t>> word; // every code from 0x103 on: a piece of what was written
    for (;;) {
        width = 9;
        word.clear();
        u32 c = code();
        if (c > 0xff)
            return out;
        size_t from = out.size(), len = 1;
        out.push_back((u8)c);
        for (;;) {
            c = code();
            if (c == 0x100 || out.size() > most + 64)
                return out;
            if (c == 0x102)
                break;
            if (c == 0x101) {
                width++;
                continue;
            }
            const size_t at = out.size();
            if (c < 0x100)
                out.push_back((u8)c);
            else if (c - 0x103 < word.size())
                for (size_t k = 0; k < word[c - 0x103].second; k++)
                    out.push_back(out[word[c - 0x103].first + k]);
            else
                for (size_t k = 0; k <= len; k++) // the code being defined: the last piece and its first byte
                    out.push_back(out[from + k]);
            word.push_back({from, len + 1}); // the last piece and the byte after it
            from = at;
            len = out.size() - at;
        }
    }
}
} // namespace
bool G1Terrain::load(const Bytes &file) {
    b = file;
    leaf.clear(), block.clear(), offset.clear();
    Reader r{b};
    r.get<u32>();
    if (r.get<u32>() != 5)
        return false;
    r.get<u32>();
    cell = r.get<float>();
    const u32 levels = r.get<u32>(), tree = r.get<u32>(), n = r.get<u32>();
    r.get<u32>();
    if (!r.ok || n > 65535 || levels > 4 || cell <= 0)
        return false;
    for (u32 k = 0; k < n; k++)
        offset.push_back(r.get<u32>());
    return r.ok && walk(tree, 0, 0, levels) && !leaf.empty();
}
bool G1Terrain::walk(u32 at, u32 x, u32 z, u32 levels) {
    Reader r{b, at};
    Leaf l;
    l.blend = r.get<float>(), l.scale = r.get<float>();
    r.o += 8 + 2; // lowest, highest, a word
    l.block = r.get<u16>();
    if (!levels) {
        leaf[x << 16 | z] = l;
        return r.ok;
    }
    r.o += 4 + 64 + 4 + 1;
    r.o = r.get<u32>(); // where the 256 children's places are
    for (u32 k = 0; k < 256 && r.ok; k++)
        if (u32 c = r.get<u32>())
            if (c >= b.size() || !walk(c, x * 16 + (k & 15), z * 16 + (k >> 4), levels - 1))
                return false;
    return r.ok;
}
bool G1Terrain::height(float x, float z, float &y) {
    const float gx = x / cell, gz = z / cell;
    if (!(gx >= 0 && gz >= 0 && gx < 65536 && gz < 65536))
        return false;
    const u32 i = (u32)gx, j = (u32)gz;
    auto it = leaf.find((i >> 4) << 16 | (j >> 4));
    if (it == leaf.end() || it->second.block >= offset.size())
        return false;
    const Leaf &l = it->second;
    Block &k = block[l.block];
    if (k.h.empty()) {
        Reader r{b, offset[l.block]};
        k.base = r.get<s32>();
        const u32 packed = r.get<u32>(), size = r.get<u32>();
        if (!r.ok || size != 578 || r.o + packed > b.size())
            return false;
        Bytes d = packed < size ? unpack(&b[r.o], packed, size) : Bytes(b.begin() + r.o, b.begin() + r.o + size);
        if (d.size() < size)
            return false;
        k.h.resize(289);
        memcpy(k.h.data(), d.data(), 578);
    }
    const float u = gx - i, v = gz - j;
    auto at = [&](u32 p, u32 q) {
        return l.scale * (k.base + l.blend * ((int)k.h[(i & 15) + p + ((j & 15) + q) * 17] - k.base));
    };
    y = cell * ((at(0, 0) * (1 - u) + at(1, 0) * u) * (1 - v) + (at(0, 1) * (1 - u) + at(1, 1) * u) * v);
    return true;
}

// ------------------------------------------------------------------ waypoints, cameras
Bytes g1Waypoints(const Bytes &wpt) { // 0x18 bytes of names, count, {x, z, direction x, z} each
    Bytes b = wpt;
    b.resize(0x1c + 50 * 16);
    u32 n = 0;
    memcpy(&n, &b[0x18], 4);
    return wpt.size() >= 0x1c && n && n <= 25 && wpt.size() >= 0x1c + n * 16 ? b : Bytes();
}
Bytes g1Camera(const std::vector<G1Shot> &frames, float view) {
    Bytes b;
    put<u32>(b, 2);
    put<u32>(b, (u32)frames.size());
    put<u32>(b, 1);
    for (const G1Shot &s : frames) {
        const float *l = s.look, flat = hypotf(l[0], l[2]);
        for (int k = 0; k < 3; k++)
            put(b, l[k]);
        put(b, flat > 1e-4f ? -l[1] * l[0] / flat : 0.f); // up: at right angles to the look, no roll
        put(b, flat);
        put(b, flat > 1e-4f ? -l[1] * l[2] / flat : 1.f);
        for (int k = 0; k < 3; k++)
            put(b, s.pos[k]);
        put(b, view);
    }
    return b;
}
