// ATV Offroad Fury's Pro-Career as two more championships: its eleven Nationals and its seven Supercross tracks, in its order.
// This game keeps a championship for each track list and difficulty: rounds done, the five riders' points, trophies (in the
// profile, 0x3c bytes a list), how many rounds it has (table 0x4100f0) and its name (the list's). Round r is on track r of the
// list. ATV Offroad Fury's tracks are the last ones of the lists of the amateur nationals and the amateur supercross, so while one of the
// two careers is chosen that list's championship is exchanged for the career's: its own progress, 11 or 7 rounds, its name, and
// round r on ATV Offroad Fury's track r. The profile is saved without it (g1save.cpp); the careers' progress is in host\game1.sav.
// Rules are this game's: five riders, its points, its points needed to go on.
#include "rt.h"
#include "hle_names.h"
#include <cstring>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

int g1_original(int list); // g1content.cpp
u32 gcall(R5900 *c, u32 fn, std::initializer_list<u32> a); // game2.cpp
std::vector<u8> g1_kept(const std::string &name); // g1save.cpp
void g1_keep(const std::string &name, const std::vector<u8> &v);
#define WRAP(name) void W_##name(R5900 *c)

static const struct {
    int list, rounds;
    const char *name;
} CAREER[2] = {{5, 11, "Pro-Career Nationals"}, {6, 7, "Pro-Career Supercross"}};
enum { RAW = 0x1c, NAME = 0x40, STATE = RAW + 10 };
enum { COUNTS = 0x4100f0, PICKER_TYPE = 0x2f58d0, LIST_OF = 0x2f65b0, CHAMPIONSHIPS = 4 };

static u32 settings() {
    return rd32(rd32(0x404818) + 0x298);
}
static u32 thePicker() {
    return rd32(rd32(0x404818) + 0x2c8);
}
static u32 listAt(int list) {
    return settings() + 0xe30 + list * 0x7c;
}
static bool within(u32 at, u32 from, u32 to) {
    return at >= from && at < to;
}
// are ATV Offroad Fury's tracks there, as many as its career has?
static bool there() {
    if (rd8(settings() + 0x7d8)) // with other machines
        return false;
    for (const auto &k : CAREER) {
        const int own = g1_original(k.list);
        if (own <= 0 || (int)rd32(listAt(k.list) + 0x50) - own != k.rounds)
            return false;
    }
    return true;
}

struct Progress { // of one career: the profile's bytes from +0x1ec of the list, then the points of both difficulties
    bool has = false;
    u8 b[STATE] = {};
};
struct Real { // what the career stands in for
    u8 b[STATE], open[2], name[NAME];
    u32 counts[2];
};
static std::map<u32, Progress[2]> g_progress; // by profile
static int g_on = 0; // 1, 2: that career is in the place of its list's championship
static u32 g_profile = 0; // whose
static Real g_real;
static bool g_fresh = true; // the championship page is entered from the menus

static void bytes(u32 profile, int list, u8 *b, bool out) {
    const u32 at = profile + list * 0x3c;
    for (int i = 0; i < RAW; i++)
        out ? (void)(b[i] = rd8(at + 0x1ec + i)) : wr8(at + 0x1ec + i, b[i]);
    for (int d = 0; d < 2; d++) {
        const u32 points = rd32(at + 0x1e4 + d * 4);
        for (int i = 0; points && i < 5; i++)
            out ? (void)(b[RAW + d * 5 + i] = rd8(points + i)) : wr8(points + i, b[RAW + d * 5 + i]);
    }
}
static void leave(R5900 *) {
    if (!g_on)
        return;
    const auto &k = CAREER[g_on - 1];
    Progress &p = g_progress[g_profile][g_on - 1];
    bytes(g_profile, k.list, p.b, true);
    p.has = true;
    bytes(g_profile, k.list, g_real.b, false);
    for (int d = 0; d < 2; d++) {
        wr8(g_profile + k.list * 0xc + 0x5d4 + d, g_real.open[d]);
        wr32(COUNTS + k.list * 8 + d * 4, g_real.counts[d]);
    }
    for (int i = 0; i < NAME; i++)
        wr8(listAt(k.list) + i, g_real.name[i]);
    g_on = 0;
}
static void enter(R5900 *c, int which) {
    leave(c);
    const u32 profile = rd32(settings() + 0x544);
    if (!profile || which < 1 || which > 2)
        return;
    const auto &k = CAREER[which - 1];
    bytes(profile, k.list, g_real.b, true);
    for (int d = 0; d < 2; d++) {
        g_real.open[d] = rd8(profile + k.list * 0xc + 0x5d4 + d);
        g_real.counts[d] = rd32(COUNTS + k.list * 8 + d * 4);
        wr8(profile + k.list * 0xc + 0x5d4 + d, 1);
        wr32(COUNTS + k.list * 8 + d * 4, (u32)k.rounds);
    }
    for (int i = 0; i < NAME; i++)
        g_real.name[i] = rd8(listAt(k.list) + i);
    for (int i = 0; i < NAME; i++)
        wr8(listAt(k.list) + i, i < (int)strlen(k.name) ? (u8)k.name[i] : 0);
    g_on = which, g_profile = profile;
    Progress &p = g_progress[profile][which - 1];
    if (p.has)
        bytes(profile, k.list, p.b, false);
    else { // not begun: as the list's own, without its progress
        for (u32 d = 1; d <= 2; d++)
            gcall(c, 0x322f70, {profile, (u32)k.list, d});
        wr8(profile + k.list * 0x3c + 0x204, 0);
        wr8(profile + k.list * 0x3c + 0x205, 0);
    }
}
static void choose(R5900 *c, u32 picker, int which) {
    const u32 set = rd32(picker), lists = rd32(picker + (set + 9) * 4), n = rd32(picker + (set + 0x11) * 4);
    for (u32 i = 0; i < n; i++)
        if (rd32(lists + i * 4) == (u32)CAREER[which - 1].list) {
            wr32(picker + 4, i);
            wr32(picker + 8, 0);
            wr32(picker + 12, 0);
            enter(c, which);
            return;
        }
    leave(c);
}

// ------------------------------------------------------------------ for g1save.cpp and g1order.cpp
// The profile is written, read or made new: without the career in it. -> what to give g1_careerBack
int g1_careerOut(R5900 *c, u32 profile) {
    const int was = g_on && profile == g_profile ? g_on : 0;
    if (was)
        leave(c);
    return was;
}
void g1_careerBack(R5900 *c, int was) {
    if (was && there())
        enter(c, was);
}
void g1_careerWritten(u32 profile, const std::string &owner) {
    const auto p = g_progress.find(profile);
    for (int k = 0; k < 2; k++)
        if (p != g_progress.end() && p->second[k].has)
            g1_keep(owner + "/career" + std::to_string(k + 1), std::vector<u8>(p->second[k].b, p->second[k].b + STATE));
        else
            g1_keep(owner + "/career" + std::to_string(k + 1), {});
}
void g1_careerRead(u32 profile, const std::string &owner) {
    for (int k = 0; k < 2; k++) {
        const std::vector<u8> v = g1_kept(owner + "/career" + std::to_string(k + 1));
        Progress &p = g_progress[profile][k];
        p.has = v.size() == STATE;
        if (p.has)
            memcpy(p.b, v.data(), STATE);
    }
}
void g1_careerNew(u32 profile) {
    g_progress.erase(profile);
}
// another page takes the track picker
void g1_careerLeave(R5900 *c) {
    if (g_on)
        rt_log("[career] left (from %x)\n", c->r[31].w[0]);
    leave(c);
    g_fresh = true;
}
// While a round of a career is counted, the track with the round's number is not unlocked: that is one of this game's.
bool g1_careerKeepsLocked(R5900 *c, int list) {
    return g_on && CAREER[g_on - 1].list == list && within(c->r[31].w[0], 0x3222b0, 0x322440);
}
// The championship page's row of championships: the two careers come first, before this game's.
// -> 1: done; 0: the game's own step, then g1_careerStepped
static bool page(u32 from) {
    return within(from, 0x267ca0, 0x2683b0);
}
int g1_careerStep(R5900 *c, u32 picker, int way, u32 from) {
    if (!page(from) || rd32(picker) != CHAMPIONSHIPS || !there())
        return 0;
    if (g_on == (way > 0 ? 1 : 2)) {
        choose(c, picker, way > 0 ? 2 : 1);
        return 1;
    }
    if (g_on) { // on to this game's first one, or back to its last one
        leave(c);
        const u32 n = rd32(picker + (CHAMPIONSHIPS + 0x11) * 4);
        wr32(picker + 4, way > 0 ? n - 1 : 0);
        return 2;
    }
    return 0;
}
void g1_careerStepped(R5900 *c, u32 picker, int way, u32 from, u32 was, int step) {
    if (step || !page(from) || rd32(picker) != CHAMPIONSHIPS || !there())
        return;
    const u32 now = rd32(picker + 4);
    if (way > 0 ? now <= was : now >= was) // round the end
        choose(c, picker, way > 0 ? 1 : 2);
}

// ------------------------------------------------------------------ the game's side
// development: ATV_CAREERSTEP=n counts n rounds as won, as the end of a race does (0x2fda80)
static void rounds(R5900 *c, int n) {
    const auto &k = CAREER[g_on - 1];
    const u32 profile = g_profile, list = (u32)k.list, hard = rd32(thePicker() + 0x18) == 2 ? 2 : 1,
              points = c->r[29].w[0] - 0x100;
    static const u32 GIVEN[5] = {6, 4, 3, 2, 1};
    for (int i = 0; i < 5; i++)
        wr32(points + i * 4, GIVEN[i]);
    for (int r = 0; r < n; r++) {
        if (!gcall(c, 0x322c60, {profile, list, hard, points}))
            break;
        gcall(c, 0x3222b0, {profile, list, hard, points});
        const u32 trophy = gcall(c, 0x322440, {profile, list, hard}) & 0xff;
        if (trophy && trophy != 8)
            gcall(c, 0x322650, {profile, trophy, list, hard});
        rt_log("[career] round counted: %u done, %u points, trophy %u\n", rd8(profile + list * 0x3c + 0x1eb + hard),
               rd8(rd32(profile + list * 0x3c + 0x1e0 + hard * 4)), trophy);
    }
}
WRAP(CareerOpen) { // the championship page is shown
    const u32 picker = thePicker();
    if (!there()) {
        leave(c);
        return O_CareerOpen(c);
    }
    gcall(c, PICKER_TYPE, {picker, CHAMPIONSHIPS, 0});
    if (g_fresh)
        choose(c, picker, 1);
    else if (g_on)
        choose(c, picker, g_on);
    g_fresh = false;
    if (const char *e = getenv("ATV_TEST") ? getenv("ATV_CAREERSTEP") : nullptr) {
        static bool done = false;
        if (g_on && !done)
            rounds(c, atoi(e));
        done = true;
    }
    rt_log("[career] page: %s\n", g_on ? CAREER[g_on - 1].name : "this game's");
    O_CareerOpen(c);
}
WRAP(CareerInput) { // page a0, pad a1, button a2
    const u32 page = arg(c, 0);
    const bool back = arg(c, 1) == 0 && arg(c, 2) == 0x29 && !rd32(page + 0x550) &&
                      gcall(c, 0x234110, {page, 0}) != rd32(page + 0x248);
    O_CareerInput(c);
    if (back) // to the menu
        g1_careerLeave(c);
}
// The track of a round: ATV Offroad Fury's come after this game's in the list.
WRAP(PickerSetTrack) { // picker a0, track a1
    const u32 from = c->r[31].w[0];
    if (g_on && gcall(c, LIST_OF, {arg(c, 0)}) == (u32)CAREER[g_on - 1].list &&
        (within(from, 0x269c40, 0x26a010) || within(from, 0x277560, 0x277950) || within(from, 0x289d50, 0x28a150)))
        c->r[5].sd[0] = (s32)(arg(c, 1) + (u32)g1_original(CAREER[g_on - 1].list));
    O_PickerSetTrack(c);
}
// A trophy of a career: the prize, but not what a trophy of the list's own championship unlocks.
WRAP(TrophyWon) { // profile a0, trophy a1 (1 gold, 2 silver, 4 bronze, 8 none), list a2, difficulty a3
    const u32 profile = arg(c, 0), trophy = arg(c, 1), list = arg(c, 2), hard = arg(c, 3) == 2;
    if (!g_on || CAREER[g_on - 1].list != (int)list)
        return O_TrophyWon(c);
    if (trophy == 8)
        return;
    const u32 at = profile + list * 0x3c + 0x204 + hard;
    if (!(rd8(at) & trophy))
        gcall(c, 0x323440,
              {profile,
               rd32((hard ? 0x40ff7c : 0x40ff70) +
                    (trophy == 4   ? 8
                     : trophy == 2 ? 4
                                   : 0) +
                    list * 0x18),
               rd32(settings() + 0x514)});
    wr8(at, (u8)(rd8(at) | trophy));
    rt_log("[career] %s: trophy %u\n", CAREER[g_on - 1].name, trophy);
}
// The loading screen looks the track's name up in the event's list of rounds, by the track's number.
WRAP(LoadingText) {
    const u32 s = settings(), track = rd32(s + 0x188c);
    const int own = g_on ? g1_original(CAREER[g_on - 1].list) : 0;
    if (!g_on || rd32(s + 8) != (u32)CAREER[g_on - 1].list || (int)track < own)
        return O_LoadingText(c);
    wr32(s + 0x188c, track - (u32)own);
    O_LoadingText(c);
    wr32(s + 0x188c, track);
}
