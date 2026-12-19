// ATV Offroad Fury's tracks inside this game: its files are read from the user's own ATV Offroad Fury disc image and
// put into copies of this game's track archives. An archive is made when the game first asks for it (g1_provide, from
// game2.cpp's DiscFileFind) and then served from memory by iso.cpp. Notes: docs\03-atv-offroad-fury-content.md.
// The image is looked for by findDisc. Development: ATV_G1ISO=<image>; ATV_G1FIRST=<scene name, nat41>: that track comes first in its menu;
// ATV_G1DUMP=<folder>: also write every archive there.
#include "g1convert.h"
#include "iso.h"
#include "resfile.h"
#include "rt.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <filesystem>
#include <map>

namespace fs = std::filesystem;

static Iso g_g1;

static bool ends(const std::string &s, const char *e) {
    size_t n = strlen(e);
    return s.size() >= n && !strcasecmp(s.c_str() + s.size() - n, e);
}
static std::string stem(const std::string &s) { // "tracks\nat01\nat01.tr2" -> "tracks\nat01\nat01"
    return s.substr(0, s.rfind('.'));
}
// every file of an ATV Offroad Fury scene: its archives are nat0101.res, nat0102.res, ...
static ResFile g1Scene(const std::string &scene) {
    ResFile all;
    for (int k = 1; k <= 9; k++) {
        std::vector<u8> b = g_g1.file("scenes\\" + scene + "0" + std::to_string(k) + ".res");
        ResFile r;
        if (b.empty())
            continue;
        if (!r.load(b)) {
            rt_log("[g1] %s0%d.res: not readable\n", scene.c_str(), k);
            continue;
        }
        for (ResEntry &e : r.files)
            if (!all.find(e.name))
                all.files.push_back(std::move(e));
    }
    return all;
}
// the games' settings files: "[Section]" lines, "key=value" lines
static std::string text(const ResEntry *e) {
    return e ? std::string(e->data.begin(), e->data.end()) : std::string();
}
static std::vector<u8> bytes(const std::string &s) {
    return std::vector<u8>(s.begin(), s.end());
}
static std::vector<std::string> lines(const std::string &s) {
    std::vector<std::string> v;
    std::string cur;
    for (char c : s + "\n") {
        if (c == '\n') {
            while (!cur.empty() && isspace((u8)cur.back()))
                cur.pop_back();
            v.push_back(cur);
            cur.clear();
        } else if (!cur.empty() || !isspace((u8)c))
            cur += c;
    }
    return v;
}
// value of a key in a section, or nothing
static std::string value(const std::string &s, const char *section, const char *key) {
    bool in = false;
    for (const std::string &l : lines(s)) {
        if (!l.empty() && l[0] == '[')
            in = !strcasecmp(l.substr(1, l.find(']') - 1).c_str(), section);
        size_t eq = l.find('=');
        if (!in || l[0] == ';' || eq == std::string::npos)
            continue;
        std::string k = l.substr(0, eq);
        while (!k.empty() && isspace((u8)k.back()))
            k.pop_back();
        if (!strcasecmp(k.c_str(), key))
            return l.substr(eq + 1);
    }
    return "";
}
// the same text with every "key=..." line replaced (whatever its section)
static std::string withValue(const std::string &s, const char *key, const std::string &val) {
    std::string o;
    for (const std::string &l : lines(s)) {
        std::string k = l.substr(0, l.find('='));
        while (!k.empty() && isspace((u8)k.back()))
            k.pop_back();
        o += (l.find('=') != std::string::npos && !strcasecmp(k.c_str(), key) ? std::string(key) + "=" + val : l) +
             "\r\n";
    }
    return o;
}
// the text from the first line that starts with "[from" up to the first later one that starts with "[to" ("": the end)
static std::string sections(const std::string &s, const char *from, const char *to) {
    std::string o;
    bool in = false;
    for (const std::string &l : lines(s)) {
        if (!l.empty() && l[0] == '[') {
            if (!in && !strncasecmp(l.c_str() + 1, from, strlen(from)))
                in = true;
            else if (in && *to && !strncasecmp(l.c_str() + 1, to, strlen(to)))
                break;
        }
        if (in && !l.empty() && l[0] != ';')
            o += l + "\r\n";
    }
    return o;
}
// ------------------------------------------------------------------ the tracks
// ATV Offroad Fury 2 names an archive after the scene name: first letter, two digits, kind of race. Numbers from 41 on are not used by its
// own tracks. Order and names as in ATV Offroad Fury's menus (Textures.ini, language.txt).
enum Kind { NATIONAL, SUPERCROSS, ENDURO_SHORT, ENDURO_LONG, FREESTYLE, KINDS };
static const struct {
    const char *list, *count; // sections and count key in Tracks.dat
    const char *mode, *like; // ending of the archive's name; this game's archive it is made from
    const char *pictures; // menu pictures
} KIND[KINDS] = {
    {"unspnat", "NumUnSponsoredNationalTracks", "NAT", "TRACKS\\TRACKSA\\ENV05\\E05_NAT.RES", "TP_ANAT"},
    {"amsx", "NumAmateurSuperCrossTracks", "NAT", "TRACKS\\TRACKSB\\SX01\\S01_NAT.RES", "TP_ASX"},
    {"send", "NumShortEnduroTracks", "ENDS", "TRACKS\\TRACKSA\\ENV05\\E05_ENDS.RES", "TP_AEND"},
    {"lend", "NumLongEnduroTracks", "ENDL", "TRACKS\\TRACKSA\\ENV05\\E05_ENDL.RES", "TP_PEND"},
    {"unspstunt", "NumUnSponsoredStuntTracks", "OB", "TRACKS\\TRACKSA\\ENV05\\E05_OB.RES",
     "TP_ASTNT"}, // both freestyle modes open _OB
};
struct G1Entry {
    Kind kind;
    const char *scene; // in ATV Offroad Fury's scenes folder
    int layout; // enduro: 1-3
    const char *scn, *name;
};
static const G1Entry TRACKS[] = {
    {NATIONAL, "national\\nat18", 0, "nat58", "Presidio Park"},
    {NATIONAL, "national\\nat08", 0, "nat48", "Chateau Halifax"},
    {NATIONAL, "national\\nat10", 0, "nat50", "Yucatan Dunes"},
    {NATIONAL, "national\\nat01", 0, "nat41", "Lexington Trail"},
    {NATIONAL, "national\\nat12", 0, "nat52", "Badlands"},
    {NATIONAL, "national\\nat15", 0, "nat55", "Manitoba Mills"},
    {NATIONAL, "national\\nat09", 0, "nat49", "Kodiak Pipeline"},
    {NATIONAL, "national\\nat05", 0, "nat45", "Salem's Backlot"},
    {NATIONAL, "national\\nat14", 0, "nat54", "Red Rocks"},
    {NATIONAL, "national\\nat11", 0, "nat51", "Somer's Raceway"},
    {NATIONAL, "national\\nat13", 0, "nat53", "Tamarac Ranch"},
    {SUPERCROSS, "sx\\sx14", 0, "sx54", "Chesapeake"},
    {SUPERCROSS, "sx\\sx02", 0, "sx42", "Wilkes-Barre"},
    {SUPERCROSS, "sx\\sx05", 0, "sx45", "Syracuse"},
    {SUPERCROSS, "sx\\sx07", 0, "sx47", "Latrobe"},
    {SUPERCROSS, "sx\\sx12", 0, "sx52", "Tupelo"},
    {SUPERCROSS, "sx\\sx10", 0, "sx50", "Santa Fe"},
    {SUPERCROSS, "sx\\sx06", 0, "sx46", "Menifee"},
    {ENDURO_SHORT, "enduro\\end01", 1, "env41", "Yardley Station 1"},
    {ENDURO_SHORT, "enduro\\end01", 2, "env42", "Yardley Station 2"},
    {ENDURO_SHORT, "enduro\\end02", 1, "env44", "Fort Roberts 1"},
    {ENDURO_SHORT, "enduro\\end02", 2, "env45", "Fort Roberts 2"},
    {ENDURO_SHORT, "enduro\\end03", 1, "env47", "Crater Park 1"},
    {ENDURO_SHORT, "enduro\\end03", 2, "env48", "Crater Park 2"},
    {ENDURO_SHORT, "stunt\\stu01", 1, "env51", "Canyon Country 1"},
    {ENDURO_SHORT, "stunt\\stu01", 2, "env52", "Canyon Country 2"},
    {ENDURO_SHORT, "stunt\\stu02", 1, "env54", "Harp Valley 1"},
    {ENDURO_SHORT, "stunt\\stu02", 2, "env55", "Harp Valley 2"},
    {ENDURO_LONG, "enduro\\end01", 3, "env43", "Yardley Station 3"},
    {ENDURO_LONG, "enduro\\end02", 3, "env46", "Fort Roberts 3"},
    {ENDURO_LONG, "enduro\\end03", 3, "env49", "Crater Park 3"},
    {ENDURO_LONG, "stunt\\stu01", 3, "env53", "Canyon Country 3"},
    {ENDURO_LONG, "stunt\\stu02", 3, "env56", "Harp Valley 3"},
    {FREESTYLE, "stunt\\stu01", 0, "free41", "Canyon Country"},
    {FREESTYLE, "stunt\\stu02", 0, "free42", "Harp Valley"},
    {FREESTYLE, "enduro\\end01", 0, "free43", "Yardley Station"},
    {FREESTYLE, "enduro\\end02", 0, "free44", "Fort Roberts"},
    {FREESTYLE, "enduro\\end03", 0, "free45", "Crater Park"},
};
// Every material must be named in startevt\matstr.txt, read once when the program starts. The converted ones share these names,
// numbered from 0 in every track.
enum { OBJECT_MATERIALS = 120, PLANT_MATERIALS = 24 };
struct Build {
    const G1Entry *e;
    ResFile t, s; // the archive being made, ATV Offroad Fury's scene
    std::string old, scn; // scene names: the archive's before and now
    G1Track path;
    G1Terrain ground;
    float start[3] = {}, look[3] = {0, 0, 1}; // where the riders start, on the ground
    std::map<std::string, int> objects, plants; // texture -> number of its material
};
static std::string fmt(const char *f, ...) {
    char b[512];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof b, f, a);
    va_end(a);
    return b;
}
static std::string lower(std::string s) {
    for (char &c : s)
        c = (char)tolower((u8)c);
    return s;
}
static std::string materialName(bool plant, int n) {
    return fmt(plant ? "g1p%02d" : "g1o%03d", n);
}
// the shared material for a texture; converts the picture when it is new to this track
static std::string material(Build &b, const std::string &texture, bool plant, bool far) {
    auto &have = plant ? b.plants : b.objects;
    const std::string key = lower(texture);
    auto it = have.find(key);
    if (it != have.end())
        return materialName(plant, it->second);
    const int n = (int)have.size();
    if (n >= (plant ? PLANT_MATERIALS : OBJECT_MATERIALS)) {
        rt_log("[g1] %s: no material left for %s\n", b.scn.c_str(), texture.c_str());
        return materialName(plant, 0);
    }
    have[key] = n;
    const std::string name = materialName(plant, n), at = (plant ? "eco\\textures\\" : "textures\\") + name;
    ResEntry *e = b.s.find(texture + ".ipu");
    if (!e)
        e = b.s.find(texture + ".tga");
    Bytes pic = g1Texture(e ? e->data : Bytes());
    if (!e || pic.size() < 1500)
        rt_log("[g1] %s: texture %s not readable\n", b.scn.c_str(), texture.c_str());
    b.t.put(at + ".psm", far ? g1PlantShader(name) : g1Shader(name));
    b.t.put(at + ".pst", pic);
    return name;
}
static void addModel(Build &b, const std::string &name, G1Model &m, bool plant) {
    for (auto &l : m.lods)
        for (auto &mesh : l)
            mesh.texture = material(b, mesh.texture, plant, false);
    b.t.put((plant ? "eco\\" : "geometry\\") + name + ".psg", m.psg(name));
}

// ------------------------------------------------------------------ the scene's text files
static bool key(const std::string &line, std::string &k) {
    size_t eq = line.find('=');
    if (line.empty() || line[0] == ';' || eq == std::string::npos)
        return false;
    k = line.substr(0, eq);
    while (!k.empty() && isspace((u8)k.back()))
        k.pop_back();
    return true;
}
static std::string place(const float *p) {
    return fmt("%.3f,%.3f,%.3f", p[0], p[1], p[2]);
}
// The places are given one by one: left to itself the game stands the riders half a place off the middle, to the side that the
// first corner turns to (GridPosition, 0x1f8410), and takes no notice of the width of the track.
static std::string startText(const Build &b) {
    std::string o = "DefaultStartPosition=" + place(b.start) + "\r\nDefaultStartDirection=" + place(b.look) + "\r\n";
    const int row = b.e->kind == FREESTYLE ? 4 : 5, n = b.e->kind == FREESTYLE ? 4 : 10;
    float apart = b.e->kind == NATIONAL ? 13.f : b.e->kind == SUPERCROSS ? 12.f : 10.f;
    if (b.path.width > 0)
        apart = std::clamp((b.path.width - 16) / (row - 1), 7.5f, apart);
    o += "NumStartPositions=" + std::to_string(n) + "\r\n";
    G1Terrain &g = const_cast<Build &>(b).ground;
    for (int k = 0; k < n; k++) {
        const float side = (k % row - (row - 1) / 2.f) * apart, back = 5.f + 14 * (k / row);
        float p[3] = {b.start[0] - b.look[0] * back + b.look[2] * side, b.start[1],
                      b.start[2] - b.look[2] * back - b.look[0] * side};
        g.height(p[0], p[2], p[1]);
        o += fmt("Start%d=", k + 1) + place(p) + fmt("\r\nDirection%d=", k + 1) + place(b.look) + "\r\n";
    }
    return o;
}
// the archive's .toy files: start, sun and ground of the new scene, nothing of the old one's animations and smoke
static std::string toyText(const Build &b, const std::string &toy, const std::string &scn1) {
    std::string o, sec, k;
    bool zones = false;
    for (const std::string &l : lines(toy)) {
        if (!l.empty() && l[0] == '[') {
            sec = lower(l.substr(1, l.find(']') - 1));
            if (sec.rfind("terrainzone", 0) == 0) {
                zones = true;
                continue;
            }
            o += l + "\r\n";
            if (sec == "sceneinfo")
                o += startText(b);
            continue;
        }
        if (sec.rfind("terrainzone", 0) == 0 || !key(l, k))
            continue;
        k = lower(k);
        if (sec == "sceneinfo" && (k.rfind("defaultstart", 0) == 0 || k == "numstartpositions" ||
                                   k.rfind("start", 0) == 0 || k.rfind("direction", 0) == 0))
            continue;
        if (k == "numberofanimations" || k == "numberofemitters" || k == "numberofstaticmodelparams") {
            o += l.substr(0, l.find('=')) + "=0\r\n";
            continue;
        }
        if (sec == "sunflare1" && (k == "position" || k == "targetposition")) {
            const std::string v = value(scn1, "Light2", k.c_str());
            o += l.substr(0, l.find('=')) + "=" + (v.empty() ? l.substr(l.find('=') + 1) : v) + "\r\n";
            continue;
        }
        o += l + "\r\n";
    }
    if (zones) // ATV Offroad Fury's ground is the same everywhere but for the dust
        for (int z = 1; z <= 8; z++) {
            const std::string s = "TerrainZone" + std::to_string(z);
            o += "[" + s +
                 "]\r\nSurfaceDrag=0.0\r\nSurfaceFriction=1.0\r\nSurfaceTraction=1.0\r\nSurfaceBraking=1."
                 "0\r\nPowerslideFrictionScale=1.0\r\n";
            for (const char *d : {"GenerateDust", "GenerateDirt"})
                o += std::string(d) + "=" + (value(scn1, s.c_str(), d)[0] == 'F' ? "F" : "T") + "\r\n";
        }
    return o;
}
// this game's scene file for an ATV Offroad Fury scene: no water, ATV Offroad Fury's scale, light and fog
static std::string sceneText(const Build &b, const std::string &s1, const std::string &s2, bool plants,
                             const std::string &models) {
    std::string o = "[SceneInfo]\r\nSceneName=" + b.scn + "\r\n" + startText(b) +
                    "[Environment]\r\nTerrainFile=" + b.scn + ".trn\r\n";
    if (plants)
        o += "EcosystemFile=" + b.scn + ".est\r\n";
    for (const char *k : {"CubeFile", "MudTrackTexture", "ParticleTextureMapName", "Xmin", "Xmax", "Zmin", "Zmax"}) {
        std::string v = value(s2, "Environment", k);
        if (!v.empty())
            o += std::string(k) + "=" + v + "\r\n";
    }
    for (const char *k : {"TerrainWidth", "TerrainBreadth", "TerrainWidthScale", "TerrainBreadthScale"})
        o += std::string(k) + "=" + value(s1, "Environment", k) + "\r\n";
    o += sections(s1, "Lights", "GhostOpacity") + sections(s1, "Fog", "Sounds");
    // the crowd as in this game's archive: its sound file belongs to it, and without it supercross riders are thrown into the air
    o += "[Sounds]\r\nCrowdPresent=" + std::string(value(s2, "Sounds", "CrowdPresent")[0] == 'T' ? "T" : "F") + "\r\n" +
         models;
    return o;
}

// ------------------------------------------------------------------ objects and plants
static std::string addObjects(Build &b, const std::string &scn, int &made,
                              int &missing) { // returns the [StaticModels] part
    std::map<std::string, bool> have;
    std::string o, one, name;
    int n = 0;
    made = missing = 0;
    auto end = [&] {
        if (!one.empty() && !name.empty()) {
            auto it = have.find(name);
            if (it == have.end()) {
                G1Model m;
                ResEntry *e = b.s.find("scenes\\geometry\\" + name + ".slx"),
                         *c = b.s.find("scenes\\geometry\\" + name + ".col");
                const bool ok = e && m.loadSlx(e->data);
                if (ok)
                    addModel(b, name, m, false);
                it = have.emplace(name, ok).first;
                ok ? made++ : missing++;
                b.t.drop("geometry\\" + name + ".col");
                Bytes col = c ? g1Collision(c->data) : Bytes();
                if (!col.empty())
                    b.t.put("geometry\\" + name + ".col", col);
                if (!ok || col.empty())
                    rt_log("[g1] %s: object %s: %s\n", b.scn.c_str(), name.c_str(),
                           !ok ? "no model"
                           : c ? "collision not supported"
                               : "no collision");
            }
            if (it->second)
                o += "[Model" + std::to_string(++n) + "]\r\n" + one;
        }
        one.clear();
        name.clear();
    };
    bool in = false;
    for (const std::string &l : lines(scn)) {
        if (!l.empty() && l[0] == '[') {
            end();
            in = !strncasecmp(l.c_str(), "[Model", 6);
        } else if (in && !l.empty() && l[0] != ';') {
            if (!strncasecmp(l.c_str(), "SLT=", 4))
                name = lower(stem(l.substr(4)));
            one += l + "\r\n";
        }
    }
    end();
    return "[StaticModels]\r\nNumberOfStaticModels=" + std::to_string(n) + "\r\n" + o;
}
// The finish gate. ATV Offroad Fury's program loads it by itself (scenes\geometry\fg<scene>, texture \fnshgate) and stands it on the
// ground at the .tdf file's finish; ATV Offroad Fury 2 wants a scene object with "natfgate" in its name.
static std::string finishGate(Build &b) {
    const std::string scene = b.e->scene, sc = scene.substr(scene.rfind('\\') + 1), name = b.scn + "natfgate";
    std::string from = "scenes\\geometry\\fg" + sc, tex = "fnshgate.ipu";
    Bytes model = g_g1.file(from + ".slx");
    if (model
            .empty()) { // the European disc has one per language: fgn18_e for nat18 (fgsx02_e for sx02), texture fgate_e
        from = "scenes\\geometry\\fg" + (sc.compare(0, 3, "nat") ? sc : "n" + sc.substr(3)) + "_e", tex = "fgate_e.ipu";
        model = g_g1.file(from + ".slx");
    }
    const G1Track &g = b.path;
    float y = 0;
    if (model.empty() || !g.finishWidth || !b.ground.height(g.finishPos[0], g.finishPos[2], y)) {
        rt_log("[g1] %s: no finish gate\n", b.scn.c_str());
        return "";
    }
    b.s.files.push_back({"scenes\\geometry\\" + name + ".slx", model});
    b.s.files.push_back({"scenes\\geometry\\" + name + ".col", g_g1.file(from + ".col")});
    b.s.files.push_back({tex, g_g1.file(tex)});
    return fmt("\r\n[Model9999]\r\nSLT=%s.slt\r\nPosition=%f,%f,%f\r\nUseLighting=T\r\nLookVector=%f,0.0,%"
               "f\r\nUpVector=0.0,1.0,0.0\r\nScale=1.0,1.0,1.0\r\n",
               name.c_str(), g.finishPos[0], y, g.finishPos[2], g.finishLook[0], g.finishLook[2]);
}
// plants: the .esb as it is; its species' models and the picture of the far ones
static void addPlants(Build &b, Bytes esb) {
    for (const ResEntry &e : std::vector<ResEntry>(b.s.files))
        if (ends(e.name, "lod.tga")) { // the .esb names this one itself
            const std::string tex = "eco\\textures\\" + stem(e.name);
            b.t.put(tex + ".psm", g1PlantShader(stem(e.name)));
            b.t.put(tex + ".pst", g1Texture(e.data));
        }
    for (const ResEntry &e : std::vector<ResEntry>(b.s.files)) {
        if (!ends(e.name, ".slt"))
            continue;
        G1Model m;
        if (m.loadSlt(e.data))
            addModel(b, stem(e.name), m, true);
        else
            rt_log("[g1] %s: plant %s: not readable\n", b.scn.c_str(), e.name.c_str());
    }
    b.t.put("tracks\\" + b.scn + "\\" + b.scn + ".esb", esb);
}

// takes out the objects of the archive's own track, and the textures that only they use: the game has room for a limited number
// of materials, and when it runs out the quads and the display are not drawn
static void dropObjects(Build &b, const std::string &scn2) {
    std::map<std::string, bool> models;
    for (const std::string &l : lines(scn2))
        if (!strncasecmp(l.c_str(), "SLT=", 4))
            models["geometry\\" + lower(stem(l.substr(4)))] = true;
    std::string gone, kept; // what the two kinds of files say
    auto &v = b.t.files;
    for (const ResEntry &f : v) {
        const bool model = models.count(lower(stem(f.name))) != 0;
        if (model || ends(f.name, ".psg") || ends(f.name, ".emt") || ends(f.name, ".prt") || ends(f.name, ".toy") ||
            ends(f.name, ".pb") || ends(f.name, ".ini"))
            (model ? gone : kept) += lower(std::string(f.data.begin(), f.data.end())) + "\n";
    }
    std::map<std::string, bool> textures;
    for (const ResEntry &f : v)
        if (ends(f.name, ".psm") && !strncasecmp(f.name.c_str(), "textures\\", 9)) {
            const std::string name = lower(stem(f.name.substr(9)));
            if (gone.find(name) != std::string::npos && kept.find(name) == std::string::npos)
                textures["textures\\" + name] = true;
        }
    const size_t before = v.size();
    v.erase(std::remove_if(v.begin(), v.end(),
                           [&](const ResEntry &f) {
                               return models.count(lower(stem(f.name))) || textures.count(lower(stem(f.name)));
                           }),
            v.end());
    rt_log("[g1] %s: took out %zu files of %s (%zu models, %zu textures)\n", b.scn.c_str(), before - v.size(),
           b.old.c_str(), models.size(), textures.size());
}

// ------------------------------------------------------------------ a whole archive
static void unit(float *v) {
    const float l = hypotf(v[0], v[2]);
    v[1] = 0;
    v[0] = l > 0 ? v[0] / l : 0, v[2] = l > 0 ? v[2] / l : 1;
}
static void setStart(Build &b, const std::string &s1) {
    const G1Track &g = b.path;
    if (b.e->kind == NATIONAL || b.e->kind == SUPERCROSS) {
        memcpy(b.start, g.startPos, 12), memcpy(b.look, g.startLook, 12);
    } else if (b.e->layout &&
               g.centre.size() > 2) { // the path is a ring; the last waypoint lies just before its first point
        b.start[0] = g.centre[0].x, b.start[2] = g.centre[0].z;
        size_t k = 1;
        while (k + 1 < g.centre.size() && hypotf(g.centre[k].x - b.start[0], g.centre[k].z - b.start[2]) < 5)
            k++;
        b.look[0] = g.centre[k].x - b.start[0], b.look[2] = g.centre[k].z - b.start[2];
    } else {
        sscanf(value(s1, "SceneInfo", "DefaultStartPosition").c_str(), "%f,%f,%f", &b.start[0], &b.start[1],
               &b.start[2]);
        sscanf(value(s1, "SceneInfo", "DefaultStartDirection").c_str(), "%f,%f,%f", &b.look[0], &b.look[1], &b.look[2]);
    }
    unit(b.look);
    if (!b.ground.height(b.start[0], b.start[2], b.start[1]))
        rt_log("[g1] %s: no ground under the start\n", b.scn.c_str());
}
// Two shots before a race: across the grid from ahead of it, then down the track from high above
static Bytes shot(Build &b, bool second, float view) {
    std::vector<G1Shot> v;
    const int n = second ? 90 : 120;
    for (int k = 0; k < n; k++) {
        const float t = (float)k / (n - 1), side[2] = {-b.look[2], b.look[0]};
        const float along = second ? -120 + 60 * t : 75 - 15 * t, across = second ? 20 - 20 * t : -35 + 70 * t,
                    up = second ? 70 - 25 * t : 14;
        const float to = second ? 60 : 0;
        G1Shot s;
        float g = b.start[1];
        s.pos[0] = b.start[0] + b.look[0] * along + side[0] * across;
        s.pos[2] = b.start[2] + b.look[2] * along + side[1] * across;
        b.ground.height(s.pos[0], s.pos[2], g);
        s.pos[1] = std::max(b.start[1] + up, g + 8);
        s.look[0] = b.start[0] + b.look[0] * to - s.pos[0];
        s.look[1] = b.start[1] + 4 - s.pos[1];
        s.look[2] = b.start[2] + b.look[2] * to - s.pos[2];
        const float l = sqrtf(s.look[0] * s.look[0] + s.look[1] * s.look[1] + s.look[2] * s.look[2]);
        for (float &x : s.look)
            x /= l;
        v.push_back(s);
    }
    for (int pass = 0; pass < 12; pass++) // the ground's bumps must not shake the camera
        for (int k = 1; k + 1 < n; k++)
            v[k].pos[1] = std::max(v[k].pos[1], (v[k - 1].pos[1] + v[k + 1].pos[1]) / 2);
    return g1Camera(v, view);
}
// Freestyle objectives want 13 green and 8 red targets; ATV Offroad Fury has none. They go on high spots of the ground that a quad gets to
// from the start without a climb, away from objects and from each other.
struct Spot {
    float x, y, z;
};
static std::vector<Spot> targets(const Build &b, const std::string &scn1) {
    const int N = 80, GREEN = 13, RED = 8; // cells each way from the start
    const float CELL = 16, STEEP = 0.5f;
    G1Terrain &g = const_cast<Build &>(b).ground;
    std::vector<Spot> objects;
    for (const std::string &l : lines(scn1)) {
        Spot p;
        if (sscanf(l.c_str(), "Position=%f,%f,%f", &p.x, &p.y, &p.z) == 3)
            objects.push_back(p);
    }
    const int W = 2 * N + 1;
    std::vector<float> h(W * W);
    std::vector<char> there(W * W), reached(W * W);
    auto x = [&](int k) {
        return b.start[0] + (k % W - N) * CELL;
    };
    auto z = [&](int k) {
        return b.start[2] + (k / W - N) * CELL;
    };
    for (int k = 0; k < W * W; k++) {
        float far = 0; // the ground must go on for a while around it
        there[k] = g.height(x(k), z(k), h[k]) && g.height(x(k) + 300, z(k), far) && g.height(x(k) - 300, z(k), far) &&
                   g.height(x(k), z(k) + 300, far) && g.height(x(k), z(k) - 300, far);
        for (const Spot &o : objects)
            if (hypotf(o.x - x(k), o.z - z(k)) < 40 &&
                hypotf(x(k) - b.start[0], z(k) - b.start[2]) > 100) // the start may be beside one
                there[k] = false;
    }
    std::vector<int> open = {N * W + N};
    reached[open[0]] = true;
    for (size_t n = 0; n < open.size(); n++) {
        const int k = open[n], cx = k % W, cz = k / W;
        const int next[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (auto &d : next) {
            const int nx = cx + d[0], nz = cz + d[1], q = nz * W + nx;
            if (nx < 1 || nz < 1 || nx >= W - 1 || nz >= W - 1 || reached[q] || !there[q] ||
                (there[k] && fabsf(h[q] - h[k]) > STEEP * CELL))
                continue;
            reached[q] = true;
            open.push_back(q);
        }
    }
    std::vector<std::pair<float, int>> high; // how much a cell stands above what is around it
    for (int k : open) {
        const int cx = k % W, cz = k / W;
        if (cx < 4 || cz < 4 || cx >= W - 4 || cz >= W - 4)
            continue;
        float around = 0, worst = 0;
        bool all = true;
        for (int d = -1; d <= 1; d++)
            for (int e = -1; e <= 1; e++) {
                around += h[k + (d * W + e) * 3] / 9;
                worst = std::max(worst, fabsf(h[k + d * W + e] - h[k]));
                all = all && there[k + (d * W + e) * 3] && reached[k + d * W + e];
            }
        if (all && worst < STEEP * CELL)
            high.push_back({h[k] - around, k});
    }
    std::sort(high.rbegin(), high.rend());
    std::vector<Spot> o;
    for (float apart = 150; apart > 20 && o.size() < (size_t)(GREEN + RED);
         apart *= 0.8f) { // closer together if there is too little room
        o.clear();
        for (int red = 0; red < 2; red++)
            for (const auto &c : high) {
                const Spot p = {x(c.second), h[c.second] + 5, z(c.second)};
                const float away = hypotf(p.x - b.start[0], p.z - b.start[2]);
                bool ok =
                    o.size() < (size_t)(red ? GREEN + RED : GREEN) && (red ? away > 400 : away > 100 && away < 900);
                for (const Spot &q : o)
                    ok = ok && hypotf(p.x - q.x, p.z - q.z) > apart;
                if (ok)
                    o.push_back(p);
            }
    }
    rt_log("[g1] %s: %zu targets, %zu cells to ride to\n", b.scn.c_str(), o.size(), open.size());
    return o;
}
// the .toy files of the green and the red targets: each has a trigger, a moving picture and an explosion
static std::string targetText(const std::string &toy, const std::vector<Spot> &spots, size_t first) {
    std::string o;
    size_t n = 0;
    for (const std::string &l : lines(toy)) {
        if (!l.empty() && l[0] == '[') {
            n = 0;
            for (const char *s : {"[Trigger%zu]", "[Animation%zu]", "[ParticleEmitter%zu]"})
                if (size_t k; sscanf(l.c_str(), s, &k) == 1 && l == fmt(s, k))
                    n = k;
        }
        const size_t eq = l.find('=');
        if (n && first + n <= spots.size() && (!l.compare(0, 9, "Position=") || !l.compare(0, 7, "Offset="))) {
            const Spot &p = spots[first + n - 1];
            const float at[3] = {p.x, p.y, p.z};
            o += l.substr(0, eq + 1) + place(at) + "\r\n";
        } else
            o += l + "\r\n";
    }
    return o;
}
static std::string objectiveText(const Build &b, const std::string &obj) {
    std::string o =
        withValue(withValue(obj, "DefaultStartPosition", place(b.start)), "DefaultStartDirection", place(b.look));
    for (size_t at; (at = o.find("=" + b.old)) != std::string::npos;) // TOYFile=env05gcp
        o.replace(at + 1, b.old.size(), b.scn);
    return o;
}

static bool buildTrack(const G1Entry &e, const std::string &archive) {
    const auto began = std::chrono::steady_clock::now();
    Build b;
    b.e = &e;
    b.scn = e.scn;
    b.s = g1Scene(e.scene);
    if (!b.t.load(g_disc.file(KIND[e.kind].like)) || b.s.files.empty()) {
        rt_log("[g1] %s or scene %s: not readable\n", KIND[e.kind].like, e.scene);
        return false;
    }
    std::string scn1, scn2, sceneName;
    for (const ResEntry &f : b.t.files) {
        if (ends(f.name, ".tr2"))
            b.old = f.name.substr(f.name.rfind('\\') + 1), b.old = b.old.substr(0, b.old.size() - 4);
        if (ends(f.name, ".scn"))
            scn2 = std::string(f.data.begin(), f.data.end());
    }
    dropObjects(b, scn2);
    const std::string folder = "tracks\\" + b.old + "\\", now = "tracks\\" + b.scn + "\\";
    // this game's scene under its new name, without its ground, plants, cameras and path
    for (ResEntry &f : b.t.files) {
        const size_t slash = f.name.rfind('\\') + 1;
        std::string dir = f.name.substr(0, slash), base = f.name.substr(slash);
        if (!strcasecmp(dir.substr(0, folder.size()).c_str(), folder.c_str()))
            dir = now + dir.substr(folder.size());
        else if (strcasecmp(dir.c_str(), "geometry\\"))
            continue;
        if (!strncasecmp(base.c_str(), b.old.c_str(), b.old.size()))
            base = b.scn + base.substr(b.old.size());
        f.name = dir + base;
    }
    b.t.files.erase(std::remove_if(b.t.files.begin(), b.t.files.end(),
                                   [](const ResEntry &f) {
                                       for (const char *x : {".tr2", ".esb", ".tv", ".wtt"})
                                           if (ends(f.name, x))
                                               return true;
                                       return lower(f.name).find("\\sigs\\") != std::string::npos; // the water's waves
                                   }),
                    b.t.files.end());

    const std::string tdf = e.layout ? fmt("%02d.tdf", e.layout) : std::string(".tdf");
    Bytes terrain, sky, plants;
    bool path = false;
    for (const ResEntry &f : b.s.files) {
        if (ends(f.name, ".tri"))
            terrain = f.data;
        else if (ends(f.name, ".cub"))
            sky = f.data;
        else if (ends(f.name, ".esb"))
            plants = f.data;
        else if (ends(f.name, ".scn"))
            scn1 = std::string(f.data.begin(), f.data.end());
        else if (e.kind != FREESTYLE && ends(f.name, tdf.c_str()))
            path = b.path.load(f.data);
    }
    if (scn1.empty() || !b.ground.load(terrain) || (e.kind != FREESTYLE && !path)) {
        rt_log("[g1] %s: scene %s is not complete (scene %d, ground %d, path %d)\n", e.scn, e.scene, !scn1.empty(),
               !terrain.empty(), path);
        return false;
    }
    setStart(b, scn1);
    if (e.kind == NATIONAL || e.kind == SUPERCROSS)
        b.path.startHeight(b.start[1]);
    b.t.put(now + b.scn + ".tri", terrain);
    const std::vector<Spot> spots = e.kind == FREESTYLE ? targets(b, scn1) : std::vector<Spot>();
    for (ResEntry &f : b.t.files) {
        if (ends(f.name, ".cub") && !sky.empty())
            f.data = sky;
        else if (ends(f.name, ".tdf"))
            f.data = b.path.data;
        else if (ends(f.name, ".wpt")) {
            const std::string scene = e.scene;
            f.data =
                g1Waypoints(g_g1.file("scenes\\enduro" + scene.substr(scene.find('\\')) + fmt("%02d.wpt", e.layout)));
            if (f.data.empty())
                rt_log("[g1] %s: no waypoints\n", e.scn);
        } else if (ends(f.name, "1.vub") || ends(f.name, "2.vub") || ends(f.name, "3.vub")) {
            float view = 65;
            if (f.data.size() >= 52)
                memcpy(&view, &f.data[48], 4);
            f.data = shot(b, ends(f.name, "2.vub"), view);
        } else if (ends(f.name, "gcp.toy") || ends(f.name, "rcp.toy"))
            f.data = bytes(targetText(text(&f), spots, ends(f.name, "rcp.toy") ? 13 : 0));
        else if (ends(f.name, ".obj"))
            f.data = bytes(objectiveText(b, text(&f)));
        else if (ends(f.name, ".toy"))
            f.data = bytes(toyText(b, text(&f), scn1));
        else if (ends(f.name, ".aud") && f.name.rfind(now, 0) == 0) {
            std::string aud = text(&f);
            for (const char *k : {"NumSoultreeSounds", "NumMaterialCollisionSounds"})
                aud = withValue(aud, k, "0");
            f.data = bytes(aud);
        } else if (ends(f.name, ".scn"))
            sceneName = f.name;
    }
    if (ResEntry *map = b.t.find(now + b.scn + "_r.pst")) {
        float left, bottom, size;
        Bytes pic = g1Map(b.path, map->data, left, bottom, size);
        if (!pic.empty()) {
            map->data = pic;
            if (ResEntry *psm = b.t.find(now + b.scn + "_r.psm"))
                psm->data = bytes(withValue(text(psm), "TextureMap_1", b.scn + "_r"));
            for (ResEntry &f : b.t.files)
                if (ends(f.name, ".toy") && text(&f).find("[Radar]") != std::string::npos) {
                    std::string y = withValue(text(&f), "Texture", b.scn + "_r");
                    y = withValue(y, "Left", std::to_string(left));
                    y = withValue(y, "Right", std::to_string(left + size));
                    y = withValue(y, "Bottom", std::to_string(bottom));
                    y = withValue(y, "Top", std::to_string(bottom + size));
                    f.data = bytes(y);
                }
        }
    }
    if (!plants.empty())
        addPlants(b, plants);
    int made = 0, missing = 0;
    const std::string gate = e.kind == NATIONAL || e.kind == SUPERCROSS ? finishGate(b) : "";
    const std::string models = addObjects(b, scn1 + gate, made, missing);
    b.t.put(sceneName, bytes(sceneText(b, scn1, scn2, !plants.empty(), models)));
    std::vector<u8> out = b.t.save();
    rt_log(
        "[g1] %s from %s: %d models, %d without, %zu + %zu materials, %zu files, %zu KB, %d ms\n", archive.c_str(),
        e.scene, made, missing, b.objects.size(), b.plants.size(), b.t.files.size(), out.size() / 1024,
        (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count());
    if (const char *d = getenv("ATV_G1DUMP"))
        if (FILE *f = fopen((std::string(d) + "\\" + archive.substr(archive.rfind('\\') + 1)).c_str(), "wb")) {
            fwrite(out.data(), 1, out.size(), f);
            fclose(f);
        }
    iso_overlay(archive, std::move(out));
    return true;
}

// ------------------------------------------------------------------ the quads
// ATV Offroad Fury 2 keeps settings of 26 quads by number, some of them in the middle of other data, so ATV Offroad Fury's quads have no numbers of
// their own there: each uses the number (and the bought parts) of the ATV Offroad Fury 2 quad that it is most like. For files they are number
// 27 and up. In the list (uiQuad.txt) they stand before this game's (g1order.cpp).
static const struct G1Quad {
    int model, skin, like;
    const char *name, *logo; // logo: one of ATV Offroad Fury 2's, or the words to draw
    u32 colour;
} QUADS[] = {
    {1, 1, 23, "Ravage Talon", "logo_talonblue", 0},       {1, 2, 23, "Ravage Hawk", "RAVAGE HAWK", 0xc03020},
    {1, 3, 23, "Ravage Eagle", "RAVAGE EAGLE", 0x3050a0},  {1, 4, 23, "Ravage DCX", "RAVAGE DCX", 0x404048},
    {1, 5, 23, "Ravage 1000", "RAVAGE 1000", 0xd07010},    {2, 1, 11, "Havoc Proformer", "PROFORMER", 0xb02020},
    {2, 2, 11, "Havoc Milan", "HAVOC MILAN", 0x3040a0},    {2, 3, 11, "Havoc Razor", "HAVOC RAZOR", 0x208030},
    {2, 4, 11, "Havoc Siege", "HAVOC SIEGE", 0x505058},    {3, 1, 5, "Honda 300EX (2001)", "logo_300ex", 0},
    {4, 1, 4, "Honda 400EX Red (2001)", "logo_400ex", 0},  {4, 2, 22, "Honda 400EX Yellow (2001)", "logo_400ex", 0},
    {5, 1, 3, "Kawasaki Mojave (2001)", "logo_mojave", 0}, {6, 1, 2, "Kawasaki Lakota", "LAKOTA", 0x3050a0},
    {7, 1, 7, "Yamaha Banshee Blue", "BANSHEE", 0x3040b0}, {7, 2, 7, "Yamaha Banshee White", "BANSHEE", 0x606068},
    {8, 1, 2, "Yamaha Blaster Blue", "BLASTER", 0x3040b0}, {8, 2, 2, "Yamaha Blaster White", "BLASTER", 0x606068},
    {9, 1, 7, "Yamaha Warrior Blue", "WARRIOR", 0x3040b0}, {9, 2, 7, "Yamaha Warrior White", "WARRIOR", 0x606068},
    {10, 1, 4, "Polaris 400", "POLARIS 400", 0xb02020},    {11, 1, 4, "Polaris 500", "POLARIS 500", 0xb02020},
};
enum {
    NUM_QUADS = sizeof QUADS / sizeof QUADS[0],
    QUAD_FILE = 27,
    QUAD_PLACE = 0,
    QUADS_THERE = 25,
    QUAD_LODS = 4
}; // places from 0
static std::string quadName(int k, const char *end) { // of a material
    return fmt("g1q%02d", QUAD_FILE + k) + end;
}
static std::string gameTwoQuad(int number, const char *end) {
    return fmt("QUAD\\BIKES%c\\ATV%02d%s.RES", number < 14 ? 'A' : 'B', number, end);
}
static ResFile gameOneQuad(const G1Quad &q) {
    ResFile r;
    r.load(g_g1.file(fmt("quad\\atv%02ds%02d.res", q.model, q.skin)));
    return r;
}
static std::string number(const std::string &s,
                          const char *key) { // value in a .phy file, without what is said about it
    for (const std::string &l : lines(s)) {
        const size_t eq = l.find('=');
        std::string k = l.substr(0, eq);
        while (!k.empty() && isspace((u8)k.back()))
            k.pop_back();
        if (eq == std::string::npos || strcasecmp(k.c_str(), key))
            continue;
        std::string v = l.substr(eq + 1, l.find(';') - eq - 1);
        while (!v.empty() && isspace((u8)v.back()))
            v.pop_back();
        while (!v.empty() && isspace((u8)v[0]))
            v.erase(0, 1);
        return v;
    }
    return "";
}
// ATV Offroad Fury's engine, tires and springs in the file of the ATV Offroad Fury 2 quad; both games give the two quads that they share the same ones
static std::string physics(const G1Quad &q, const std::string &one, std::string two) {
    std::vector<std::string> keys = {"Weight",
                                     "Compression",
                                     "DecompressionRate",
                                     "Spring",
                                     "Shock",
                                     "TireFriction",
                                     "PowerslideFriction",
                                     "BrakeFriction",
                                     "NumberOfRPMPoints",
                                     "NumberOfGears",
                                     "FinalGearRatio",
                                     "TransmissionLoss",
                                     "RampDownSpeed",
                                     "TopSpeed"};
    if (number(one, "NumberOfRPMPoints") != number(two, "NumberOfRPMPoints") ||
        number(one, "NumberOfGears") != number(two, "NumberOfGears"))
        return "";
    for (int n = 1; n <= 8; n++)
        for (const char *k : {"RPM", "HP", "GearRatio"})
            keys.push_back(k + std::to_string(n));
    for (const std::string &k : keys) {
        const std::string v = number(one, k.c_str());
        if (!v.empty())
            two = withValue(two, k.c_str(), v);
    }
    // how hard a landing may be: ATV Offroad Fury 2 is milder
    const float most = (float)atof(number(one, "VerticalFpsLimit").c_str()),
                fall = most > 80 ? most : std::min(most + 5, 84.f);
    if (most > 0) {
        two = withValue(two, "VerticalFpsLimit", fmt("%.1f", fall));
        two = withValue(two, "VerticalHardLandingFps", fmt("%.1f", fall - 4));
    }
    return withValue(two, "Name", std::string("\"") + q.name + "\"");
}
static const ResEntry *endingIn(const ResFile &r, const char *end) {
    for (const ResEntry &f : r.files)
        if (ends(f.name, end))
            return &f;
    return nullptr;
}
static void keep(const std::string &archive, ResFile &t, const char *what) {
    std::vector<u8> out = t.save();
    rt_log("[g1] %s: %s, %zu files, %zu KB\n", archive.c_str(), what, t.files.size(), out.size() / 1024);
    if (const char *d = getenv("ATV_G1DUMP"))
        if (FILE *f = fopen((std::string(d) + "\\" + archive.substr(archive.rfind('\\') + 1)).c_str(), "wb")) {
            fwrite(out.data(), 1, out.size(), f);
            fclose(f);
        }
    iso_overlay(archive, std::move(out));
}
// the race's archives of a quad: model and settings, then materials
static bool buildQuad(int k, const std::string &archive) {
    const G1Quad &q = QUADS[k];
    ResFile t, s = gameOneQuad(q);
    const std::string was = fmt("atv%02d", q.like), now = fmt("atv%02d", QUAD_FILE + k);
    G1Model m;
    const ResEntry *slb = endingIn(s, ".slb"), *phy = endingIn(s, ".phy");
    const ResEntry *like = t.load(g_disc.file(gameTwoQuad(q.like, ""))) ? t.find("quad\\" + was + ".psg") : nullptr;
    if (!slb || !phy || !like || !m.loadSlb(slb->data) || !m.asQuad(like->data)) {
        rt_log("[g1] quad %s: not readable\n", q.name);
        return false;
    }
    for (auto &l : m.lods)
        for (auto &mesh : l) // q01s01l2 -> g1q27m2
            mesh.texture = quadName(k, "m") + mesh.texture.back();
    for (ResEntry &f : t.files) {
        const size_t slash = f.name.rfind('\\') + 1;
        if (strncasecmp(f.name.c_str() + slash, was.c_str(), was.size()))
            continue;
        f.name = f.name.substr(0, slash) + now + f.name.substr(slash + was.size());
        if (ends(f.name, ".psg"))
            f.data = m.psg(now);
        else if (ends(f.name, ".phy")) {
            const std::string p = physics(q, text(phy), text(&f));
            if (p.empty())
                return false;
            f.data = bytes(p);
        } else if (ends(f.name, ".mcf"))
            f.data = bytes(withValue(withValue(text(&f), "SLTFile", now + ".Slt"), "VUTfilename", now + ".Vut"));
    }
    keep(archive, t, q.name);
    return true;
}
static bool buildQuadMaterials(int k, const std::string &archive) {
    const G1Quad &q = QUADS[k];
    ResFile t, s = gameOneQuad(q);
    if (!t.load(g_disc.file(gameTwoQuad(q.like, "_MT"))))
        return false;
    t.files.erase(std::remove_if(t.files.begin(), t.files.end(),
                                 [](const ResEntry &f) {
                                     const std::string n = lower(stem(f.name));
                                     return n != "textures\\arrow" && n != "textures\\treadmud";
                                 }),
                  t.files.end());
    int made = 0;
    for (int l = 1; l <= QUAD_LODS; l++) {
        const std::string end = std::to_string(l);
        const ResEntry *e = endingIn(s, fmt("q%02ds%02dl%d.ipu", q.model, q.skin, l).c_str());
        if (!e)
            continue;
        const std::string name = quadName(k, "m") + end, dirt = quadName(k, "d") + end;
        t.put("textures\\" + name + ".psm", g1QuadShader(name, dirt));
        t.put("textures\\" + name + ".pst", g1Texture(e->data));
        t.put("textures\\" + dirt + ".pst", g1Dirt(e->data));
        made++;
    }
    if (!made)
        return false;
    keep(archive, t, q.name);
    return true;
}
// the menus' model
static bool menuModel(const G1Quad &q, G1Model &m, Bytes &paint) {
    static ResFile models;
    if (models.files.empty())
        models.load(g_g1.file("UI\\UI3DRES.RES"));
    const ResEntry *e = endingIn(models, fmt("uiatv%02d.slx", q.model).c_str());
    paint = g_g1.file(fmt("u%02ds%02dl1.tga", q.model, q.skin));
    if (!e || paint.empty() || !m.loadSlx(e->data))
        return false;
    m.straighten();
    return true;
}
static bool buildMenuQuad(int k, const std::string &archive) {
    G1Model m;
    Bytes paint;
    ResFile t;
    if (!t.load(g_disc.file("UI\\RESOURCE\\QUAD\\ATV04.RES")) || !menuModel(QUADS[k], m, paint))
        return false;
    t.files.clear();
    const std::string name = quadName(k, "ui"), model = fmt("atv%02d", QUAD_FILE + k);
    for (auto &l : m.lods)
        for (auto &mesh : l)
            mesh.texture = name;
    t.put("ui\\frontend\\geometry\\" + model + ".psg", m.psg(model));
    t.put("ui\\frontend\\textures\\" + name + ".psm", g1MenuShader(name));
    t.put("ui\\frontend\\textures\\" + name + ".pst", g1Texture(paint));
    keep(archive, t, QUADS[k].name);
    return true;
}
static std::string logoName(int k) {
    return strncmp(QUADS[k].logo, "logo_", 5) ? "logo_" + quadName(k, "") : QUADS[k].logo;
}
// the list of quads with the pictures that it names; the page with all quads has its own copies of the logos ("_m")
static bool addQuads(const std::string &archive, bool list) {
    ResFile t;
    const std::string end = list ? "" : "_m", dir = "ui\\frontend\\textures\\";
    ResEntry *txt = t.load(g_disc.file(archive)) ? t.find("ui\\frontend\\uiQuad.txt") : nullptr;
    const ResEntry *logo = t.find(dir + "logo_400ex" + end + ".psm"), *multi = t.find(dir + "multi_atv04.psm");
    if (!logo || (list && (!txt || !multi))) {
        rt_log("[g1] %s: not as expected\n", archive.c_str());
        return false;
    }
    const std::string logoShader = text(logo), multiShader = text(multi);
    std::string mine;
    for (int k = 0; k < NUM_QUADS; k++) {
        const G1Quad &q = QUADS[k];
        if (logoName(k) != q.logo) {
            t.put(dir + logoName(k) + end + ".psm", bytes(withValue(logoShader, "TextureMap_1", logoName(k) + end)));
            t.put(dir + logoName(k) + end + ".pst", g1Logo(q.logo, q.colour));
        }
        if (!list)
            continue;
        G1Model m;
        Bytes paint;
        const ResFile one = gameOneQuad(q);
        const std::string phy = text(endingIn(one, ".phy")), model = fmt("atv%02d", QUAD_FILE + k);
        if (phy.empty() || !menuModel(q, m, paint)) {
            rt_log("[g1] quad %s: not complete\n", q.name);
            return false;
        }
        t.put(dir + "multi_" + model + ".psm", bytes(withValue(multiShader, "TextureMap_1", "multi_" + model)));
        t.put(dir + "multi_" + model + ".pst", g1QuadPicture(m, paint));
        auto v = [&](const char *key) {
            return (float)atof(number(phy, key).c_str());
        };
        float hp = 0;
        for (int n = 1; n <= 8; n++)
            hp = std::max(hp, v(("HP" + std::to_string(n)).c_str()));
        auto bar = [](float f) {
            return std::clamp(f, 0.1f, 1.f);
        }; // set so that the quads of both games compare
        mine += fmt("[Quad%d]\r\n\r\nSLT = %s.slt\r\nMpSLT = %s.slt\r\nName = \"%s\"\r\nImage = %s\r\nAccess = "
                    "1\r\nIngameID = %d\r\n",
                    QUAD_PLACE + k + 1, model.c_str(), model.c_str(), q.name, logoName(k).c_str(), q.like);
        mine += fmt("Engine_Range = %.2f\r\nTraction_Range = %.2f\r\nSuspension_Range = %.2f\r\nPoints = 1000\r\n\r\n",
                    bar(0.45f + (v("TopSpeed") - 55) / 55 * 0.4f + (hp - 47) / 18 * 0.15f),
                    bar(0.25f + (v("TireFriction") - 0.75f) / 0.95f * 0.55f),
                    bar(0.35f + (v("VerticalFpsLimit") - 65) / 25 * 0.65f));
    }
    if (list) {
        std::string o, s = text(t.find("ui\\frontend\\uiQuad.txt"));
        if (atoi(value(s, "General", "NumQuads").c_str()) != QUADS_THERE)
            return false;
        for (const std::string &l : lines(withValue(s, "NumQuads", std::to_string(QUADS_THERE + NUM_QUADS)))) {
            int n;
            if (sscanf(l.c_str(), "[Quad%d]", &n) != 1 || n <= QUAD_PLACE) {
                o += l + "\r\n";
                continue;
            }
            if (n == QUAD_PLACE + 1)
                o += mine;
            o += fmt("[Quad%d]\r\n", n + NUM_QUADS);
        }
        t.find("ui\\frontend\\uiQuad.txt")->data = bytes(o);
    }
    keep(archive, t, list ? "quad list" : "logos");
    return true;
}
// For the game's own lists and saves (g1save.cpp): place in the list (from 0) -> which of ATV Offroad Fury's quads, -1: none
static bool g_ready = false, g_quads = false;
int g1_quad(int place) {
    return g_quads && place >= QUAD_PLACE && place < QUAD_PLACE + NUM_QUADS ? place - QUAD_PLACE : -1;
}
int g1_quads() {
    return g_quads ? NUM_QUADS : 0;
}
int g1_quadPlace() {
    return QUAD_PLACE;
}
int g1_quadLike(int k) {
    return QUADS[k].like;
}
int g1_quadFile(int k) {
    return QUAD_FILE + k;
}

// ------------------------------------------------------------------ when the program starts, and when it asks for a file
// The material list is also the drawing order: objects go after "textures\pallet", plants (far ones first) after
// "eco\textures\decidous".
static const char *const FAR_PLANTS[] = {"end01lod", "end02lod", "end03lod", "nat01lod", "nat05lod", "nat08lod",
                                         "nat09lod", "dune_lod", "nat11lod", "dirt_lod", "nat13lod", "nat14lod",
                                         "nat15lod", "nat18lod", "stu01lod", "stu02lod"};
static bool addMaterials() {
    const std::string archive = "STARTEVT.RES";
    ResFile t;
    ResEntry *e = t.load(g_disc.file(archive)) ? t.find("startevt\\matstr.txt") : nullptr;
    if (!e) {
        rt_log("[g1] no material list\n");
        return false;
    }
    std::string objects, plants, quads, maps, o;
    for (const G1Entry &e : TRACKS)
        maps += fmt("tracks\\%s\\%s_r\r\n", e.scn, e.scn);
    for (const char *n : FAR_PLANTS)
        plants += std::string("eco\\textures\\") + n + "\r\n";
    for (int k = 0; k < PLANT_MATERIALS; k++)
        plants += "eco\\textures\\" + materialName(true, k) + "\r\n";
    for (int k = 0; k < OBJECT_MATERIALS; k++)
        objects += "textures\\" + materialName(false, k) + "\r\n";
    for (int k = 0; k < NUM_QUADS; k++)
        for (int l = 1; l <= QUAD_LODS; l++)
            quads += "textures\\" + quadName(k, "m") + std::to_string(l) + "\r\n";
    for (const std::string &l : lines(text(e))) {
        o += l + "\r\n";
        for (auto &w :
             {std::make_pair("textures\\q26s01m2", &quads), std::make_pair("tracks\\sx16\\sx16_r", &maps),
              std::make_pair("textures\\pallet", &objects), std::make_pair("eco\\textures\\decidous", &plants)})
            if (!strcasecmp(l.c_str(), w.first)) {
                o += *w.second;
                w.second->clear(); // some names are there twice
            }
    }
    if (!objects.empty() || !plants.empty() || !quads.empty() || !maps.empty())
        return false;
    e->data = bytes(o);
    iso_overlay(archive, t.save());
    return true;
}
// Tracks.dat: the tracks after this game's own ones of their kind; uimatstr.txt: their pictures' materials
static std::string picture(const G1Entry &e) {
    return std::string("trk_") + e.scn + "_";
}
static int g_original[KINDS]; // how many tracks the game has of each kind
static bool addMenu() {
    const std::string archive = "STARTAPP.RES";
    ResFile t;
    const bool ok = t.load(g_disc.file(archive));
    ResEntry *dat = ok ? t.find("ui\\frontend\\Tracks.dat") : nullptr,
             *mat = ok ? t.find("ui\\frontend\\uimatstr.txt") : nullptr;
    if (!dat || !mat) {
        rt_log("[g1] no track list\n");
        return false;
    }
    std::string s = text(dat), names = text(mat);
    while (!names.empty() && (isspace((u8)names.back()) || !names.back()))
        names.pop_back();
    names += "\r\n";
    const char *first = getenv("ATV_G1FIRST");
    for (int kind = 0; kind < KINDS; kind++) {
        int n = atoi(value(s, "General", KIND[kind].count).c_str());
        if (n <= 0)
            return false;
        g_original[kind] = n;
        for (const G1Entry &e : TRACKS) {
            if (e.kind != kind)
                continue;
            const std::string list = KIND[kind].list;
            std::string number = std::to_string(++n);
            if (first && !strcmp(first, e.scn)) { // development: change places with the first one
                for (const char *end : {"]"}) {
                    const size_t at = s.find("[" + list + "1" + end);
                    if (at != std::string::npos)
                        s.replace(at, list.size() + 3, "[" + list + number + end);
                }
                number = "1";
            }
            s += "\r\n[" + list + number + "]\r\nscn=" + e.scn + "\r\nname=\"" + e.name +
                 "\"\r\naccess=1\r\nimage=" + picture(e) + "\r\npoints=0\r\n";
            if (kind == FREESTYLE)
                s += "numPointObjectives=3\r\npointObjective1=10000\r\npointObjective2=25000\r\npointObjective3="
                     "50000\r\n";
            for (const char *part : {"a", "b"})
                names += "ui\\frontend\\textures\\" + picture(e) + part + "\r\n";
            names += std::string("ui\\frontend\\textures\\pe_") + e.scn + "\r\n"; // in the profile's pages
        }
        s = withValue(s, KIND[kind].count, std::to_string(n));
    }
    std::string o, models, pictures, logos; // the quads' beside this game's quads': the list is also the drawing order
    for (int k = 0; k < NUM_QUADS; k++) {
        models += "ui\\frontend\\textures\\" + quadName(k, "ui") + "\r\n";
        pictures += "ui\\frontend\\textures\\multi_" + fmt("atv%02d", QUAD_FILE + k) + "\r\n";
        if (logoName(k) != QUADS[k].logo)
            for (const char *end : {"", "_m"})
                logos += "ui\\frontend\\textures\\" + logoName(k) + end + "\r\n";
    }
    for (const std::string &l : lines(names)) {
        o += l + "\r\n";
        for (auto &w : {std::make_pair("q04s01m2", &models), std::make_pair("multi_atv26", &pictures),
                        std::make_pair("logo_talonblue_m", &logos)})
            if (!strcasecmp(l.c_str(), (std::string("ui\\frontend\\textures\\") + w.first).c_str())) {
                o += *w.second;
                w.second->clear();
            }
    }
    if (!models.empty() || !pictures.empty() || !logos.empty())
        return false;
    // the same list is in a second archive, read when the menus come back after a race
    const std::string again = "UI\\RESOURCE\\LOADUI.RES";
    ResFile t2;
    ResEntry *mat2 = t2.load(g_disc.file(again)) ? t2.find("ui\\frontend\\uimatstr.txt") : nullptr;
    if (!mat2 || mat2->data != mat->data) {
        rt_log("[g1] %s: not as expected\n", again.c_str());
        return false;
    }
    dat->data = bytes(s);
    mat->data = mat2->data = bytes(o);
    iso_overlay(archive, t.save());
    iso_overlay(again, t2.save());
    return true;
}
// ATV Offroad Fury's loading screen (map over a picture), or the clean picture inside the frame of its rider page
static Bytes screen(const G1Entry &e, bool clean, const int (&to)[4], int part, int w, int h, bool framed = false) {
    std::string scene = e.scene;
    scene = scene.substr(scene.rfind('\\') + 1);
    const std::string name = (clean ? "rp_" : "ld_") + scene;
    ResFile r;
    if (!r.load(g_g1.file("ui\\" + name + ".res")))
        return {};
    ResEntry *p = r.find("ui\\" + name + ".tga");
    if (!p)
        return {};
    int from[4] = {0, 0, 640, 448};
    if (clean)
        from[0] = 108, from[1] = 44, from[2] = 424, from[3] = 294;
    if (part) { // menu pictures are 369 x 256, the last 113 columns in a file of their own
        const int all = from[2], left = all * 256 / 369;
        from[0] += part == 1 ? 0 : left;
        from[2] = part == 1 ? left : all - left;
    }
    return g1Screen(p->data, from, to, w, h, framed);
}
static bool buildPictures(int kind, const std::string &archive) {
    ResFile t;
    if (!t.load(g_disc.file(archive)) || t.files.empty())
        return false;
    std::string like;
    for (const ResEntry &f : t.files)
        if (ends(f.name, "_a.psm"))
            like = text(&f);
    for (const G1Entry &e : TRACKS) {
        if (e.kind != kind)
            continue;
        const bool clean = kind >= ENDURO_SHORT;
        const int whole[4] = {0, 0, 256, 256}, rest[4] = {0, 0, 113, 256};
        for (int part = 1; part <= 2; part++) {
            const std::string name = picture(e) + (part == 1 ? "a" : "b");
            t.put("ui\\frontend\\textures\\" + name + ".psm", bytes(withValue(like, "TextureMap_1", name)));
            t.put("ui\\frontend\\textures\\" + name + ".pst",
                  screen(e, clean, part == 1 ? whole : rest, part, part == 1 ? 256 : 128, 256));
        }
    }
    iso_overlay(archive, t.save());
    return true;
}
// the pictures shown while a track loads: this game's archive with one picture, ATV Offroad Fury's own loading screen
static bool buildLoading(const G1Entry &e, const std::string &archive) {
    static const char *const LIKE[KINDS] = {"ENVB\\E05_NAT", "SX\\S01_NAT", "ENVB\\E05_ENDS", "ENVB\\E05_ENDL",
                                            "ENVB\\E05_NAT"};
    ResFile t;
    if (!t.load(g_disc.file("UI\\LOADICON\\" + std::string(LIKE[e.kind]) + ".LSI")))
        return false;
    const int to[4] = {2, 2, 252, 176};
    for (int k = 2; k <= 7; k++) {
        ResEntry *f = t.find("frame0" + std::to_string(k) + ".pst");
        Bytes b = f ? screen(e, e.kind >= ENDURO_SHORT && k % 2, to, 0, 256, 256) : Bytes();
        if (b.empty())
            return false;
        f->data = b;
    }
    iso_overlay(archive, t.save());
    return true;
}
// The profile's pages with one row for each track of a list ("View Current Profile", "Unlock Items"), and the page with the quads
// to buy: the game fills as many rows as the list is long and stops on a row that is not there. ATV Offroad Fury's get rows made like the
// first one, with a picture of their own. They are the first rows.
static std::string pagePart(const std::string &s, const std::string &head) { // "[head]" up to the next one
    const size_t at = s.find(head + "\r\n");
    if (at == std::string::npos)
        return "";
    const size_t end = s.find("\r\n[", at);
    return s.substr(at, end == std::string::npos ? end : end + 2 - at);
}
static std::string pagePicture(const G1Entry &e) {
    return std::string("pe_") + e.scn;
}
static bool addRows(const std::string &archive, const std::string &page, const std::vector<std::string> &pictures,
                    ResFile &t) {
    const std::string dir = "ui\\frontend\\UIPages\\" + page + "\\";
    ResEntry *dat = t.find(dir + page + ".dat"), *wid = t.find(dir + "Widgets.dat");
    if (!dat || !wid)
        return false;
    std::string p = text(dat), w = text(wid), controls, widgets;
    for (std::string *s : {&p, &w})
        while (!s->empty() && (isspace((u8)s->back()) || !s->back()))
            s->pop_back();
    p += "\r\n", w += "\r\n";
    auto all = [](const std::string &s, const char *section, const char *key) {
        return atoi(value(s, section, key).c_str());
    };
    const int rows = all(p, "Group 1", "NumberOfControls"), numControls = all(p, "PageInfo", "NumberOfControls"),
              numWidgets = all(p, "PageInfo", "NumberOfWidgets");
    const int each = all(p, "Control 1", "NumberOfWidgets");
    if (rows <= 0 || each <= 0 || numWidgets <= 0 || numWidgets != all(w, "General", "NumberOfWidgets"))
        return false;
    int control = numControls, widget = numWidgets; // controls are numbered from 0, so this is the last one there is
    std::vector<int> ids;
    for (const std::string &picture : pictures) {
        ids.push_back(++control);
        controls += fmt("[Control %d]\r\nNumberOfWidgets=%d\r\n", control, each);
        bool icon = false;
        for (int k = 1; k <= each; k++) {
            const std::string head = "[Widget " + value(p, "Control 1", ("WidgetID" + std::to_string(k)).c_str()) + "]";
            std::string one = pagePart(w, head);
            if (one.empty())
                return false;
            one.replace(0, head.size(), fmt("[Widget %d]", ++widget));
            const size_t at = one.find("\r\nTexture=");
            if (at != std::string::npos) {
                const size_t from = at + 10;
                one.replace(from, one.find("\r\n", from) - from, picture);
                icon = true;
            }
            widgets += one;
            controls += fmt("WidgetID%d=%d\r\n", k, widget);
        }
        if (!icon)
            return false;
    }
    std::vector<int> order;
    for (int k = 1; k <= rows; k++)
        order.push_back(atoi(value(p, "Group 1", ("ControlID" + std::to_string(k)).c_str()).c_str()));
    order.insert(order.begin(), ids.begin(), ids.end());
    std::string group = pagePart(p, "[Group 1]"), now;
    const size_t at = p.find(group);
    if (group.empty())
        return false;
    for (const std::string &l : lines(group)) {
        if (!l.compare(0, 9, "ControlID"))
            continue;
        if (!l.compare(0, 17, "NumberOfControls=")) {
            now += fmt("NumberOfControls=%d\r\n", (int)order.size());
            for (size_t k = 0; k < order.size(); k++)
                now += fmt("ControlID%d=%d\r\n", (int)k + 1, order[k]);
        } else if (!l.empty())
            now += l + "\r\n";
    }
    p.replace(at, group.size(), now);
    // the first of each key in the page file is the page's own
    for (auto &n : {std::make_pair("NumberOfControls=", control), std::make_pair("NumberOfWidgets=", widget)}) {
        const size_t from = p.find(n.first) + strlen(n.first);
        p.replace(from, p.find("\r\n", from) - from, std::to_string(n.second));
    }
    const size_t general = w.find("[General]\r\n"), count = w.find("NumberOfWidgets=", general) + 16;
    if (general == std::string::npos)
        return false;
    w.replace(count, w.find("\r\n", count) - count, std::to_string(widget));
    w.insert(general, widgets);
    p += controls;
    dat->data = bytes(p);
    wid->data = bytes(w);
    rt_log("[g1] %s: %d rows, %d of them for ATV Offroad Fury's\n", page.c_str(), (int)order.size(), (int)ids.size());
    return true;
}
static const struct {
    const char *archive, *page;
    int kind; // -1: quads
} ROW_PAGES[] = {
    {"PAGEA\\PAGE27.RES", "ProfileView_NatsAm", NATIONAL},
    {"PAGEA\\PAGE29.RES", "ProfileView_EnduroAm", ENDURO_SHORT},
    {"PAGEA\\PAGE30.RES", "ProfileView_EnduroPro", ENDURO_LONG},
    {"PAGEB\\PAGE31.RES", "ProfileView_SxAm", SUPERCROSS},
    {"PAGEB\\PAGE33.RES", "ProfileView_StuntAm", FREESTYLE},
    {"PAGEB\\PAGE37.RES", "ProfileStore_NatsAm", NATIONAL},
    {"PAGEB\\PAGE39.RES", "ProfileStore_EnduroAm", ENDURO_SHORT},
    {"PAGEB\\PAGE40.RES", "ProfileStore_EnduroPro", ENDURO_LONG},
    {"PAGEB\\PAGE41.RES", "ProfileStore_SxAm", SUPERCROSS},
    {"PAGEB\\PAGE43.RES", "ProfileStore_StuntAm", FREESTYLE},
    {"PAGEB\\PAGE47.RES", "ProfileStore_ATV", -1},
};
static bool buildRows(const std::string &archive, const std::string &page, int kind) {
    ResFile t;
    if (!t.load(g_disc.file(archive)))
        return false;
    std::vector<std::string> pictures;
    if (kind < 0)
        for (int k = 0; k < NUM_QUADS; k++)
            pictures.push_back("multi_" + fmt("atv%02d", QUAD_FILE + k)); // in quadinfo.res
    else {
        std::string like;
        for (const ResEntry &f : t.files)
            if (f.name.find("\\pe_") != std::string::npos && ends(f.name, ".psm"))
                like = text(&f);
        if (like.empty())
            return false;
        for (const G1Entry &e : TRACKS) {
            if (e.kind != kind)
                continue;
            const int whole[4] = {0, 0, 128, 90};
            const std::string name = pagePicture(e), file = "ui\\frontend\\textures\\" + name;
            const Bytes b = screen(e, kind >= ENDURO_SHORT, whole, 0, 128, 128, true);
            if (b.empty())
                return false;
            t.put(file + ".psm", bytes(withValue(like, "TextureMap_1", name)));
            t.put(file + ".pst", b);
            pictures.push_back(name);
        }
    }
    if (!addRows(archive, page, pictures, t)) {
        rt_log("[g1] %s: not as expected\n", archive.c_str());
        return false;
    }
    iso_overlay(archive, t.save());
    return true;
}
// for the game's track lists by number (g1save.cpp)
static int kindOf(int list) {
    static const int LIST[KINDS] = {5, 6, 0, 1, 3}; // in the order of KIND
    for (int k = 0; k < KINDS; k++)
        if (LIST[k] == list)
            return k;
    return -1;
}
int g1_original(int list) {
    const int kind = g_ready ? kindOf(list) : -1;
    return kind < 0 ? -1 : g_original[kind];
}
std::string g1_scn(int list, int k) {
    const int kind = kindOf(list);
    for (const G1Entry &e : TRACKS)
        if (e.kind == kind && k-- == g_original[kind])
            return e.scn;
    return "?";
}
bool g1_track(const std::string &scn) {
    for (const G1Entry &e : TRACKS)
        if (g_ready && !strcasecmp(scn.c_str(), e.scn))
            return true;
    return false;
}
bool g1_provide(const std::string &name) { // upper case; makes the file if it is one of ATV Offroad Fury's
    static std::vector<std::string> made;
    if (!g_ready)
        return false;
    const bool loading = !name.compare(0, 12, "UI\\LOADICON\\") && ends(name, ".LSI");
    if (!name.compare(0, 15, "UI\\RESOURCE\\TP\\"))
        for (int kind = 0; kind < KINDS; kind++)
            if (ends(name, (std::string("\\") + KIND[kind].pictures + ".RES").c_str())) {
                static bool have[KINDS];
                return have[kind] || (have[kind] = buildPictures(kind, name));
            }
    if (!name.compare(0, 16, "UI\\RESOURCE\\PAGE"))
        for (const auto &r : ROW_PAGES)
            if (ends(name, r.archive)) {
                static std::map<std::string, bool> rows;
                auto it = rows.find(name);
                if (it == rows.end())
                    it = rows.emplace(name, (r.kind >= 0 || g_quads) && buildRows(name, r.page, r.kind)).first;
                return it->second;
            }
    static std::map<std::string, bool> quads; // the files of quads, kept: they are small, and a race reads several
    if (!name.compare(0, 20, "UI\\RESOURCE\\QUADINFO") || ends(name, "\\PAGE08.RES") ||
        !name.compare(0, 17, "UI\\RESOURCE\\QUAD\\") || !name.compare(0, 12, "QUAD\\BIKESB\\")) {
        int n = 0;
        const bool list = ends(name, "\\QUADINFO.RES"),
                   model = sscanf(name.substr(name.rfind('\\') + 1).c_str(), "ATV%d", &n) == 1;
        const int k = n - QUAD_FILE;
        if (!list && !ends(name, "\\PAGE08.RES") && (!model || k < 0 || k >= NUM_QUADS))
            return false;
        if (list || !g_quads)
            return list && g_quads; // made when the program started
        auto it = quads.find(name);
        if (it == quads.end())
            it = quads
                     .emplace(name, !model                  ? addQuads(name, false)
                                    : name[0] == 'U'        ? buildMenuQuad(k, name)
                                    : ends(name, "_MT.RES") ? buildQuadMaterials(k, name)
                                                            : buildQuad(k, name))
                     .first;
        return it->second;
    }
    if (!loading && name.compare(0, 13, "TRACKS\\TRACKS"))
        return false;
    for (const G1Entry &e : TRACKS) {
        const char first = (char)toupper((u8)e.scn[0]);
        const std::string number = std::string(e.scn).substr(strcspn(e.scn, "0123456789"));
        if (!ends(name, fmt("\\%c%s_%s.%s", first, number.c_str(), KIND[e.kind].mode, loading ? "LSI" : "RES").c_str()))
            continue;
        if (loading)
            return buildLoading(e, name);
        if (std::find(made.begin(), made.end(), name) != made.end())
            return true;
        if (!buildTrack(e, name))
            return false;
        made.push_back(name);
        if (made.size() > 2) { // the track before the last one is not being read any more
            iso_overlay_drop(made[0]);
            made.erase(made.begin());
        }
        return true;
    }
    return false;
}
bool g1_isDisc(const std::string &image) {
    Iso one;
    u32 lsn, size;
    const bool ok = one.open(image) && one.find("UI\\UI3DRES.RES", lsn, size) &&
                    one.find("SCENES\\NATIONAL\\NAT0101.RES", lsn, size);
    if (one.f)
        fclose(one.f);
    return ok;
}
static bool openDisc(const std::string &image) { // if it is ATV Offroad Fury's
    const bool ok = g1_isDisc(image) && g_g1.open(image);
    if (ok)
        rt_log("[g1] disc image %s\n", image.c_str());
    return ok;
}
std::string window_iso1_path(); // window.cpp
std::string window_ask_iso1();
// ATV Offroad Fury's disc image: ATV_G1ISO; the one chosen before (atv.cfg); any .iso in the program's folder or beside this game's image
// that turns out to be it; or the player is asked, unless they said not to
static bool findDisc(const std::string &gameTwo) {
    if (const char *image = getenv("ATV_G1ISO")) {
        if (openDisc(image))
            return true;
        rt_log("[g1] not ATV Offroad Fury: %s\n", image);
        return false;
    }
    if (getenv("ATV_TEST") && !getenv("ATV_G1FIND"))
        return false;
    const std::string chosen = window_iso1_path();
    if (!chosen.empty() && chosen != "none") {
        if (openDisc(chosen))
            return true;
        rt_log("[g1] the chosen disc image is not there any more: %s\n", chosen.c_str());
    }
    std::error_code ec;
    const fs::path two = gameTwo;
    for (const fs::path &dir : {fs::path("."), two.parent_path()})
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
            if (!strcasecmp(it->path().extension().string().c_str(), ".iso") && !fs::equivalent(it->path(), two, ec) &&
                openDisc(it->path().string()))
                return true;
    const std::string image = window_ask_iso1();
    if (!image.empty() && openDisc(image))
        return true;
    rt_log("[g1] no ATV Offroad Fury disc image\n");
    return false;
}
static bool g_have = false;
bool g1_present() {
    return g_quads;
}
void g1_find(const std::string &gameTwo) { // before there is a window, as the player may be asked
    g_have = findDisc(gameTwo);
}
Iso *g1_iso() {
    return g_have ? &g_g1 : nullptr;
}
void g1_music(); // g1music.cpp
void g1_init() {
    if (!g_have)
        return;
    const auto began = std::chrono::steady_clock::now();
    g_ready = addMaterials() && addMenu();
    g_quads = g_ready && addQuads("UI\\RESOURCE\\QUADINFO.RES", true);
    g1_music(); // after the others: it adds to an archive that they also change
    rt_log(
        "[g1] start: %d ms\n",
        (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count());
    rt_log("[g1] %s\n", g_quads   ? "ATV Offroad Fury's tracks and quads are in the menus"
                        : g_ready ? "ATV Offroad Fury's tracks are in the menus, its quads are not"
                                  : "not used");
}
