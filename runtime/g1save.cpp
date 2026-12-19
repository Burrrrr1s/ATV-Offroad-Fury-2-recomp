// ATV Offroad Fury's tracks and this game's saves. Its tracks come last in five of the game's track lists (the menus show them first:
// g1order.cpp). The saved files count on the
// lists being as long as they were, so they are written and read with the original lengths: a save made here loads in the
// unchanged game and the other way round. What belongs to ATV Offroad Fury's tracks is kept in host\game1.sav.
#include "rt.h"
#include "hle_names.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <map>
#include <vector>
namespace fs = std::filesystem;

int g1_original(int list); // g1content.cpp: the list's length without ATV Offroad Fury's tracks, -1: none there
std::string g1_scn(int list, int k); // scene name of track k (from 0) of the list

int g1_quads(); // how many of its quads are in the list, 0: none
int g1_quadPlace(); // place (from 0) of the first
int g1_quad(int place); // place in the list -> which of them, -1: none
int g1_quadFile(int k); // its number in file names
int g1_quadLike(int k); // the number of this game's quad whose settings it uses

int g1_songs(); // g1music.cpp: how many of its songs are in the jukebox
u32 g1_songsOn(R5900 *c); // which are switched on now, the first in bit 0
void g1_songsSet(R5900 *c, u32 on); // switches them

int g1_careerOut(
    R5900 *c, u32 profile); // g1career.cpp: the profile without a career of ATV Offroad Fury in it -> for g1_careerBack
void g1_careerBack(R5900 *c, int was);
void g1_careerWritten(u32 profile, const std::string &owner);
void g1_careerRead(u32 profile, const std::string &owner);
bool g1_careerKeepsLocked(R5900 *c, int list);

u32 gcall(R5900 *c, u32 fn, std::initializer_list<u32> a); // game2.cpp
#define WRAP(name) void W_##name(R5900 *c)

static const int LISTS = 16;
static u32 settings() {
    return rd32(rd32(0x404818) + 0x298);
}
static u32 countAt(int list) {
    return settings() + 0xe80 + list * 0x7c;
}
static bool single(int list) { // freestyle: one record per track; others: two
    return list == 2 || list == 3;
}
// while one of these exists the game sees its own tracks only
struct OriginalLists {
    u32 was[LISTS];
    OriginalLists() {
        for (int k = 0; k < LISTS; k++) {
            was[k] = rd32(countAt(k));
            if (g1_original(k) >= 0)
                wr32(countAt(k), g1_original(k));
        }
    }
    ~OriginalLists() {
        for (int k = 0; k < LISTS; k++)
            wr32(countAt(k), was[k]);
    }
};
// the record arrays hold every track's first record, then every track's second one: while saving, the second ones are found
// behind ATV Offroad Fury's
static struct {
    u32 arrays = 0, step = 0; // the first list's array; 0: not saving
    int full[LISTS];
} g_saving;
static u32 savedIndex(u32 array, u32 k) {
    if (!g_saving.arrays || array < g_saving.arrays || (array - g_saving.arrays) % g_saving.step)
        return k;
    const u32 list = (array - g_saving.arrays) / g_saving.step;
    if (list >= (u32)LISTS || g1_original(list) < 0 || single(list) || (int)k < g1_original(list))
        return k;
    return k + g_saving.full[list] - g1_original(list);
}
WRAP(PtrArrayAt) {
    c->r[5].sd[0] = (s32)savedIndex(arg(c, 0), arg(c, 1));
    O_PtrArrayAt(c);
}
WRAP(PtrArraySet) {
    c->r[6].sd[0] = (s32)savedIndex(arg(c, 0), arg(c, 2));
    O_PtrArraySet(c);
}

static std::map<std::string, std::vector<u8>> g_kept;
static fs::path keptFile() {
    return fs::path(g_hostDir) / "game1.sav";
}
static void loadKept() {
    static bool done = false;
    if (done)
        return;
    done = true;
    std::ifstream f(keptFile(), std::ios::binary);
    std::vector<u8> b((std::istreambuf_iterator<char>(f)), {});
    size_t o = 4;
    if (b.size() < 4 || memcmp(b.data(), "G1S1", 4))
        return;
    while (o + 4 <= b.size()) {
        const size_t name = b[o] | b[o + 1] << 8, data = b[o + 2] | b[o + 3] << 8;
        if (o + 4 + name + data > b.size())
            break;
        const u8 *p = &b[o] + 4;
        g_kept[std::string(p, p + name)] = std::vector<u8>(p + name, p + name + data);
        o += 4 + name + data;
    }
    rt_log("[g1save] %zu records\n", g_kept.size());
}
static void storeKept() {
    std::vector<u8> b = {'G', '1', 'S', '1'};
    for (const auto &r : g_kept) {
        for (size_t n : {r.first.size(), r.second.size()})
            b.push_back((u8)n), b.push_back((u8)(n >> 8));
        b.insert(b.end(), r.first.begin(), r.first.end());
        b.insert(b.end(), r.second.begin(), r.second.end());
    }
    // a new file first: a crash in between leaves the old one
    const fs::path to = keptFile(), part = to.string() + ".new";
    std::ofstream f(part, std::ios::binary);
    f.write((const char *)b.data(), (std::streamsize)b.size());
    f.close();
    std::error_code ec;
    if (f)
        fs::rename(part, to, ec);
    if (!f || ec)
        rt_log("[g1save] not written: %s\n", to.string().c_str());
}
std::vector<u8> g1_kept(const std::string &name) { // empty: none
    loadKept();
    const auto r = g_kept.find(name);
    return r == g_kept.end() ? std::vector<u8>() : r->second;
}
void g1_keep(const std::string &name, const std::vector<u8> &v) { // written with the next records; empty: none
    loadKept();
    if (v.empty())
        g_kept.erase(name);
    else
        g_kept[name] = v;
}
// ATV Offroad Fury's records of a profile or of the best times, to or from g_kept
static void records(const std::string &owner, bool out, u32 sizeTwo, u32 sizeOne) {
    loadKept();
    int had = 0, none = 0;
    for (int list = 0; list < LISTS; list++) {
        const int from = g1_original(list), n = g_saving.full[list];
        if (from < 0)
            continue;
        const u32 size = single(list) ? sizeOne : sizeTwo, data = rd32(g_saving.arrays + list * g_saving.step + 8);
        for (int k = from; k < n; k++)
            for (int half = 0; half < (single(list) ? 1 : 2); half++) {
                const u32 at = data ? rd32(data + (k + half * n) * 4) : 0;
                if (!at)
                    continue;
                const std::string name = owner + "/" + g1_scn(list, k) + "/" + std::to_string(half);
                std::vector<u8> v(size);
                if (out) {
                    for (u32 i = 0; i < size; i++)
                        v[i] = rd8(at + i);
                    g_kept[name] = v;
                    had++;
                    continue;
                }
                const auto r = g_kept.find(name);
                if (r != g_kept.end() && r->second.size() == size) {
                    v = r->second;
                    had++;
                } else {
                    none++;
                    if (owner == "best")
                        continue; // as the game made it
                    if (!single(list)) // as a new profile's (0x321e80): no best times
                        for (u32 i = 0x70; i < 0x88; i += 4)
                            v[i] = 0xff, v[i + 1] = 0xff, v[i + 2] = 0x7f, v[i + 3] = 0x7f;
                }
                for (u32 i = 0; i < size; i++)
                    wr8(at + i, v[i]);
            }
    }
    rt_log("[g1save] %s %s: %d records, %d new\n", owner.c_str(), out ? "kept" : "read", had, none);
    if (out)
        storeKept();
}
static bool any() {
    for (int k = 0; k < LISTS; k++)
        if (g1_original(k) >= 0)
            return true;
    return false;
}
static void begin(u32 arrays, u32 step) {
    for (int k = 0; k < LISTS; k++)
        g_saving.full[k] = (int)rd32(countAt(k));
    g_saving.arrays = arrays, g_saving.step = step;
}
static void unlockCounts(u32 profile, bool original) { // the saved lists of unlocked tracks have their length in front
    for (int k = 0; k < LISTS; k++)
        if (g1_original(k) >= 0)
            wr8(profile + 0x5cc + k * 0xc, (u8)(original ? g1_original(k) : g_saving.full[k]));
}
// The quads. ATV Offroad Fury's stand together (g1_quadPlace) and are always unlocked. A save has the original list's flags, and the
// chosen quad's place in it; a chosen quad of ATV Offroad Fury is kept apart.
enum { QUAD_COUNT = 0x5c4, QUAD_FLAGS = 0x5c8, QUAD_CHOSEN = 0x693 };
static void quadsOut(u32 profile) { // as the original game has them
    const int n = g1_quads(), from = g1_quadPlace();
    const u32 flags = rd32(profile + QUAD_FLAGS);
    if (!n || !flags || rd8(profile + QUAD_COUNT) <= n)
        return;
    const int rest = rd8(profile + QUAD_COUNT) - n - from;
    for (int k = 0; k < rest; k++)
        wr8(flags + from + k, rd8(flags + from + n + k));
    wr8(profile + QUAD_COUNT, (u8)(from + rest));
    const int at = (s8)rd8(profile + QUAD_CHOSEN);
    const std::string name = "profile " + guest_str(profile, 9) + "/quad";
    loadKept();
    g_kept.erase(name);
    if (g1_quad(at) >= 0)
        g_kept[name] = {(u8)g1_quad(at)};
    wr8(profile + QUAD_CHOSEN, (u8)(g1_quad(at) >= 0 ? 0 : at >= from + n ? at - n : at));
}
static void quadsIn(u32 profile, int full) { // and back, after writing or reading
    const int n = g1_quads(), from = g1_quadPlace();
    const u32 flags = rd32(profile + QUAD_FLAGS);
    if (!n || !flags || full <= n || rd8(profile + QUAD_COUNT) != full - n)
        return;
    for (int k = full - 1; k >= from; k--)
        wr8(flags + k, k < from + n ? 1 : rd8(flags + k - n));
    wr8(profile + QUAD_COUNT, (u8)full);
    const int at = (s8)rd8(profile + QUAD_CHOSEN);
    loadKept();
    const auto r = g_kept.find("profile " + guest_str(profile, 9) + "/quad");
    if (at == 0 && r != g_kept.end() && r->second.size() == 1 && r->second[0] < n)
        wr8(profile + QUAD_CHOSEN, (u8)(from + r->second[0]));
    else if (at >= from)
        wr8(profile + QUAD_CHOSEN, (u8)(at + n));
}
// the flags travel between pages and players in one word
WRAP(FlagsPack) {
    const u32 out = arg(c, 0), flags = arg(c, 1);
    const int n = g1_quads(), from = g1_quadPlace(), full = (int)arg(c, 2);
    if (!n || full <= n)
        return O_FlagsPack(c);
    u32 v = 0;
    for (int k = 0; k < full - n; k++)
        v |= (rd8(flags + (k < from ? k : k + n)) ? 1u : 0u) << k;
    wr32(out, v);
}
WRAP(FlagsUnpack) {
    const u32 v = arg(c, 0), flags = arg(c, 1);
    const int n = g1_quads(), from = g1_quadPlace(), full = (int)arg(c, 2);
    if (!n || full <= n)
        return O_FlagsUnpack(c);
    for (int k = 0; k < full; k++)
        wr8(flags + k, k >= from && k < from + n ? 1 : v >> (k < from ? k : k - n) & 1);
}
// A race loads its riders' quads by number. While it does, a player who chose one of ATV Offroad Fury's has that one's file number.
WRAP(RaceRiders) {
    const u32 s = settings();
    u32 was[4] = {}, now[4] = {};
    const u32 players = std::min<u32>(4, rd32(s + 0x10));
    if (g1_quads() && !rd8(s + 0x7d8)) // not with other machines: they have their own lists
        for (u32 p = 0; p < players; p++) {
            const int k =
                g1_quad((int)rd32(s + 0x18a4 + p * 4)); // the places chosen in the menus, whose list is gone by now
            const u32 id = s + 0x514 + p * 4;
            if (k < 0 || rd32(id) != (u32)g1_quadLike(k))
                continue;
            was[p] = rd32(id), now[p] = g1_quadFile(k);
            wr32(id, now[p]);
            rt_log("[g1] player %u rides quad %u (%u)\n", p + 1, now[p], was[p]);
        }
    if (const char *e = getenv("ATV_G1QUAD")) // development: the first player's quad, 0 and up
        if (atoi(e) < g1_quads()) {
            if (!now[0])
                was[0] = rd32(s + 0x514);
            wr32(s + 0x514, now[0] = g1_quadFile(atoi(e)));
        }
    O_RaceRiders(c);
    for (u32 p = 0; p < 4; p++)
        if (now[p] && rd32(s + 0x514 + p * 4) == now[p])
            wr32(s + 0x514 + p * 4, was[p]);
}
static std::string owner(u32 profile) {
    return "profile " + guest_str(profile, 9);
}
WRAP(ProfileWrite) {
    const u32 profile = arg(c, 0);
    if (!any())
        return O_ProfileWrite(c);
    const int career = g1_careerOut(c, profile);
    begin(profile + 0x1cc, 0x3c);
    const int quads = rd8(profile + QUAD_COUNT), chosen = rd8(profile + QUAD_CHOSEN);
    quadsOut(profile);
    unlockCounts(profile, true);
    {
        OriginalLists l;
        O_ProfileWrite(c);
    }
    unlockCounts(profile, false);
    quadsIn(profile, quads);
    wr8(profile + QUAD_CHOSEN, (u8)chosen);
    if (g1_songs()) { // ATV Offroad Fury's songs that are switched on
        const u32 on = g1_songsOn(c);
        loadKept();
        g_kept[owner(profile) + "/songs"] = {(u8)on, (u8)(on >> 8), (u8)(on >> 16), (u8)(on >> 24)};
    }
    g1_careerWritten(profile, owner(profile));
    records(owner(profile), true, 0x94, 0x28);
    g_saving.arrays = 0;
    g1_careerBack(c, career);
}
WRAP(ProfileRead) {
    const u32 profile = arg(c, 0);
    if (!any())
        return O_ProfileRead(c);
    const int career = g1_careerOut(c, profile);
    begin(profile + 0x1cc, 0x3c);
    const int quads = rd8(profile + QUAD_COUNT);
    {
        OriginalLists l;
        O_ProfileRead(c);
    }
    unlockCounts(profile, false);
    quadsIn(profile, quads);
    if (g1_songs()) {
        loadKept();
        const auto r = g_kept.find(owner(profile) + "/songs");
        const bool had = r != g_kept.end() && r->second.size() == 4;
        g1_songsSet(c,
                    had ? r->second[0] | r->second[1] << 8 | r->second[2] << 16 | (u32)r->second[3] << 24 : 0xffffffff);
    }
    g1_careerRead(profile, owner(profile));
    records(owner(profile), false, 0x94, 0x28);
    g_saving.arrays = 0;
    g1_careerBack(c, career);
}
WRAP(RecordsWrite) {
    const u32 best = arg(c, 0);
    if (!any())
        return O_RecordsWrite(c);
    begin(best + 0x54, 0x18);
    {
        OriginalLists l;
        O_RecordsWrite(c);
    }
    records("best", true, 0xa4, 0x90);
    g_saving.arrays = 0;
}
WRAP(RecordsRead) {
    const u32 best = arg(c, 0);
    if (!any())
        return O_RecordsRead(c);
    begin(best + 0x54, 0x18);
    {
        OriginalLists l;
        O_RecordsRead(c);
    }
    records("best", false, 0xa4, 0x90);
    g_saving.arrays = 0;
}

// Unlocking. A track also opens its place in the multiplayer lists, which have no places for ATV Offroad Fury's; and "the last track" of
// a list, the hidden one, is still this game's own last one.
WRAP(TrackUnlock) {
    const int list = (int)arg(c, 1), k = (int)arg(c, 2);
    if (list < 0 || list >= LISTS || g1_original(list) < 0)
        return O_TrackUnlock(c);
    if (g1_careerKeepsLocked(c, list))
        return;
    if (k >= g1_original(list)) {
        const u32 flags = rd32(arg(c, 0) + list * 0xc + 0x5d0);
        if (flags && k < (int)rd32(countAt(list)))
            wr8(flags + k, 1);
        return;
    }
    OriginalLists l;
    O_TrackUnlock(c);
}
WRAP(UnlockAllTracks) {
    OriginalLists l;
    O_UnlockAllTracks(c);
}
WRAP(UnlockLastTracks) {
    OriginalLists l;
    O_UnlockLastTracks(c);
}
// The medals count the goals met on this game's six tracks; ATV Offroad Fury's only keep their own.
WRAP(StuntGoalMet) {
    const u32 s = settings(), list = rd32(s + 8), k = rd32(s + 0x188c), goal = arg(c, 2);
    if (list < (u32)LISTS && g1_original(list) >= 0 && (int)k >= g1_original(list)) {
        const u32 array = rd32(arg(c, 0) + list * 0x3c + 0x1cc + 8),
                  at = array && k < rd32(countAt(list)) ? rd32(array + k * 4) : 0;
        if (at)
            wr32(at, rd32(at) | goal);
        return ret(c, 0);
    }
    O_StuntGoalMet(c);
}
WRAP(StuntGoalsClear) {
    OriginalLists l;
    O_StuntGoalsClear(c);
}
// Ghosts on the memory card say in one byte which track they are from: track 0..15, list 0..15. Higher tracks become unused
// places of the training list (13), which has one track.
WRAP(GhostCode) {
    const u32 k = arg(c, 0), list = arg(c, 1);
    if (k >= 16 && k < 20 && (list == 5 || list == 0 || list == 6)) {
        c->r[4].sd[0] = 1 + (k - 16) + (list == 5 ? 0 : list == 0 ? 4 : 8);
        c->r[5].sd[0] = 13;
    }
    O_GhostCode(c);
}
WRAP(GhostDecode) {
    const u32 track = arg(c, 1), list = arg(c, 2);
    O_GhostDecode(c);
    u32 k = rd32(track), l = rd32(list);
    if (l == 13 && k >= 1 && k < 13) {
        l = k < 5 ? 5 : k < 9 ? 0 : 6;
        k = 16 + (k - 1) % 4;
        wr32(list, l), wr32(track, k);
    }
    if (k >= rd32(countAt(l))) // one of ATV Offroad Fury's, and its disc is not there
        wr32(track, 0);
}
// The championship page shows the last freestyle event, the hidden track, in its own way.
WRAP(CareerTrack) {
    OriginalLists l;
    O_CareerTrack(c);
}
WRAP(CareerGoals) {
    OriginalLists l;
    O_CareerGoals(c);
}
// The profile's pages with one row for each track of a list (records; tracks to buy). ATV Offroad Fury's tracks have the first rows
// (g1content.cpp makes them), so the page starts at the first of those; g1order.cpp's PickerTrack turns track numbers into rows.
// The hidden track of a list is then in the last row, where the page looks for it, but the page asks the last track in the list,
// one of ATV Offroad Fury's, whether it is there already.
WRAP(TrackShopList) {
    const u32 menu = arg(c, 0), picker = rd32(rd32(0x404818) + 0x2c8);
    const u32 list = gcall(c, 0x2f65b0, {picker}), count = list < (u32)LISTS ? rd32(countAt(list)) : 0;
    const int own = list < (u32)LISTS ? g1_original(list) : -1;
    if (const char *e = getenv("ATV_TEST") ? getenv("ATV_POINTS") : nullptr) // development: profile points to spend
        wr32(rd32(rd32(menu + 0x55c) + 0x544) + 0x6bc, (u32)atoi(e));
    if (own <= 0 || own >= (int)count)
        return O_TrackShopList(c);
    const bool buy = rd8(rd32(rd32(menu + 0x234) + 0x30) + 0x17d) == 2,
               last = list == 0 || list == 1 || list == 3 || list == 5;
    const u32 flags = rd32(rd32(rd32(menu + 0x55c) + 0x544) + list * 0xc + 0x5d0), flag = flags ? flags + own - 1 : 0;
    const bool locked = last && flag && !rd8(flag);
    if (buy && locked)
        wr8(flag, 1); // not offered
    wr32(picker + 8, (u32)own);
    O_TrackShopList(c);
    if (buy && locked)
        wr8(flag, 0);
    if (last && (buy || locked)) { // the page has shown the last row again
        const u32 text = gcall(c, 0x234210, {menu, 1, count, 1});
        if (text)
            gcall(c, rd32(rd32(text + 8) + 0x8c), {text});
    }
}