// Pads (libpad, libmtap) for ATV Offroad Fury: up to four DualShock 2s on a multitap in port 1 (players 1-4 in its slots A-D);
// with player 2 missing from the multitap the game looks in port 2, which is player 2 as well.
// Outside split screen player 1 is the keyboard and every gamepad (XInput or PS5, dualsense.cpp). In split screen each device
// is one player (see "who plays with what").
// Keyboard and gamepads only count while the game window is in front.
//   dpad = arrows   left stick = A/D (steer), W/S (lean)   right stick = I/J/K/L
//   Cross X  Circle E  Square Z  Triangle C   L1 Q  R1 R  L2 1  R2 3  L3 F  R3 V   Start Enter  Select Backspace
// The pads report pressure-sensitive buttons (DualShock 2 pressure mode, which ATV turns on): pressed buttons read full
// pressure, the gamepad triggers give real L2/R2 pressure.
// Test runs (ATV_TEST set): no controller is opened or read and nothing rumbles; only ATV_INPUT scripts press buttons.
//   ATV_INPUT="600-606:start,900-904:cross,1000-1100:lx-" (VBLANK ranges; sticks lx- lx+ ly- ly+ rx- rx+ ry- ry+, '-' = left/up);
//   ATV_INPUT2..ATV_INPUT4: players 2-4.
#include "rt.h"
#include "hle_names.h"
#include "dualsense.h"
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <xinput.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define HLE(name) void H_##name(R5900 *c)
#define A(n) arg(c, n)

enum : u16 {
    SELECT = 1,
    L3 = 2,
    R3 = 4,
    START = 8,
    UP = 0x10,
    RIGHT = 0x20,
    DOWN = 0x40,
    LEFT = 0x80,
    L2 = 0x100,
    R2 = 0x200,
    L1 = 0x400,
    R1 = 0x800,
    TRI = 0x1000,
    CIRC = 0x2000,
    CROSS = 0x4000,
    SQUARE = 0x8000
};
struct PadState {
    u16 btn = 0; // pressed = 1
    u8 stick[4] = {0x80, 0x80, 0x80, 0x80}; // RX RY LX LY, 0 = left/up
    u8 l2 = 0, r2 = 0; // analog triggers (0 = take the button)
};
enum { PLAYERS = 4 };
extern int g_vblankCount;
static const bool g_test = getenv("ATV_TEST") != nullptr;

// --------------------------------------------------------------- devices: XInput users 0-3 are 0-3, PS5 controllers 0-3 are 4-7, keyboard 8
enum { DEV_X = 0, DEV_DS = 4, DEV_KB = 8, DEVS = 9 };
static PadState g_dev[DEVS];
static bool g_devOn[DEVS];
static int g_owner[PLAYERS] = {-1, -1, -1, -1};
static DWORD(WINAPI *xGet)(DWORD, XINPUT_STATE *);
static DWORD(WINAPI *xSet)(DWORD, XINPUT_VIBRATION *);

static u8 axis(int v, bool invert) { // -32768..32767 -> 0..255
    int r = (v + 32768) >> 8;
    return (u8)(invert ? 255 - r : r);
}
static void readXInput() {
    static bool loaded = false;
    static ULONGLONG nextScan = 0;
    if (!loaded) {
        loaded = true;
        HMODULE m = LoadLibraryA("xinput1_4.dll");
        if (!m)
            m = LoadLibraryA("xinput9_1_0.dll");
        if (m) {
            xGet = (decltype(xGet))(void *)GetProcAddress(m, "XInputGetState");
            xSet = (decltype(xSet))(void *)GetProcAddress(m, "XInputSetState");
        } else
            rt_log("[pad] XInput not available\n");
    }
    if (!xGet)
        return;
    ULONGLONG now = GetTickCount64();
    bool scan = now >= nextScan; // probing empty users is slow: every 2 s
    if (scan)
        nextScan = now + 2000;
    for (int u = 0; u < 4; u++) {
        bool &on = g_devOn[DEV_X + u];
        if (!on && !scan)
            continue;
        XINPUT_STATE st = {};
        bool ok = xGet(u, &st) == ERROR_SUCCESS;
        if (ok != on)
            rt_log("[pad] XInput controller %d %s\n", u, ok ? "connected" : "disconnected");
        on = ok;
        PadState &s = g_dev[DEV_X + u];
        s = PadState();
        if (!ok)
            continue;
        const XINPUT_GAMEPAD &g = st.Gamepad;
        static const struct {
            WORD x;
            u16 bit;
        } map[] = {
            {XINPUT_GAMEPAD_A, CROSS},        {XINPUT_GAMEPAD_B, CIRC},           {XINPUT_GAMEPAD_X, SQUARE},
            {XINPUT_GAMEPAD_Y, TRI},          {XINPUT_GAMEPAD_LEFT_SHOULDER, L1}, {XINPUT_GAMEPAD_RIGHT_SHOULDER, R1},
            {XINPUT_GAMEPAD_LEFT_THUMB, L3},  {XINPUT_GAMEPAD_RIGHT_THUMB, R3},   {XINPUT_GAMEPAD_BACK, SELECT},
            {XINPUT_GAMEPAD_START, START},    {XINPUT_GAMEPAD_DPAD_UP, UP},       {XINPUT_GAMEPAD_DPAD_DOWN, DOWN},
            {XINPUT_GAMEPAD_DPAD_LEFT, LEFT}, {XINPUT_GAMEPAD_DPAD_RIGHT, RIGHT}};
        for (auto &m : map)
            if (g.wButtons & m.x)
                s.btn |= m.bit;
        if (g.bLeftTrigger > 30)
            s.btn |= L2;
        if (g.bRightTrigger > 30)
            s.btn |= R2;
        s.l2 = g.bLeftTrigger;
        s.r2 = g.bRightTrigger;
        s.stick[0] = axis(g.sThumbRX, false);
        s.stick[1] = axis(g.sThumbRY, true); // the game applies its own dead zone
        s.stick[2] = axis(g.sThumbLX, false);
        s.stick[3] = axis(g.sThumbLY, true);
    }
}
static void readDualSense() {
    for (int i = 0; i < DUALSENSE_MAX; i++) {
        DualSense ds;
        bool ok = dualsense_read(i, ds);
        g_devOn[DEV_DS + i] = ok;
        PadState &s = g_dev[DEV_DS + i];
        s = PadState();
        if (!ok)
            continue;
        static const u16 hat[16] = {UP, UP | RIGHT, RIGHT, RIGHT | DOWN, DOWN, DOWN | LEFT, LEFT, LEFT | UP};
        static const u16 face[4] = {SQUARE, CROSS, CIRC, TRI}, more[8] = {L1, R1, L2, R2, SELECT, START, L3, R3};
        s.btn |= hat[ds.hat & 15];
        for (int k = 0; k < 4; k++)
            if (ds.face >> k & 1)
                s.btn |= face[k];
        for (int k = 0; k < 8; k++)
            if (ds.more >> k & 1)
                s.btn |= more[k];
        if (ds.touch)
            s.btn |= SELECT;
        s.l2 = ds.l2;
        s.r2 = ds.r2;
        s.stick[0] = ds.rx;
        s.stick[1] = ds.ry;
        s.stick[2] = ds.lx;
        s.stick[3] = ds.ly;
    }
}
// --------------------------------------------------------------- who plays with what
// Outside split screen, player 1 is every device at once (the keyboard and any gamepad). From the moment Split Screen is chosen
// on the Multiplayer page (menus.cpp) each device is one player: player 1 is the device that chose it, and every other device
// becomes the next free player with its first button press, which the game gets too: on the game's ATV & Rider screen that is
// "press the START button to join". Back on the Multiplayer page everything is released again.
static bool g_joinMode = false; // players are bound to devices
static int g_lastDev = -1; // the device that pressed a button last
static u16 g_prevBtn[DEVS];
static const char *devName(int d) {
    static char b[32];
    if (d == DEV_KB)
        return "keyboard";
    snprintf(b, sizeof b, "%s controller %d", d < DEV_DS ? "XInput" : "PS5", (d & 3) + 1);
    return b;
}
static void readDualSense();
bool pad_xbox() { // is the controller in use an Xbox one (and no PlayStation one is there)? Looked up once a second
    static ULONGLONG next = 0;
    static bool is = false;
    const ULONGLONG now = GetTickCount64();
    if (g_test || now < next)
        return is;
    next = now + 1000;
    readXInput();
    bool x = false, ds = false;
    for (int k = 0; k < 4; k++)
        x |= g_devOn[DEV_X + k], ds |= g_devOn[DEV_DS + k];
    return is = x && !ds;
}
void pad_split_screen(bool on) {
    if (on == g_joinMode)
        return;
    g_joinMode = on;
    for (int p = 0; p < PLAYERS; p++)
        g_owner[p] = -1;
    if (on) {
        g_owner[0] = g_lastDev >= 0 ? g_lastDev : DEV_KB;
        rt_log("[pad] split screen: player 1 = %s\n", devName(g_owner[0]));
    } else
        rt_log("[pad] players released\n");
}
static void joinPress(int d) { // a device pressed a button
    g_lastDev = d;
    if (!g_joinMode)
        return;
    for (int p = 0; p < PLAYERS; p++)
        if (g_owner[p] == d)
            return; // already playing
    for (int p = 1; p < PLAYERS; p++)
        if (g_owner[p] < 0) {
            g_owner[p] = d;
            rt_log("[pad] player %d = %s\n", p + 1, devName(d));
            return;
        }
}
// --------------------------------------------------------------- scripted input for unattended tests
struct Script {
    int from, to;
    u16 btn;
    int axis;
    u8 val;
};
static std::vector<Script> g_script[PLAYERS];
static bool g_scripted[PLAYERS];
static void parseScripts() {
    static const struct {
        const char *n;
        u16 bit;
    } names[] = {{"select", SELECT}, {"l3", L3},       {"r3", R3},       {"start", START},
                 {"up", UP},         {"right", RIGHT}, {"down", DOWN},   {"left", LEFT},
                 {"l2", L2},         {"r2", R2},       {"l1", L1},       {"r1", R1},
                 {"triangle", TRI},  {"circle", CIRC}, {"cross", CROSS}, {"square", SQUARE}};
    static const char *axes[] = {"rx", "ry", "lx", "ly"};
    for (int pl = 0; pl < PLAYERS; pl++) {
        char var[16];
        snprintf(var, sizeof var, pl ? "ATV_INPUT%d" : "ATV_INPUT", pl + 1);
        const char *env = getenv(var);
        if (!env)
            continue;
        g_scripted[pl] = true;
        std::string all = env;
        for (size_t p = 0; p < all.size();) {
            size_t q = all.find(',', p);
            if (q == std::string::npos)
                q = all.size();
            std::string item = all.substr(p, q - p);
            p = q + 1;
            Script e{0, 0, 0, -1, 0};
            char nm[32] = {};
            bool ok = false;
            if (sscanf(item.c_str(), "%d-%d:%31s", &e.from, &e.to, nm) == 3) {
                for (auto &n : names)
                    if (!strcmp(n.n, nm)) {
                        e.btn = n.bit;
                        ok = true;
                    }
                for (int k = 0; k < 4; k++)
                    if (strlen(nm) == 3 && !strncmp(nm, axes[k], 2)) {
                        e.axis = k;
                        e.val = nm[2] == '-' ? 0 : 255;
                        ok = true;
                    }
            }
            if (ok)
                g_script[pl].push_back(e);
            else
                rt_log("[pad] bad %s item \"%s\"\n", var, item.c_str());
        }
        rt_log("[pad] player %d scripted input: %zu entries\n", pl + 1, g_script[pl].size());
    }
}
static void applyScript(int pl, PadState &s) {
    for (auto &e : g_script[pl])
        if (g_vblankCount >= e.from && g_vblankCount <= e.to) {
            s.btn |= e.btn;
            if (e.axis >= 0)
                s.stick[e.axis] = e.val;
        }
}
static bool windowFocused() {
    if (g_test)
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

// --------------------------------------------------------------- per-frame update
static PadState g_player[PLAYERS];
static void silenceAll() { // no rumble in the background
    static ULONGLONG next = 0;
    ULONGLONG now = GetTickCount64();
    if (now < next)
        return;
    next = now + 500;
    for (int i = 0; i < DUALSENSE_MAX; i++)
        dualsense_rumble(i, 0, 0);
    if (xSet)
        for (int u = 0; u < 4; u++)
            if (g_devOn[DEV_X + u]) {
                XINPUT_VIBRATION v = {};
                xSet(u, &v);
            }
}
static void readKeyboard(bool focused) {
    PadState &s = g_dev[DEV_KB];
    s = PadState();
    g_devOn[DEV_KB] = !g_test;
    if (!focused)
        return;
    auto down = [](int vk) {
        return (GetAsyncKeyState(vk) & 0x8000) != 0;
    };
    static const struct {
        int vk;
        u16 bit;
    } keys[] = {{VK_BACK, SELECT}, {VK_RETURN, START}, {VK_UP, UP},  {VK_RIGHT, RIGHT},
                {VK_DOWN, DOWN},   {VK_LEFT, LEFT},    {'1', L2},    {'3', R2},
                {'Q', L1},         {'R', R1},          {'F', L3},    {'V', R3},
                {'C', TRI},        {'E', CIRC},        {'X', CROSS}, {'Z', SQUARE}};
    for (auto &k : keys)
        if (down(k.vk))
            s.btn |= k.bit;
    auto keyAxis = [&](int neg, int pos, int k) {
        bool n = down(neg), q = down(pos);
        if (n != q)
            s.stick[k] = n ? 0 : 255;
    };
    keyAxis('A', 'D', 2);
    keyAxis('W', 'S', 3);
    keyAxis('J', 'L', 0);
    keyAxis('I', 'K', 1);
}
static void merge(PadState &s, const PadState &d) { // player 1 outside multiplayer: every device
    s.btn |= d.btn;
    for (int k = 0; k < 4; k++)
        if (std::abs(d.stick[k] - 128) > std::abs(s.stick[k] - 128))
            s.stick[k] = d.stick[k];
    s.l2 = std::max(s.l2, d.l2);
    s.r2 = std::max(s.r2, d.r2);
}
static void update() { // once per VBLANK, however many players read
    static int last = -1;
    if (last == g_vblankCount)
        return;
    last = g_vblankCount;
    static bool init = false;
    if (!init) {
        init = true;
        parseScripts();
    }
    bool focused = windowFocused();
    if (g_test) { // test runs: the ATV_INPUTn scripts are devices 0-3 (so scripted players join like real ones)
        for (int d = 0; d < DEVS; d++) {
            g_dev[d] = PadState();
            g_devOn[d] = d < PLAYERS && g_scripted[d];
            if (g_devOn[d])
                applyScript(d, g_dev[d]);
        }
    } else {
        readXInput();
        readDualSense();
        readKeyboard(focused);
        if (!focused) {
            silenceAll();
            for (int d = 0; d < DEVS; d++)
                g_dev[d] = PadState();
        }
    }
    {
        for (int p = 0; p < PLAYERS; p++)
            if (g_owner[p] >= 0 && !g_devOn[g_owner[p]]) {
                rt_log("[pad] player %d: %s unplugged\n", p + 1, devName(g_owner[p]));
                g_owner[p] = -1;
            }
        for (int d = 0; d < DEVS; d++) {
            u16 b = g_devOn[d] ? g_dev[d].btn : 0;
            if (b & ~g_prevBtn[d])
                joinPress(d);
            g_prevBtn[d] = b;
        }
    }
    for (int p = 0; p < PLAYERS; p++) {
        PadState &s = g_player[p];
        s = PadState();
        if (g_joinMode) {
            if (g_owner[p] >= 0)
                s = g_dev[g_owner[p]];
        } else if (p == 0)
            for (int d = 0; d < DEVS; d++)
                if (g_devOn[d])
                    merge(s, g_dev[d]);
    }
}
static int devicesOn() {
    int n = 0;
    for (int d = 0; d < DEVS; d++)
        n += g_devOn[d];
    return n;
}
static int rumbleDevice(int pl) { // which device shakes for this player
    if (g_joinMode)
        return g_owner[pl];
    return pl == 0 && g_lastDev >= 0 && g_lastDev != DEV_KB ? g_lastDev : -1;
}
// --------------------------------------------------------------- libpad / libmtap
static int player(u32 port, u32 slot) { // multitap in port 1: slot = player; port 2 = player 2
    if (port == 0)
        return slot < PLAYERS ? (int)slot : -1;
    return port == 1 && slot == 0 ? 1 : -1;
}
static bool plugged(u32 port, u32 slot) {
    update();
    int p = player(port, slot);
    if (p < 0)
        return false;
    // player 1 always (keyboard); players 2-4 while there are that many devices (so the game offers that many players)
    return p == 0 || g_owner[p] >= 0 || p < devicesOn();
}

HLE(scePadInit) {
    ret(c, 1);
}
HLE(scePadEnd) {
    ret(c, 1);
}
HLE(scePadPortOpen) {
    rt_log("[pad] PortOpen(port=%d, slot=%d)\n", A(0), A(1));
    ret(c, 1);
}
HLE(scePadPortClose) {
    ret(c, 1);
}
HLE(scePadGetState) { // 6 stable, 0 disconnected
    static bool was[2][4];
    bool on = plugged(A(0), A(1));
    if (A(0) < 2 && A(1) < 4 && on != was[A(0)][A(1)]) {
        was[A(0)][A(1)] = on;
        rt_log("[pad] port %d %s\n", A(0) + 1, on ? "plugged in" : "empty");
    }
    ret(c, on ? 6 : 0);
}
HLE(scePadGetReqState) { // complete
    ret(c, 0);
}
HLE(scePadRead) { // (port, slot, u8 rdata[32]): digital/analog in pressure mode (0x79)
    u32 p = A(2);
    for (int k = 0; k < 32; k++)
        wr8(p + k, 0);
    if (!plugged(A(0), A(1))) {
        ret(c, 0);
        return;
    }
    const PadState &s = g_player[player(A(0), A(1))];
    u16 b = (u16)~s.btn; // active low
    wr8(p + 1, 0x79);
    wr8(p + 2, b & 0xff);
    wr8(p + 3, b >> 8);
    for (int k = 0; k < 4; k++)
        wr8(p + 4 + k, s.stick[k]);
    // pressure: right left up down triangle circle cross square L1 R1 L2 R2
    static const u16 order[12] = {RIGHT, LEFT, UP, DOWN, TRI, CIRC, CROSS, SQUARE, L1, R1, L2, R2};
    for (int k = 0; k < 12; k++)
        wr8(p + 8 + k, (s.btn & order[k]) ? 0xff : 0);
    if (s.l2 > 30)
        wr8(p + 18, s.l2);
    if (s.r2 > 30)
        wr8(p + 19, s.r2);
    ret(c, 32);
}
HLE(scePadInfoMode) { // (port, slot, term, offs): a DualShock 2
    switch ((s32)A(2)) {
        case 1:
            ret(c, 7);
            return; // CURID: analog
        case 2:
            ret(c, 0);
            return; // CUREXID
        case 3:
            ret(c, 1);
            return; // CUREXOFFS
        case 4:
            ret(c, (s32)A(3) == -1 ? 2 : ((s32)A(3) == 0 ? 4 : 7));
            return; // ID table
    }
    ret(c, 0);
}
HLE(scePadSetMainMode) {
    ret(c, 1);
}
HLE(scePadInfoAct) { // two motors
    ret(c, A(2) == 0xffffffffu ? 2 : 0);
}
HLE(scePadSetActAlign) {
    ret(c, 1);
}
HLE(scePadSetActDirect) { // (port, slot, u8 data[6]): [0] small motor on/off, [1] big motor 0-255
    int pl = player(A(0), A(1));
    if (pl >= 0 && !g_test) {
        u8 small = rd8(A(2)), big = rd8(A(2) + 1);
        int d = rumbleDevice(pl);
        bool front = windowFocused();
        if (d >= DEV_DS) {
            if (front)
                dualsense_rumble(d - DEV_DS, small ? 255 : 0, big);
        } else if (d >= 0 && xSet && front) {
            XINPUT_VIBRATION v = {(WORD)(big * 257), (WORD)(small ? 0xffff : 0)};
            xSet(d, &v);
        }
    }
    ret(c, 1);
}
HLE(scePadInfoPressMode) { // pressure-sensitive buttons available
    ret(c, 1);
}
HLE(scePadEnterPressMode) {
    ret(c, 1);
}
HLE(scePadExitPressMode) {
    ret(c, 1);
}
HLE(scePadGetPortMax) {
    ret(c, 2);
}
HLE(scePadGetSlotMax) { // (port): the multitap has four slots
    ret(c, A(0) == 0 ? 4 : 1);
}
HLE(sceMtapInit) {
    ret(c, 1);
}
HLE(sceMtapPortOpen) {
    ret(c, 1);
}
HLE(sceMtapPortClose) {
    ret(c, 1);
}
HLE(sceMtapGetConnection) { // (port): a multitap in port 1
    ret(c, A(0) == 0 ? 1 : 0);
}
