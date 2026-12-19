// Two of the game's own pages. Game Settings: the row "Display Mode" (480i or 480p, with its alerts) is now "Resolution" with the port's
// resolutions. The page's layout is changed in page15.res when the game asks for that file; the rest is what the page does with
// the row. The choice is used when the page is accepted, and kept in atv.cfg (window.cpp).
#include "rt.h"
#include "hle_names.h"
#include "iso.h"
#include "resfile.h"
#include <algorithm>
#include <cstring>
#include <strings.h>
#include <vector>
#include <initializer_list>

int window_res(); // window.cpp: 0 to 8
void window_set_res(int k);
u32 gcall(R5900 *c, u32 fn, std::initializer_list<u32> a); // game2.cpp
extern int g_vblankCount;
#define WRAP(name) void W_##name(R5900 *c)

enum {
    ROW = 6,
    ROW_PLAIN = 5
}; // rows (groups) of the page: Display Mode; Measurement, which only notes that something changed
static bool g_changed = false; // the layout is ours

// ------------------------------------------------------------------ the layout
// one "[head n]" part of a page file, up to the next one
static bool part(const std::string &s, const std::string &head, size_t &at, size_t &end) {
    at = s.find(head + "\r\n");
    if (at == std::string::npos)
        return false;
    end = s.find("\r\n[", at);
    end = end == std::string::npos ? s.size() : end + 2;
    return true;
}
static std::string get(const std::string &s, const std::string &head) {
    size_t a, e;
    return part(s, head, a, e) ? s.substr(a, e - a) : "";
}
static bool swapText(std::string &s, const std::string &from, const std::string &to) { // must be there once
    const size_t at = s.find(from);
    if (at == std::string::npos || s.find(from, at + 1) != std::string::npos)
        return false;
    s.replace(at, from.size(), to);
    return true;
}
static bool buildSettings(const std::string &archive) {
    ResFile t;
    const std::string dir = "ui\\frontend\\UIPages\\Settings_Game\\";
    if (!t.load(g_disc.file(archive)))
        return false;
    ResEntry *page = t.find(dir + "Settings_Game.dat"), *widgets = t.find(dir + "Widgets.Dat");
    if (!page || !widgets)
        return false;
    std::string p(page->data.begin(), page->data.end()), w(widgets->data.begin(), widgets->data.end());
    auto widget = [](int n) {
        return "[Widget " + std::to_string(n) + "]";
    };
    // two more choices (text, left arrow, right arrow) beside the two that are there, and what moves between them
    std::string more;
    int next = 134;
    const char *const names[] = {"1280x720 (16:9)",  "1920x1080 (16:9)", "2560x1440 (16:9)",
                                 "3840x2160 (16:9)", "640x480 (4:3)",    "800x600 (4:3)",
                                 "1024x768 (4:3)",   "1280x960 (4:3)",   "1600x1200 (4:3)"}; // window.cpp's order
    const int extra = 7; // beside the two rows that are there
    for (int n = 2; n < 2 + extra; n++) {
        const char *text = names[n];
        for (int k = 85; k <= 87; k++) {
            std::string one = get(w, widget(k));
            if (one.empty() || !swapText(one, widget(k), widget(next++)) ||
                (k == 85 && !swapText(one, "\"High Definition TV (480p)\"", "\"" + std::string(text) + "\"")))
                return false;
            more += one;
        }
    }
    std::string moves = get(w, widget(79));
    if (moves.empty() || !swapText(moves, widget(79), widget(next)))
        return false;
    more += moves;
    // controls 34.. are the new choices (three widgets each), the one after them what moves between the choices
    const std::string nw = "NumberOfWidgets=" + std::to_string(next), nc = std::to_string(34 + extra);
    std::string group = "[Group 6]\r\nKeepEnabled=T\r\nNumberOfControls=" + std::to_string(2 + extra) +
                        "\r\nControlID1=24\r\nControlID2=25\r\n",
                ctl;
    for (int k = 0; k < extra; k++) {
        group += "ControlID" + std::to_string(3 + k) + "=" + std::to_string(34 + k) + "\r\n";
        ctl += "[Control " + std::to_string(34 + k) + "]\r\nNumberOfWidgets=3\r\n";
        for (int j = 0; j < 3; j++)
            ctl += "WidgetID" + std::to_string(j + 1) + "=" + std::to_string(134 + k * 3 + j) + "\r\n";
    }
    group += "NumberOfAssociations=3\r\nAssociationID1=26\r\nAssociationID2=" + nc + "\r\nAssociationID3=27\r\n";
    ctl += "[Control " + nc + "]\r\nNumberOfWidgets=1\r\nWidgetID1=" + std::to_string(next) + "\r\n";
    const bool ok = swapText(w, "\"High Definition TV (480p)\"", "\"" + std::string(names[0]) + "\"") &&
                    swapText(w, "\"Standard TV (480i)\"", "\"" + std::string(names[1]) + "\"") &&
                    swapText(w, "\"Display Mode\"", "\"Resolution\"") &&
                    swapText(w, "[General]\r\n", more + "[General]\r\n") && swapText(w, "NumberOfWidgets=133", nw) &&
                    swapText(p, "NumberOfWidgets=133", nw) &&
                    swapText(p, "NumberOfControls=33\r\n", "NumberOfControls=" + nc + "\r\n") &&
                    swapText(p,
                             "[Group 6]\r\nKeepEnabled=T\r\nNumberOfControls=2\r\nControlID1=24\r\nControlID2=25\r\n"
                             "NumberOfAssociations=2\r\nAssociationID1=26\r\nAssociationID2=27\r\n",
                             group);
    if (!ok)
        return false;
    while (!p.empty() && (isspace((u8)p.back()) || !p.back()))
        p.pop_back();
    p += "\r\n" + ctl;
    page->data.assign(p.begin(), p.end());
    widgets->data.assign(w.begin(), w.end());
    iso_overlay(archive, t.save());
    return true;
}
// The Multiplayer page: Split Screen, LAN: Host, LAN: Join, Online: Host, Online: Join. The game's rows were Split Screen,
// i.LINK: Host, i.LINK: Join, LAN and Online; the two i.LINK rows are what the port's network play runs on (net.cpp), so all four
// rows below Split Screen lead there, and the PlayStation 2's network is not used.
static bool g_multi = false; // the layout is ours
enum { MULTI_SPLIT = 1, MULTI_HOST, MULTI_JOIN, MULTI_ONLINE_HOST, MULTI_ONLINE_JOIN };
int net_port(); // net.cpp
static bool buildMultiplayer(const std::string &archive) {
    ResFile t;
    const std::string dir = "ui\\frontend\\UIPages\\MultiPlayer\\";
    if (!t.load(g_disc.file(archive)))
        return false;
    ResEntry *widgets = t.find(dir + "Widgets.Dat");
    if (!widgets)
        return false;
    std::string w(widgets->data.begin(), widgets->data.end());
    auto swapIn = [&](int widget, const std::string &from, const std::string &to) {
        size_t a, e;
        if (!part(w, "[Widget " + std::to_string(widget) + "]", a, e))
            return false;
        std::string one = w.substr(a, e - a);
        if (!swapText(one, "\"" + from + "\"", "\"" + to + "\""))
            return false;
        w.replace(a, e - a, one);
        return true;
    };
    static const struct {
        int widget; // the row's name (and the one after it, its shadow); four on: its two lines at the bottom
        const char *was, *now, *was1, *now1, *was2, *now2;
    } ROWS[] = {{21, "i.LINK: Host", "LAN: Host", "Allows you to begin an i.LINK", "Start a race for the PCs on",
                 "session.", "your home network."},
                {26, "i.LINK: Join", "LAN: Join", "Allows you to join an i.LINK", "Join a race that a PC on your",
                 "session.", "home network has started."},
                {31, "LAN", "Online: Host", "Compete with your friends on a", "Others join with your address.",
                 "local area network.", "Needs UDP port %d forwarded."},
                {36, "Online", "Online: Join", "Compete online with players", "Join a race over the internet,",
                 "from around the world.", "with the host's address."}};
    for (const auto &r : ROWS) {
        char line2[64];
        snprintf(line2, sizeof line2, r.now2, net_port());
        if (!swapIn(r.widget, r.was, r.now) || !swapIn(r.widget + 1, r.was, r.now) ||
            !swapIn(r.widget + 4, r.was1, r.now1) || !swapIn(r.widget + 4, r.was2, line2))
            return false;
    }
    widgets->data.assign(w.begin(), w.end());
    iso_overlay(archive, t.save());
    return true;
} // Texts in the program itself that name i.LINK: the note when Ecosystem Collision is turned off, and two that network play
// can show.
static void wordsInProgram();
void menus_texts() {
    static const struct {
        u32 at;
        const char *was, *now;
    } TEXTS[] = {
        {0x4334c0, "NOTE: In i.LINK, LAN, and online play,", "NOTE: In LAN and online play,"},
        {0x42b730, "i.LINK error, Exiting Event...", "Network error, Exiting Event..."},
        {0x432130, "WARNING: Once you accept to play via i.LINK,", "WARNING: Once you accept to play via network,"},
        {0x4321d0, "Do you wish to continue with i.LINK play?", "Do you wish to continue with network play?"},
        {0x43d270, "Check i.LINK Connection.", "Check Network Connection."}};
    wordsInProgram();
    for (const auto &t : TEXTS) {
        const size_t was = strlen(t.was), now = strlen(t.now);
        size_t room = was;
        while (!rd8(t.at + room + 1)) // the zeros up to the next text, but one
            room++;
        if (guest_str(t.at, 200) != t.was || now > room) {
            rt_log("[menus] text at %08x not as expected: left as it is\n", t.at);
            continue;
        }
        for (size_t k = 0; k <= now; k++)
            wr8(t.at + k, (u8)t.now[k]);
        for (size_t k = now; k < was; k++)
            wr8(t.at + k, 0);
    }
}
// ------------------------------------------------------------------ no memory cards
// The port keeps its saves in a folder. What the game says about memory cards is reworded: in the program's own texts (once, at
// the start) and in the pages' texts (when a page's archive is asked for).
#include <regex>
static std::string words(std::string s) {
    static const std::pair<std::regex, const char *> RULES[] = {
        {std::regex("^card ?\\(8MB\\) ?\\(for Play[Ss]tation.{0,3}2\\)"),
         ""}, // the second half of "any memory / card (8MB)..."
        {std::regex("any memory$"), "the save folder"},
        {std::regex(" ?\\(8MB\\) ?\\(for Play[Ss]tation.{0,3}2\\)"), ""},
        {std::regex(" ?\\(for Play[Ss]tation.{0,3}2\\)"), ""},
        {std::regex(" ?\\(8MB\\)"), ""},
        {std::regex("(in|on|from) MEMORY CARD slot %s and MEMORY CARD slot %s"), ""},
        {std::regex("(in|on|from) MEMORY CARD slots [^.]*"), ""},
        {std::regex("(in|on|from) MEMORY CARD slot (%s|1)"), ""},
        {std::regex("MEMORY CARD slot [12]-[A-D]"), "Save folder"},
        {std::regex("MEMORY CARD slot %s"), "Save folder"},
        {std::regex("MEMORY CARD slot"), "save folder"},
        {std::regex("MEMORY CARD"), "save folder"},
        {std::regex("Memory Card Alert"), "Save Alert"},
        {std::regex("memory card\\(s\\)"), "save folder"},
        {std::regex("emory cards"), "emory card"},
        {std::regex("Memory [Cc]ard"), "Save folder"},
        {std::regex("memory card"), "save folder"},
        {std::regex("\\b[Aa]ny save folder"), "the save folder"},
        {std::regex("  +"), " "},
        {std::regex(" ([.,])"), "$1"},
        {std::regex("^ +| +$"), ""}};
    for (const auto &r : RULES)
        s = std::regex_replace(s, r.first, r.second);
    return s.empty() || s == "." || s == "," ? " " : s;
}
static bool cardWord(const std::string &s) {
    return s.find("emory card") != std::string::npos || s.find("emory Card") != std::string::npos ||
           s.find("MEMORY CARD") != std::string::npos;
}
static void wordsInProgram() {
    int done = 0, left = 0;
    for (u32 at = 0x41e000; at < 0x448000;) {
        if (!rd8(at)) {
            at++;
            continue;
        }
        const std::string was = guest_str(at, 200);
        if (was.size() < 200 && cardWord(was)) {
            const std::string now = words(was);
            if (now.size() <= was.size()) {
                for (size_t k = 0; k < was.size(); k++)
                    wr8(at + (u32)k, k < now.size() ? (u8)now[k] : 0);
                done++;
            } else
                left++;
        }
        at += (u32)was.size() + 1;
    }
    rt_log("[menus] memory card texts in the program: %d reworded, %d left\n", done, left);
}
bool iso_find(const std::string &name, u32 &lsn, u32 &size); // iso.cpp
bool iso_read(u32 lsn, u32 sectors, u8 *dst);
static void wordsInPages(const std::string &archive) { // a page's texts: Text="..." and Line1="..." in its .dat files
    u32 lsn = 0, size = 0;
    if (!iso_find(archive, lsn, size) || size > (8u << 20))
        return;
    std::vector<u8> b((size + 2047) / 2048 * 2048);
    if (!iso_read(lsn, (u32)(b.size() / 2048), b.data()))
        return;
    b.resize(size);
    ResFile t;
    if (!t.load(b))
        return;
    int changed = 0;
    for (ResEntry &e : t.files) {
        if (e.name.size() < 4 || strcasecmp(e.name.c_str() + e.name.size() - 4, ".dat"))
            continue;
        std::string s(e.data.begin(), e.data.end()), out;
        // the championship page's "1 of 5": ATV Offroad Fury's career has eleven rounds (g1career.cpp), and a text is as long as its first
        const bool rounds = !strcasecmp(e.name.c_str(), "ui\\frontend\\UIPages\\Championship\\Widgets.Dat");
        if (!cardWord(s) && !rounds)
            continue;
        bool the = false;
        for (size_t at = 0; at < s.size();) { // line by line, only what is between the quotes
            size_t end = s.find('\n', at);
            end = end == std::string::npos ? s.size() : end + 1;
            std::string line = s.substr(at, end - at);
            const size_t q1 = line.find('"'), q2 = line.rfind('"'), after = s.find('\n', end);
            const std::string next = s.substr(end, (after == std::string::npos ? s.size() : after) - end);
            if (q1 != std::string::npos && q2 > q1 + 4 && !line.compare(q2 - 4, 4, " any") &&
                next.find("\"memory card") != std::string::npos) {
                line.erase(q2 - 4, 4); // "... to any" / "memory card (8MB)" / "(for PlayStation 2)."
                the = true;
            } else if ((cardWord(line) || line.find("any memory\"") != std::string::npos ||
                        line.find("\"card (8MB)") != std::string::npos ||
                        line.find("\"card(8MB)") != std::string::npos ||
                        line.find("\"(for Play") != std::string::npos) &&
                       q1 != std::string::npos && q2 > q1) {
                std::string w = words(line.substr(q1 + 1, q2 - q1 - 1));
                if (the && !w.compare(0, 11, "save folder"))
                    w = "the " + w;
                the = false;
                line = line.substr(0, q1 + 1) + w + line.substr(q2);
            }
            out += line;
            at = end;
        }
        const size_t of = rounds ? out.find("Text=\"# of #\"") : std::string::npos;
        if (of != std::string::npos)
            out.replace(of, 13, "Text=\"## of ##\"");
        if (out != s)
            e.data.assign(out.begin(), out.end()), changed++;
    }
    if (!changed)
        return;
    std::vector<u8> saved = t.save(true);
    if (saved.size() > 1000000 && saved.size() > size) { // the menus read ahead into a buffer of 1 MB
        rt_log("[menus] %s: too long without packing, its memory card texts stay\n", archive.c_str());
        return;
    }
    iso_overlay(archive, std::move(saved));
}
void menus_provide(const std::string &name) { // upper case: the game asks for this file
    static bool settings = false, multi = false;
    if (!settings && name == "UI\\RESOURCE\\PAGEA\\PAGE15.RES") {
        settings = true;
        g_changed = buildSettings(name);
        rt_log("[menus] Game Settings: %s\n",
               g_changed ? "resolutions in place of 480i/480p" : "not as expected, left as it is");
    }
    if (!multi && name == "UI\\RESOURCE\\PAGEA\\PAGE03.RES") {
        multi = true;
        g_multi = buildMultiplayer(name);
        rt_log("[menus] Multiplayer: %s\n", g_multi ? "LAN and Online rows" : "not as expected, left as it is");
    }
    static std::vector<std::string> seen;
    if (!name.compare(0, 12, "UI\\RESOURCE\\") && name.size() > 4 && !name.compare(name.size() - 4, 4, ".RES") &&
        std::find(seen.begin(), seen.end(), name) == seen.end()) {
        seen.push_back(name);
        wordsInPages(name);
    }
}
// ------------------------------------------------------------------ what the page does
static bool g_step = false, g_accept = false;
WRAP(PageGroup) { // page a0: the row that is selected
    O_PageGroup(c);
    if (g_step && c->r[2].w[0] == ROW)
        ret(c, ROW_PLAIN); // left or right: no alert, no switch to 480p
    g_step = false;
}
WRAP(PageChoice) { // page a0, row a1: which choice (from 1)
    const u32 row = arg(c, 1);
    O_PageChoice(c);
    if (g_accept && row == ROW)
        ret(c, 2); // "480i", what the port runs in
}
WRAP(SettingsOpen) {
    const u32 page = arg(c, 0);
    O_SettingsOpen(c);
    if (!g_changed)
        return;
    gcall(c, 0x233ca0, {page, ROW, (u32)window_res() + 1});
    // that also wakes the row (its arrows answer left and right, its text is lit): put it to rest as the page did the others
    if (gcall(c, 0x234110, {page, 0}) != ROW)
        gcall(c, 0x2311d0, {rd32(gcall(c, 0x2344e0, {page + 0x24c, ROW}))});
}
WRAP(SettingsInput) { // page a0, pad a1, button a2: 0x23 left, 0x24 right, 0x2a accept
    const u32 page = arg(c, 0), pad = arg(c, 1), button = arg(c, 2);
    if (!g_changed)
        return O_SettingsInput(c);
    int choice = -1;
    if (button == 0x2a && pad == 0 && !rd32(page + 0x550) && (rd32(page + 0x560) >> 31) && rd32(page + 0x564) &&
        gcall(c, 0x234110, {page, pad}) != rd32(page + 0x248)) // something was changed, and no alert is open
        choice = (int)gcall(c, 0x234130, {page, ROW}) - 1;
    g_step = button == 0x23 || button == 0x24;
    g_accept = choice >= 0;
    O_SettingsInput(c);
    g_step = g_accept = false;
    if (choice >= 0)
        window_set_res(choice);
}
void pad_split_screen(bool on); // pad.cpp: each controller is one player
void net_set_role(const std::string &role); // net.cpp
std::string window_ask_address(); // window.cpp
WRAP(MultiInput) { // page a0, pad a1, button a2: 0x2a accept
    const u32 page = arg(c, 0), pad = arg(c, 1), button = arg(c, 2);
    if (pad == 0 && button == 0x2a && !rd32(page + 0x550) && gcall(c, 0x234110, {page, 0}) == 1) {
        const u32 row = gcall(c, 0x234130, {page, 1});
        if (g_multi && row > MULTI_SPLIT) {
            // ATV_NETROLE (test runs): host, or join:<address> (join: alone looks for a host on the network)
            const char *test = getenv("ATV_NETROLE");
            std::string role = test ? test : row == MULTI_HOST || row == MULTI_ONLINE_HOST ? "host" : "join:";
            if (!test && row == MULTI_ONLINE_JOIN) {
                const std::string address = window_ask_address();
                if (address.empty())
                    return;
                role += address;
            }
            const bool join = !role.compare(0, 5, "join:");
            net_set_role(role);
            // rows 2 and 3 are the game's i.LINK: Host and i.LINK: Join; the page does one of them
            const u32 at = rd32(gcall(c, 0x2344e0, {page + 0x24c, 1})) + 0x3c;
            wr32(at, join ? MULTI_JOIN : MULTI_HOST);
            O_MultiInput(c);
            wr32(at, row);
            return;
        }
        if (row == MULTI_SPLIT)
            pad_split_screen(true);
    }
    O_MultiInput(c);
}
void net_leave(); // net.cpp
// The Multiplayer page comes up: nobody is in a split screen game or in a network session. After i.LINK play the game
// switches its LAN and Online rows off (a PlayStation 2 had to be reset first); here they are rows like the others.
WRAP(MultiOpen) {
    const u32 page = arg(c, 0);
    pad_split_screen(false);
    net_leave();
    O_MultiOpen(c);
    if (g_multi)
        for (u32 row : {MULTI_ONLINE_HOST, MULTI_ONLINE_JOIN}) {
            const u32 item = gcall(c, 0x231e80, {rd32(gcall(c, 0x2344e0, {page + 0x24c, 1})), row});
            gcall(c, 0x232400, {item, 1});
            gcall(c, 0x2321c0, {item}); // and looks it: all of it on,
            gcall(c, 0x232310, {item}); // then as a row that is not the chosen one
        }
}
// The page after it (Race, Freestyle), which the host leads: a PC that has joined shows "Under Host Control" and takes no
// button at all, also while no host has been found; only the game's 30 seconds without a host end that. Here the back
// button leaves, as it does for the host.
WRAP(LobbyInput) { // page a0, pad a1, button a2: 0x29 back
    const u32 page = arg(c, 0), pad = arg(c, 1), button = arg(c, 2);
    const u32 app = rd32(0x404818), net = rd32(app + 0x2e4), ui = rd32(page + 0x55c);
    const u32 alert = rd32(page + 0x428);
    if (pad == 0 && button == 0x29 && !rd32(page + 0x550) && rd8(rd32(app + 0x298) + 0x7d8) && net &&
        !rd32(net + 0x60) && !rd32(ui + 0x79c) && alert != 0x24 && alert != 0x30 && alert != 0x31) {
        wr8(rd32(ui + 0x544) + 0x6c5, 1);
        gcall(c, rd32(rd32(page + 8) + 200), {page, 1});
        wr32(page + 0x3e0, 1);
    }
    O_LobbyInput(c);
} // ------------------------------------------------------------------ saving without questions
// The game saves and loads by itself behind a "Memory Card Alert": first "Autosaving data to memory card... do not remove",
// then "Save Successful." with OK (or, at the start, "Autoload successful. Profile ... loaded from MEMORY CARD slot ..."). The
// port has files and nothing to wait for: these two alerts are not shown, and OK is given the moment the work is done. An
// alert that says something went wrong is another one and is shown as before.
// A third one comes first of all: "Caution! ATV Offroad Fury 2 uses an Autosave feature. After loading or saving a profile,
// removal of the memory card will cause Autosave to be disabled." It has nothing to wait for and gets its OK at once.
enum { ALERT_SAVING = 7, ALERT_CAUTION = 9, ALERT_LOADING = 0xc };
static bool quiet(u32 id) {
    return id == ALERT_SAVING || id == ALERT_LOADING || id == ALERT_CAUTION;
}
static u32 g_quietPage; // the page with such an alert open
static bool g_quietBusy; // and its work has been seen under way
WRAP(Alert) { // page a0, which a1, ...
    const u32 page = arg(c, 0), id = arg(c, 1);
    if (getenv("ATV_NETLOG"))
        rt_log("[net] v%d alert %x on page %08x (class %08x)\n", g_vblankCount, id, page, rd32(page + 8));
    O_Alert(c);
    g_quietPage = 0;
    if (quiet(id)) {
        gcall(c, 0x233f60, {page, rd32(page + 0x248)}); // as when it closes: off the screen
        g_quietPage = page, g_quietBusy = id == ALERT_CAUTION;
    }
}
// The profile pages (load, save, copy, delete) ask which memory card slot before they list the files (the copy page twice).
// There is one folder: the question is answered in the frame after it comes up, with the button the player pressed last on
// that page, so that "back" from the list of files goes one more step back, and anything else goes on to the files.
static u32 g_slotPage, g_slotGroup, g_slotLast;
static void slotsShown(R5900 *c, void (*shown)(R5900 *), u32 slots = 1) { // slots: the page's group with the slot list
    const u32 page = arg(c, 0);
    shown(c);
    g_slotPage = page;
    g_slotGroup = slots;
}
static void slotsInput(R5900 *c, void (*input)(R5900 *)) {
    if (arg(c, 1) == 0 && (arg(c, 2) == 0x29 || arg(c, 2) == 0x2a))
        g_slotLast = arg(c, 2);
    input(c);
}
WRAP(SlotsInA) {
    slotsInput(c, O_SlotsInA);
}
WRAP(SlotsInB) {
    slotsInput(c, O_SlotsInB);
}
WRAP(SlotsInC) {
    slotsInput(c, O_SlotsInC);
}
WRAP(SlotsInD) {
    slotsInput(c, O_SlotsInD);
}
WRAP(SlotsShowA) {
    slotsShown(c, O_SlotsShowA, 2); // the name comes first on this page
}
WRAP(SlotsShowB) {
    slotsShown(c, O_SlotsShowB);
}
WRAP(SlotsShowC) {
    slotsShown(c, O_SlotsShowC);
}
WRAP(SlotsShowD) {
    slotsShown(c, O_SlotsShowD);
}
// page a0 (seconds in f12): what every page does each frame; the work behind an alert is done here, or in the
WRAP(PageTick) {
    // page's own part just before
    const u32 page = arg(c, 0);
    if (getenv("ATV_NETLOG")) {
        static u32 was;
        if (page != was)
            rt_log("[net] v%d page %08x (class %08x)\n", g_vblankCount, was = page, rd32(page + 8));
    }
    const bool mine = page == g_quietPage;
    if (mine && rd32(page + 0x430))
        g_quietBusy = true;
    O_PageTick(c);
    if (page == g_slotPage) {
        g_slotPage = 0;
        if (!getenv("ATV_SLOTS") && !rd32(page + 0x550) && gcall(c, 0x234110, {page, 0}) == g_slotGroup) {
            gcall(c, rd32(rd32(page + 8) + 0x78), {page, 0, g_slotLast == 0x29 ? 0x29u : 0x2au});
            g_slotLast = 0;
        }
        return;
    }
    if (!mine || g_quietPage != page)
        return;
    if (!quiet(rd32(page + 0x428))) { // closed, or another alert (something went wrong): that one is shown
        g_quietPage = 0;
        return;
    }
    if (rd32(page + 0x430))
        g_quietBusy = true;
    else if (g_quietBusy && (s32)rd32(page + 0x434) <= 0) { // done and well: it now waits for OK
        g_quietPage = 0;
        // the page's own answer to the accept button. Pages tell an open alert by its group being shown (0x30), which it is not
        // here: without that the Jukebox page took the button as "accept the page" and saved again, for ever.
        const u32 group = rd32(gcall(c, 0x2344e0, {page + 0x24c, rd32(page + 0x248)}));
        wr32(group + 0x30, 1);
        gcall(c, rd32(rd32(page + 8) + 0x78), {page, 0, 0x2a});
        if (!rd32(page + 0x428) || quiet(rd32(page + 0x428))) // no other alert came of it
            wr32(group + 0x30, 0);
    }
}
// In a race the box is another one (it is part of the race's own overlays). It says "Autosaving data to memory card... do not
// remove" for the two frames the save takes and stays on the screen while the race fades out; a save that went well ends in
// "Save Successful." with OK. Here nothing of the box is drawn while it saves (it has to stay open: closed, it does not
// save), and OK is given at once, as the game does it on the accept button (002c2cd0, case 9). If the save fails the box
// is drawn again and says so.
static std::vector<u32> g_boxDrawn; // what the box drew before it was emptied: pictures, then texts
static u32 g_boxEmptied;
static void boxEmpty(R5900 *c, u32 box) {
    if (rd32(box + 0x15c) != 2) // not saving after all (a question, or a notice)
        return;
    const u32 pics = rd32(box + 0xac), texts = rd32(box + 0xa4);
    if (pics > 64 || texts > 64)
        return;
    g_boxDrawn.clear();
    for (u32 k = 0; k < pics; k++)
        g_boxDrawn.push_back(rd32(rd32(box + 0xd4) + k * 4)), wr32(rd32(box + 0xd4) + k * 4, 0);
    for (u32 k = 0; k < texts; k++)
        g_boxDrawn.push_back(rd32(rd32(box + 0xd8) + k * 4)), wr32(rd32(box + 0xd8) + k * 4, 0);
    g_boxEmptied = box;
}
WRAP(RaceSaving) { // box a0
    const u32 box = arg(c, 0);
    O_RaceSaving(c);
    boxEmpty(c, box);
}
WRAP(RaceSaving2) {
    const u32 box = arg(c, 0);
    O_RaceSaving2(c);
    boxEmpty(c, box);
}
WRAP(RaceSaving3) {
    const u32 box = arg(c, 0);
    O_RaceSaving3(c);
    boxEmpty(c, box);
}
WRAP(RaceSaved) { // box a0, result a1
    const u32 box = arg(c, 0), result = arg(c, 1);
    const bool emptied = g_boxEmptied == box;
    g_boxEmptied = 0;
    if (emptied &&
        result != 0) { // it has something to say: the frame and the title back, the lines are set by the game
        const u32 pics = rd32(box + 0xac);
        for (u32 k = 0; k < pics && k < g_boxDrawn.size(); k++)
            wr32(rd32(box + 0xd4) + k * 4, g_boxDrawn[k]);
        if (pics < g_boxDrawn.size())
            wr32(rd32(box + 0xd8), g_boxDrawn[pics]);
    }
    O_RaceSaved(c);
    if (result != 0 || rd32(box + 0x15c) != 9)
        return;
    if (emptied) // nothing of "Save Successful." either
        for (u32 k = 0; k < rd32(box + 0xa4); k++)
            wr32(rd32(box + 0xd8) + k * 4, 0);
    wr32(box + 0x15c, 0);
    const u32 game = rd32(rd32(0x404818) + 0x29c);
    if (rd32(box + 0x160) == 0xb)
        gcall(c, rd32(rd32(box + 8) + 0x7c), {box});
    else
        gcall(c, rd32(rd32(game + 8) + 0x128), {game, 1});
}