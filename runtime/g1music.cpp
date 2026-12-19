// ATV Offroad Fury's music in this game's jukebox. ATV Offroad Fury has each song as two files, left and right (res\songNN.l, .r: a 0x30-byte
// header, then 16-byte sound blocks). This game wants one file: a 2048-byte header, then a left and a right block in turn. The
// blocks themselves are the same, so the file is put together from ATV Offroad Fury's disc as it is read; nothing is converted or kept.
// The songs come first in the list (audio\music.pb), and are added to the two lists of streamed files (audio\streams.txt: the
// names; audio\streams.juk: length and pitch, in the same order).
// Which songs are switched on travels through the game in one 32-bit word, the last song in bit 0: this game's 21 keep their
// bits, so a save is as the unchanged game's; ATV Offroad Fury's are kept apart (g1save.cpp).
#include "rt.h"
#include "hle_names.h"
#include "iso.h"
#include "resfile.h"
#include <initializer_list>

Iso *g1_iso(); // g1content.cpp: ATV Offroad Fury's disc, or null
u32 gcall(R5900 *c, u32 fn, std::initializer_list<u32> a); // game2.cpp
#define WRAP(name) void W_##name(R5900 *c)

struct Song {
    u32 left = 0, right = 0, blocks = 0, rate = 0; // first sectors of the two files
    std::string title, artist;
    bool techno = false;
};
static std::vector<Song> g_songs;
static u32 g_on = 0xffffffff; // ATV Offroad Fury's songs that are switched on, the first in bit 0

// the names in the files' headers, and what is known of them; a song that is not here is called by its header's name
static const struct {
    const char *name, *title, *artist;
    bool techno;
} KNOWN[] = {
    {"apm paranoia", "Paranoia", nullptr, false},  {"jerrywasaraceca", "Jerry Was A Race Car Driver", "Primus", false},
    {"yo% 21future", "Yo! Future", nullptr, true}, {"thembones", "Them Bones", "Alice In Chains", false},
    {"fishbowl", "Fishbowl", nullptr, false},      {"stopandpanic", "Stop And Panic", "Cirrus", true},
    {"crumble", "Crumble", "Ultraspank", false},   {"spoonman", "Spoonman", "Soundgarden", false},
    {"click", "Click", "Ultraspank", false},       {"scarecrow", "Scarecrow", nullptr, false},
    {"atlanta", "Atlanta", nullptr, false},        {"mephisto", "Mephisto", "Strung Out", false},
    {"crush", "Crush", "Anthrax", false},          {"denial", "Denial", "Sevendust", false},
    {"isolate", "Isolate", "Bender", false},       {"superfly", "Superfly", "Bender", false}};
static const char *const NO_ARTIST = "ATV Offroad Fury";

static u32 be32(const u8 *p) {
    return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}
static std::string fileName(int k) {
    char b[40];
    snprintf(b, sizeof b, "g1song%02d.vag", k + 1);
    return b;
}
// bytes of one channel's file from `from` on, which need not start at a sector
static bool channel(Iso &d, u32 lsn, u32 from, u32 n, u8 *dst) {
    const u32 first = from / 2048, sectors = (from + n + 2047) / 2048 - first;
    std::vector<u8> b(sectors * 2048);
    if (!d.read(lsn + first, sectors, b.data()))
        return false;
    memcpy(dst, &b[from - first * 2048], n);
    return true;
}
static void make(const Song &s, u32 at, u32 bytes, u8 *dst) { // sectors of the file this game reads
    Iso *d = g1_iso();
    memset(dst, 0, bytes);
    if (!d)
        return;
    u32 done = 0;
    if (at < 2048) { // the header: bytes of one channel, and the rate
        const u32 size = s.blocks * 16 + 16, v[2] = {size, s.rate};
        u8 h[2048] = {};
        for (int k = 0; k < 2; k++)
            for (int i = 0; i < 4; i++)
                h[0xc + k * 4 + i] = (u8)(v[k] >> (24 - i * 8));
        done = std::min(bytes, 2048 - at);
        memcpy(dst, h + at, done);
    }
    if (done == bytes)
        return;
    const u32 from = (at + done - 2048) / 32, n = std::min((bytes - done) / 32, s.blocks > from ? s.blocks - from : 0);
    std::vector<u8> l(n * 16), r(n * 16);
    if (!n || !channel(*d, s.left, 0x30 + from * 16, n * 16, l.data()) ||
        !channel(*d, s.right, 0x30 + from * 16, n * 16, r.data()))
        return;
    for (u32 k = 0; k < n; k++) {
        memcpy(dst + done + k * 32, &l[k * 16], 16);
        memcpy(dst + done + k * 32 + 16, &r[k * 16], 16);
    }
}

static std::string text(const std::vector<u8> &b) {
    return std::string(b.begin(), b.end());
}
static bool swapOnce(std::string &s, const std::string &from, const std::string &to) {
    const size_t at = s.find(from);
    if (at == std::string::npos)
        return false;
    s.replace(at, from.size(), to);
    return true;
}
static int number(const std::string &s, const std::string &key) { // "key=12" or "key = 12"; -1: not there
    size_t at = s.find(key);
    if (at == std::string::npos)
        return -1;
    at += key.size();
    while (at < s.size() && (s[at] == ' ' || s[at] == '='))
        at++;
    return atoi(s.c_str() + at);
}
bool iso_find(const std::string &name, u32 &lsn, u32 &size); // iso.cpp
bool iso_read(u32 lsn, u32 sectors, u8 *dst);
// a file as the game would get it now: g1content.cpp has put its own things into the same archive
static std::vector<u8> current(const char *name) {
    u32 lsn = 0, size = 0;
    std::vector<u8> b;
    if (!iso_find(name, lsn, size))
        return b;
    b.resize((size + 2047) / 2048 * 2048);
    b.resize(iso_read(lsn, (u32)(b.size() / 2048), b.data()) ? size : 0);
    return b;
}
// the three lists, with ATV Offroad Fury's songs
static bool lists() {
    // the three are in the archives that the program reads when it starts
    static const char *const ARCHIVES[] = {"STARTAPP.RES", "STRTUI1A.RES", "STRTUI1B.RES", "STRTUI2.RES",
                                           "STARTEVT.RES"};
    static const char *const WANT[3] = {"audio\\streams.txt", "audio\\streams.juk", "audio\\music.pb"};
    enum { ARCHIVE_COUNT = 5 };
    static ResFile res[ARCHIVE_COUNT]; // static: big, and only made once
    ResEntry *entry[3] = {};
    int in[3] = {-1, -1, -1};
    for (int a = 0; a < ARCHIVE_COUNT; a++) {
        if (!res[a].load(current(ARCHIVES[a])))
            continue;
        for (int w = 0; w < 3; w++)
            if (!entry[w] && (entry[w] = res[a].find(WANT[w])))
                in[w] = a;
    }
    if (!entry[0] || !entry[1] || !entry[2])
        return false;
    std::string names = text(entry[0]->data), juk = text(entry[1]->data), pb = text(entry[2]->data);
    for (std::string *t : {&names, &juk, &pb}) // entries are padded with zeros to whole blocks
        t->resize(strnlen(t->c_str(), t->size()));
    const int streams = number(juk, "NumberOfSongs"), songs = number(pb, "NumberOfSongs"),
              artists = number(pb, "NumberOfArtists"), n = (int)g_songs.size();
    if (names.empty() || streams <= 0 || songs <= 0 || artists <= 0 || songs + n > 64)
        return false;
    auto fmt = [](const char *f, auto... a) {
        char b[300];
        snprintf(b, sizeof b, f, a...);
        return std::string(b);
    };
    while (!names.empty() && (names.back() == '\n' || names.back() == '\r' || names.back() == ' ' || !names.back()))
        names.pop_back();
    while (!juk.empty() && (juk.back() == '\n' || juk.back() == '\r' || juk.back() == ' ' || !juk.back()))
        juk.pop_back();
    juk += "\r\n";
    if (!swapOnce(juk, fmt("NumberOfSongs = %d", streams), fmt("NumberOfSongs = %d", streams + n)))
        return false;
    for (int k = 0; k < n; k++) {
        const Song &s = g_songs[k];
        const u32 size = s.blocks * 16 + 16;
        names += "\r\nMusic\\" + fileName(k);
        juk += fmt(
            "\r\n[Song %d]\r\nFilename = Music\\%s\r\nSampleRate = %u\r\nSize = %u\r\nDuration = %f\r\nPitch = %u\r\n",
            streams + k + 1, fileName(k).c_str(), s.rate, size, s.blocks * 28.0 / s.rate, (s.rate << 12) / 48000);
    }
    names += "\r\n";
    // the song list: this game's songs move up by n, the new artists follow the old
    for (int k = songs; k >= 1; k--)
        if (!swapOnce(pb, fmt("[Song %d]", k), fmt("[Song %d]", k + n)))
            return false;
    std::vector<std::string> added;
    std::string first;
    for (int k = 0; k < n; k++) {
        const Song &s = g_songs[k];
        size_t a = 0;
        while (a < added.size() && added[a] != s.artist)
            a++;
        if (a == added.size())
            added.push_back(s.artist);
        first += fmt("[Song %d]\r\nFilename=Music\\%s\r\nTitle=\"%s\"\r\nArtist=%d\r\nGenre=%d\r\nLocked=0\r\n\r\n",
                     k + 1, fileName(k).c_str(), s.title.c_str(), artists + (int)a + 1, s.techno ? 4 : 2);
    }
    std::string more;
    for (size_t a = 0; a < added.size(); a++)
        more += fmt("Artist%d=\"%s\"\r\n", artists + (int)a + 1, added[a].c_str());
    const size_t last = pb.find(fmt("Artist%d=", artists)),
                 end = last == std::string::npos ? last : pb.find('\n', last);
    if (end == std::string::npos || number(pb, "NumberOfGenres") < 4)
        return false;
    pb.insert(end + 1, more);
    if (!swapOnce(pb, fmt("NumberOfSongs=%d", songs), fmt("NumberOfSongs=%d", songs + n)) ||
        !swapOnce(pb, fmt("NumberOfArtists=%d", artists), fmt("NumberOfArtists=%d", artists + (int)added.size())) ||
        !swapOnce(pb, fmt("[Song %d]", n + 1), first + fmt("[Song %d]", n + 1)))
        return false;
    const std::string *now[3] = {&names, &juk, &pb};
    for (int w = 0; w < 3; w++)
        entry[w]->data.assign(now[w]->begin(), now[w]->end());
    for (int a = 0; a < ARCHIVE_COUNT; a++)
        if (in[0] == a || in[1] == a || in[2] == a)
            iso_overlay(ARCHIVES[a], res[a].save());
    return true;
}
void g1_music() { // once, at the start, when ATV Offroad Fury's disc is there
    Iso *d = g1_iso();
    if (!d || getenv("ATV_NOG1MUSIC"))
        return;
    for (int k = 1; k <= 32; k++) {
        char name[40];
        u32 sizeL = 0, sizeR = 0;
        u8 head[2048];
        Song s;
        snprintf(name, sizeof name, "res\\song%02d.l", k);
        if (!d->find(name, s.left, sizeL))
            break;
        name[strlen(name) - 1] = 'r';
        if (!d->find(name, s.right, sizeR) || std::min(sizeL, sizeR) < 0x1000 || !d->read(s.left, 1, head) ||
            memcmp(head, "VAGp", 4))
            break;
        s.blocks = (std::min(sizeL, sizeR) - 0x30) / 16;
        s.rate = be32(head + 0x10);
        if (s.rate < 8000 || s.rate > 48000)
            break;
        std::string n((const char *)head + 0x20, strnlen((const char *)head + 0x20, 16));
        s.title = n, s.artist = NO_ARTIST;
        for (const auto &e : KNOWN) // the name ends in the channel's letter, where it is not cut off
            if (!strcasecmp(n.c_str(), e.name) || !strcasecmp(n.c_str(), (std::string(e.name) + "l").c_str())) {
                s.title = e.title, s.techno = e.techno;
                if (e.artist)
                    s.artist = e.artist;
            }
        for (char &ch : s.title)
            if (ch == '"' || (u8)ch < 0x20)
                ch = ' ';
        g_songs.push_back(s);
    }
    if (g_songs.empty() || !lists()) {
        rt_log("[g1] music: %s\n",
               g_songs.empty() ? "no songs on the disc" : "this game's lists are not as expected, left as they are");
        g_songs.clear();
        return;
    }
    for (size_t k = 0; k < g_songs.size(); k++) {
        const Song s = g_songs[k];
        iso_overlay_made("AUDIO\\MUSIC\\" + fileName((int)k), 2048 + s.blocks * 32,
                         [s](u32 at, u32 bytes, u8 *dst) { make(s, at, bytes, dst); });
    }
    rt_log("[g1] music: %zu songs in the jukebox\n", g_songs.size());
}
int g1_songs() {
    return (int)g_songs.size();
}
static u32 jukebox() {
    return rd32(rd32(0x404818) + 0x2e0);
}
u32 g1_songsOn(R5900 *c) { // as they are now
    const u32 j = jukebox(), list = j ? rd32(j + 0x5c) : 0;
    if (!list || (int)rd32(j + 100) < g1_songs())
        return g_on;
    u32 v = 0;
    for (int k = 0; k < g1_songs(); k++)
        v |= (rd8(rd32(list + k * 4) + 0x14) & 1u) << k;
    return g_on = v;
}
void g1_songsSet(R5900 *c, u32 on) { // a profile's that was just read: the game has switched its own songs by then
    g_on = on;
    const u32 j = jukebox();
    if (!j || !rd32(j + 0x5c) || (int)rd32(j + 100) < g1_songs())
        return;
    for (int k = 0; k < g1_songs(); k++)
        gcall(c, on >> k & 1 ? 0x2f89d0 : 0x2f8940, {j, (u32)k});
}
// The game switches every song on or off from one word (a profile's, or what the Jukebox page had when it was opened).
// The Jukebox page keeps such a word of its own while songs are added and removed, and uses it when the page is accepted.
// ATV Offroad Fury's songs have the same in g_page.
static u32 g_page;
WRAP(JukePageList) { // page a0: makes the rows and the page's word
    O_JukePageList(c);
    g_page = g1_songsOn(c);
}
WRAP(JukePageAdd) { // page a0, song a1
    if (arg(c, 1) < (u32)g1_songs())
        g_page |= 1u << arg(c, 1);
    O_JukePageAdd(c);
}
WRAP(JukePageRemove) {
    if (arg(c, 1) < (u32)g1_songs())
        g_page &= ~(1u << arg(c, 1));
    O_JukePageRemove(c);
}
enum : u32 { JUKE_INPUT_END = 0x284db0 };
WRAP(JukeApply) { // a1: the word, the last song in bit 0
    const u32 j = jukebox(), from = c->r[31].w[0];
    const int n = g1_songs(), count = j ? (int)rd32(j + 100) : 0;
    if (from >= 0x2846c0 && from < JUKE_INPUT_END) // the Jukebox page was accepted: what was chosen there
        g_on = g_page;
    if (!n || count <= n)
        return O_JukeApply(c);
    u32 word = arg(c, 1);
    for (int k = count - 1; k >= 0; k--) {
        bool on = g_on >> k & 1;
        if (k >= n)
            on = word & 1, word >>= 1;
        gcall(c, on ? 0x2f89d0 : 0x2f8940, {j, (u32)k});
    }
}
