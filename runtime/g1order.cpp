// ATV Offroad Fury's tracks and quads come before this game's in the menus.
// Tracks: the menus turn round in a list, so a page where any track can be chosen only has to start at ATV Offroad Fury's first one; in the
// list itself they stay behind this game's, because championships, unlocking and saves count from its start (g1save.cpp).
// Quads: they are first in the list (the page has a model for each place and turns both together). What this game knows by
// place is put right here: the four quads from the training (places 8 to 11), looking one up by its number, and place 0 as the
// quad to begin with.
#include "rt.h"
#include "hle_names.h"
#include <initializer_list>

int g1_original(int list); // g1content.cpp
int g1_quads();
u32 gcall(R5900 *c, u32 fn, std::initializer_list<u32> a); // game2.cpp
int g1_careerStep(R5900 *c, u32 picker, int way,
                  u32 from); // g1career.cpp: ATV Offroad Fury's careers in the row of championships
void g1_careerStepped(R5900 *c, u32 picker, int way, u32 from, u32 was, int step);
void g1_careerLeave(R5900 *c);
int g1_careerOut(R5900 *c, u32 profile);
void g1_careerNew(u32 profile);
#define WRAP(name) void W_##name(R5900 *c)

static u32 settings() {
    return rd32(rd32(0x404818) + 0x298);
}
static bool within(u32 at, u32 from, u32 to) {
    return at >= from && at < to;
}

// ------------------------------------------------------------------ tracks
// The object that all pages choose tracks with: +0 set of lists, +4 which of them, +8 track
enum { NEXT_TRACK = 0x2f5c30, PREV_TRACK = 0x2f5c90, LIST_OF = 0x2f65b0 };
static bool prep(u32 at) { // Race Prep, Freestyle Prep, Games Prep
    return within(at, 0x26a720, 0x26ff00);
}
static bool hall(u32 at) { // Hall Of Fame
    return within(at, 0x281ec0, 0x283650);
}
static void atFirst(R5900 *c, u32 picker) {
    if (rd8(settings() + 0x7d8)) // with other machines
        return;
    const u32 list = gcall(c, LIST_OF, {picker});
    const int own = g1_original((int)list);
    if (own > 0 && own < (int)rd32(settings() + 0xe80 + list * 0x7c))
        wr32(picker + 8, (u32)own);
}
WRAP(PickerType) { // picker a0, set of lists a1, a2: also if it is the same one
    const u32 picker = arg(c, 0), from = c->r[31].w[0];
    const bool fresh = arg(c, 2) || rd32(picker) != arg(c, 1);
    if (arg(c, 1) != 4) // not the championship page
        g1_careerLeave(c);
    O_PickerType(c);
    if ((fresh && (prep(from) || within(from, 0x2670a0, 0x2675a0))) ||
        hall(from)) // 0x2670a0: the multiplayer page before Race Prep
        atFirst(c, picker);
}
WRAP(PickerNextList) {
    const u32 picker = arg(c, 0), from = c->r[31].w[0], was = rd32(picker + 4);
    const int step = g1_careerStep(c, picker, 1, from);
    if (step == 1)
        return;
    O_PickerNextList(c);
    g1_careerStepped(c, picker, 1, from, was, step);
    if (prep(from) || hall(from))
        atFirst(c, picker);
}
WRAP(PickerPrevList) {
    const u32 picker = arg(c, 0), from = c->r[31].w[0], was = rd32(picker + 4);
    const int step = g1_careerStep(c, picker, -1, from);
    if (step == 1)
        return;
    O_PickerPrevList(c);
    g1_careerStepped(c, picker, -1, from, was, step);
    if (prep(from) || hall(from))
        atFirst(c, picker);
}
// Race Prep passes over the hidden track of a list while it is locked. It looks for it at the list's end, where ATV Offroad Fury's are.
static bool hidden(R5900 *c, u32 picker) {
    const u32 list = gcall(c, LIST_OF, {picker});
    if (list != 0 && list != 1 && list != 3 && list != 5)
        return false;
    const int own = g1_original((int)list);
    const u32 profile = rd32(settings() + 0x544), flags = profile ? rd32(profile + list * 0xc + 0x5d0) : 0;
    return own > 0 && (int)rd32(picker + 8) == own - 1 && flags && !rd8(flags + own - 1);
}
WRAP(PickerNextTrack) {
    const u32 picker = arg(c, 0), from = c->r[31].w[0];
    O_PickerNextTrack(c);
    if (prep(from) && hidden(c, picker))
        gcall(c, NEXT_TRACK, {picker});
}
WRAP(PickerPrevTrack) {
    const u32 picker = arg(c, 0), from = c->r[31].w[0];
    O_PickerPrevTrack(c);
    if (prep(from) && hidden(c, picker))
        gcall(c, PREV_TRACK, {picker});
}

// The profile's pages with tracks: where they look for the row of a track, or compare with the selected row
WRAP(PickerTrack) {
    const u32 picker = arg(c, 0), from = c->r[31].w[0];
    O_PickerTrack(c);
    for (u32 at : {0x296bc4u, 0x296d7cu, 0x296fb0u, 0x2970f0u, 0x2998c0u, 0x299968u})
        if (from == at) {
            const u32 track = c->r[2].w[0], list = gcall(c, LIST_OF, {picker});
            const int own = g1_original((int)list), count = (int)rd32(settings() + 0xe80 + list * 0x7c);
            ret(c, own > 0 && own < count ? (track + count - own) % count : track);
            return;
        }
}
// ------------------------------------------------------------------ quads
// The list: +0 count, +4 entries of 0x124 bytes (+0x104 the quad's number), +8 the place of each player
// -> place; ATV Offroad Fury's quads have the numbers of those whose settings they use, and are not meant
WRAP(QuadByNumber) {
    const int n = g1_quads();
    if (!n)
        return O_QuadByNumber(c);
    const u32 list = arg(c, 0), entries = rd32(list + 4);
    const u8 number = (u8)arg(c, 1);
    for (int k = n; k < (int)rd32(list); k++)
        if (rd8(entries + k * 0x124 + 0x104) == number)
            return ret(c, k);
    ret(c, -1);
}
WRAP(QuadSet) { // list a0, player a1, place a2
    if (within(c->r[31].w[0], 0x21ffb0, 0x2200c0) && arg(c, 2) == 0) // everybody back to the first quad
        c->r[6].sd[0] = g1_quads();
    O_QuadSet(c);
}
WRAP(QuadUnlock) { // profile a0, place a1
    if (within(c->r[31].w[0], 0x21f440, 0x21f5a0))
        c->r[5].sd[0] = arg(c, 1) + g1_quads();
    O_QuadUnlock(c);
}
WRAP(QuadFromTraining) { // list a0, player a1 -> can it only be had by finishing the training?
    const int n = g1_quads();
    const u32 at = arg(c, 0) + arg(c, 1) * 4 + 8;
    const int place = (int)rd32(at);
    if (place < n)
        return ret(c, 0);
    wr32(at, (u32)(place - n));
    O_QuadFromTraining(c);
    wr32(at, (u32)place);
}
WRAP(TrainingEnd) { // asks whether the quad at place 8 is there already
    const u32 profile = rd32(settings() + 0x544), flags = profile ? rd32(profile + 0x5c8) : 0;
    const int n = g1_quads();
    if (!n || !flags)
        return O_TrainingEnd(c);
    wr8(flags + 8, rd8(flags + 8 + n));
    O_TrainingEnd(c);
    wr8(flags + 8, 1); // ATV Offroad Fury's are always there
}
WRAP(ProfileNew) {
    const u32 profile = arg(c, 0);
    g1_careerOut(c, profile);
    g1_careerNew(profile);
    O_ProfileNew(c);
    wr8(profile + 0x693, (u8)g1_quads());
}

// ------------------------------------------------------------------ track pictures
// The menus read the next archive ahead into a buffer of 1 MB and cut off what is longer. The track pictures with ATV Offroad Fury's are
// longer: Race Prep then reads the archive itself, as it does the first time.
WRAP(PreloadFind) {
    const u32 from = c->r[31].w[0];
    O_PreloadFind(c);
    if (prep(from) && g1_original(5) > 0)
        ret(c, 0);
}