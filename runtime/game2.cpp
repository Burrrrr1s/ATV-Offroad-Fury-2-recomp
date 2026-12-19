// ATV Offroad Fury 2 specifics: replacements and wraps of this game's own functions (kernel patch, disc files, widescreen,
// heap guard). The functions are found by name (info\functions.tsv); the addresses beside them are this game's.
#include "rt.h"
#include "hle_names.h"
#include "iso.h"
#include <atomic>
#include <initializer_list>

std::atomic<int> g_lastWideProj{-1000}; // widescreen, below

#define HLE(name) void H_##name(R5900 *c)
#define WRAP(name) void W_##name(R5900 *c)
// Newer libkernel start-up (called from the program's set-up at 0x363068): it installs its own syscalls and searches
// the PS2 kernel's memory for two code patterns to patch. There is no PS2 kernel in the port: nothing to find or patch.
HLE(KernelFindPatchAddress) {
    (void)c;
}

// Call a game function from a replacement: integer arguments in a0-t3; returns v0. Everything else of the caller's
// state is put back.
u32 gcall(R5900 *c, u32 fn, std::initializer_list<u32> a) {
    R5900 saved = *c;
    int k = 0;
    for (u32 v : a)
        c->r[4 + k++].sd[0] = (s32)v;
    c->r[29].sd[0] = (s32)((saved.r[29].w[0] - 0x200) & ~15u);
    c->r[31].d[0] = 0;
    rt_call_indirect(c, fn, 0);
    const u32 r = c->r[2].w[0];
    *c = saved;
    return r;
}
static float gf(u32 a) {
    const u32 v = rd32(a);
    float f;
    memcpy(&f, &v, 4);
    return f;
}
// The game moves the spot 5 feet to the side away from any rider nearer than 5 feet, until there is none. Between two riders
// that never ends and the game hangs. Here: the same, but after a few tries it keeps to one side.
WRAP(RiderPutBack) {
    const u32 self = arg(c, 0), pos = arg(c, 1), look = arg(c, 2), how = arg(c, 4);
    if ((how & 1) && pos && look) {
        float x = gf(pos), z = gf(pos + 8), dx = gf(look + 8) * 5, dz = -gf(look) * 5;
        if (!(dx * dx + dz * dz > 1)) // straight up or down
            dx = 5, dz = 0;
        bool clear = false;
        int n = 0;
        for (; !clear && n < 200; n++) {
            clear = true;
            for (u32 r = rd32(rd32(self + 0x34) + 0x34); r; r = rd32(r + 0x1e0)) {
                if (r == rd32(self + 0x30))
                    continue;
                const float ax = x - gf(r + 0x60), az = z - gf(r + 0x68);
                if (!(ax * ax + az * az < 25))
                    continue;
                clear = false;
                const float side = n >= 8 || ax * dx + az * dz > 0 ? 1.f : -1.f;
                x += dx * side, z += dz * side;
            }
        }
        if (n > 8)
            rt_log("[rider] put back between others: clear after %d tries\n", n);
        u32 v;
        memcpy(&v, &x, 4), wr32(pos, v);
        memcpy(&v, &z, 4), wr32(pos + 8, v);
        c->r[8].d[0] = how & ~1u;
    }
    O_RiderPutBack(c);
}
bool g1_track(const std::string &scn); // g1content.cpp: is this scene one of ATV Offroad Fury's?
WRAP(GridPosition) {
    const u32 self = arg(c, 0), pos = arg(c, 1), look = arg(c, 2), event = arg(c, 3), slot = arg(c, 4);
    O_GridPosition(c);
    // With a racing line the game works the places out itself and ignores the ones in the .toy file; ATV Offroad Fury's tracks want theirs.
    if (!g1_track(guest_str(rd32(rd32(0x404818) + 0x298) + 0x584)))
        return;
    const u32 given = rd32(rd32(event + 0x3c) + 0x348), place = rd32(rd32(self + 0xb8) + slot * 4 - 4),
              k = place ? place - 1 : 0; // counted from 1
    if (!given || k >= rd32(given + 0x38))
        return;
    for (int i = 0; i < 16; i += 4) {
        wr32(pos + i, rd32(rd32(given + 0x30) + k * 16 + i));
        wr32(look + i, rd32(rd32(given + 0x34) + k * 16 + i));
    }
    wr32(pos + 4, 0);
}
// The program finds its files through its own table (0x408b80), not through the disc's directories. Files served from memory
// (iso_overlay) and ATV Offroad Fury's, which are put together when they are first asked for, come first.
bool g1_provide(const std::string &name); // g1content.cpp: makes the file if it is one of ATV Offroad Fury's
void menus_provide(const std::string &name); // menus.cpp: the pages that the port changes
// char *path -> object {first sector, sectors, name[16], .. +0x24 first sector, sectors, 0, bytes}, 0: no file
WRAP(DiscFileFind) {
    std::string path = guest_str(arg(c, 0));
    for (char &ch : path)
        ch = ch == '/' ? '\\' : (char)toupper((u8)ch);
    while (!path.empty() && path[0] == '\\')
        path.erase(0, 1);
    u32 lsn = 0, size = 0;
    if (getenv("ATV_FILELOG"))
        rt_log("[file] %s%s from %08x\n", path.c_str(), iso_overlaid(path, lsn, size) ? " (ours)" : "", c->r[31].w[0]);
    g1_provide(path);
    menus_provide(path);
    if (!iso_overlaid(path, lsn, size)) {
        O_DiscFileFind(c);
        return;
    }
    const u32 o = gcall(c, 0x103e30, {0x34, 0x447328, 0x5f}); // operator new, with the game's own file and line
    if (o) {
        for (u32 k = 0; k < 0x34; k += 4)
            wr32(o + k, 0);
        const u32 n = (size + 2047) / 2048;
        wr32(o, lsn), wr32(o + 0x24, lsn);
        wr32(o + 4, n), wr32(o + 0x28, n);
        wr32(o + 0x30, size);
        const std::string base = path.substr(path.rfind('\\') + 1);
        for (u32 k = 0; k < 15 && k < base.size(); k++)
            wr8(o + 8 + k, (u8)base[k]);
    }
    ret(c, o);
}
// Plants: the box tested against the view has the model's half width in x for both directions and is centred on the trunk. ATV Offroad
// Fury's trees reach up to 1.55 times as far; a tree beside the camera then counted as not near it and was drawn without clipping
// (leaves smeared across the screen). A wider box only means a few more plants on the clipping path.
WRAP(BoxInView) {
    const u32 from = c->r[31].w[0], half = arg(c, 3);
    if (from < 0x12a1c0 || from >= 0x12aee0) {
        O_BoxInView(c);
        return;
    }
    const u32 x = rd32(half), z = rd32(half + 8);
    auto wide = [](u32 v) {
        float f;
        memcpy(&f, &v, 4);
        f *= 1.6f;
        memcpy(&v, &f, 4);
        return v;
    };
    wr32(half, wide(x)), wr32(half + 8, wide(z));
    O_BoxInView(c);
    wr32(half, x), wr32(half + 8, z);
}

// ------------------------------------------------------------------ 16:9
// Every camera's projection comes from ProjectionMatrix (0x13bdb0), called by the camera's update (0x11b070, its only caller); the screen
// and guard-band matrices are made from that one. In widescreen the horizontal term is scaled by 3/4: the game draws a
// 4/3 wider view into its 640x448 frame and gs_hw.cpp shows the frame at 16:9 (and squeezes the HUD back to 4:3 shapes).
#include "gs_hw.h"
extern int g_vblankCount;
static std::atomic<u32> g_wideEvent{0}; // the race event whose view was widened last
WRAP(ProjectionMatrix) {
    const u32 out = arg(c, 0);
    O_ProjectionMatrix(c);
    // Only on the track: the game object (0x404818) holds its race event at +0x29c while one runs. The front end's 3D views
    // (ATV & Rider Select) use the same camera and stay 4:3, so they match the pages drawn around them.
    const u32 game = rd32(0x404818);
    const u32 event = game ? rd32(game + 0x29c) : 0;
    static u32 was = ~0u;
    if (event != was)
        rt_log("[wide] race event %x (v%d)\n", was = event, g_vblankCount);
    if (window_wide() && event) {
        float f;
        u32 v = rd32(out);
        memcpy(&f, &v, 4);
        f *= 0.75f;
        memcpy(&v, &f, 4);
        wr32(out, v);
        g_lastWideProj = g_vblankCount;
        g_wideEvent = event;
    }
}
// for gs_hw.cpp: the frame it shows now holds a widened view. The camera is not worked out again while the race is paused, so
// it is the race event that counts, once a view of it was widened; the loading screen before that is a 4:3 one.
bool wide_view_now() {
    if (g_vblankCount - g_lastWideProj < 30)
        return true;
    const u32 game = rd32(0x404818), event = game ? rd32(game + 0x29c) : 0;
    return event && event == g_wideEvent;
}
// Two places work the view's edges out from the camera's angle and height/width ratio themselves, not from the matrices:
// the terrain's frustum (0x18d9e0) and the frustum of a part of the screen (0x1a3720). Without this they kept to the 4:3
// view and ground and objects at the sides of the 16:9 picture were left out. While they run, the current camera
// (*(*0x489038)) says what the widened view is: the angle whose tangent is 4/3 of the 4:3 one, the ratio 3/4 of it.
#include <cmath>
static void widened(R5900 *c, void (*run)(R5900 *)) {
    const u32 game = rd32(0x404818), holder = rd32(0x489038), cam = holder ? rd32(holder) : 0;
    if (!window_wide() || !game || !rd32(game + 0x29c) || !cam)
        return run(c);
    const u32 fov = rd32(cam + 0x1e0), ratio = rd32(cam + 0x208);
    auto put = [](u32 a, float f) {
        u32 v;
        memcpy(&v, &f, 4);
        wr32(a, v);
    };
    const double half = gf(cam + 0x1e0) * 0.5 * 0.017453292519943295;
    put(cam + 0x1e0, (float)(2 * std::atan(std::tan(half) * 4 / 3) / 0.017453292519943295));
    put(cam + 0x208, gf(cam + 0x208) * 0.75f);
    run(c);
    wr32(cam + 0x1e0, fov);
    wr32(cam + 0x208, ratio);
}
WRAP(TerrainFrustum) {
    static const bool off = getenv("ATV_NOWIDECULL") != nullptr; // development: as it was
    off ? O_TerrainFrustum(c) : widened(c, O_TerrainFrustum);
}
// A block is freed to the heap its header names. A header that names none (the block is not from a heap, or was written over)
// made the program call through address 0.
void rt_stacklog(R5900 *c, int most);
WRAP(HeapFree) {
    const u32 heap = arg(c, 0), p = arg(c, 1);
    if (heap || !p)
        return O_HeapFree(c);
    std::string s;
    for (u32 a = p - 0x90; a < p + 0x20; a += 4) {
        char b[16];
        snprintf(b, sizeof b, " %08x", rd32(a));
        s += b;
    }
    rt_log("[heap] free of %x, which no heap owns; from -0x90:%s\n", p, s.c_str());
    rt_stacklog(c, 12);
}
// The texture reader (0x15a...) reads a file's table of sizes in one of two layouts, by a flag (0x489000) that is set by
// whoever read a compressed texture's header last. A sky's panel that is not compressed (ATV Offroad Fury 2 has none; ATV Offroad Fury's skies
// are) sets nothing, so it was read by the flag the textures before it left: right in the first race, noise in every later
// one. Such a panel is read with the flag off.
WRAP(CubeLoadPanel) {
    const u32 was = rd32(0x489000);
    wr32(0x489000, 0);
    O_CubeLoadPanel(c);
    if (!rd32(0x489000))
        wr32(0x489000, was);
}
WRAP(PartFrustum) {
    static const bool off = getenv("ATV_NOWIDECULL") != nullptr;
    off ? O_PartFrustum(c) : widened(c, O_PartFrustum);
}
