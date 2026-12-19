// Output window: a Win32 window on its own thread. Direct3D 11 (gs_hw.cpp) draws into it; the software renderer's
// picture is shown with GDI. Settings: atv.cfg (resolution=<height>, aspect=4:3|16:9, iso=<disc image>, iso1=<ATV Offroad
// Fury's disc image, or "none": do not ask>), changed with the Display menu (F1 or right click), F8 (next resolution) and
// F9 (aspect). The resolution is also in the game's own Game Settings (menus.cpp).
// Test runs (ATV_TEST set, as run.ps1 does): the window is never shown, so it cannot take the foreground from someone
// playing; frames can still be saved with ATV_SHOTS.
#include "rt.h"
#include "gfx.h"
#include "gs_hw.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

static HWND g_hwnd;
static std::mutex g_mx;
static std::vector<u32> g_front;
static int g_w, g_h;
// display settings: one of these modes (the 640x448 picture is drawn at that height; the aspect comes with the mode)
static const struct {
    int w, h, wide;
} kModes[] = {{640, 448, 0}, // the PS2's own, only for tests: ATV_RES=448 (4:3 or 16:9 by ATV_ASPECT)
              {1280, 720, 1}, {1920, 1080, 1}, {2560, 1440, 1}, {3840, 2160, 1}, {640, 480, 0},
              {800, 600, 0},  {1024, 768, 0},  {1280, 960, 0},  {1600, 1200, 0}};
static const int NHEIGHTS = 10, FIRST = 1; // the first one to choose
enum { WM_FITWINDOW = WM_APP + 1 }; // the aspect changed: the window takes its shape
static std::atomic<int> g_hIdx{-1}, g_wide{1}, g_dispGen{0};
static std::atomic<bool> g_hwActive{false};
static int g_cfgHeight = -1, g_cfgWide = -1;
static std::atomic<int> g_buttons{-1}; // the buttons' pictures: -1 by the controller, 0 PlayStation, 1 Xbox
static std::string g_isoPath, g_iso1Path, g_netJoin; // netjoin=: the address typed last for Online: Join
static const bool g_test = getenv("ATV_TEST") != nullptr;

static void loadCfg() {
    static std::once_flag once;
    std::call_once(once, [] {
        char line[300];
        if (FILE *f = fopen("atv.cfg", "r")) {
            while (fgets(line, sizeof line, f)) {
                int v;
                if (sscanf(line, "resolution=%d", &v) == 1)
                    g_cfgHeight = v; // a height; the old 0-3 indexes fall back to the default
                if (!strncmp(line, "buttons=", 8))
                    g_buttons = !strncmp(line + 8, "xbox", 4) ? 1 : !strncmp(line + 8, "playstation", 11) ? 0 : -1;
                if (!strncmp(line, "aspect=", 7))
                    g_cfgWide = !strncmp(line + 7, "16:9", 4);
                for (auto &w : {std::make_pair("iso=", &g_isoPath), std::make_pair("iso1=", &g_iso1Path),
                                std::make_pair("netjoin=", &g_netJoin)})
                    if (!strncmp(line, w.first, strlen(w.first))) {
                        std::string &s = *w.second;
                        s = line + strlen(w.first);
                        while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
                            s.pop_back();
                    }
            }
            fclose(f);
        }
    });
}
static void saveCfg() {
    if (g_test)
        return;
    loadCfg();
    if (g_hIdx >= 0) {
        g_cfgHeight = kModes[g_hIdx].h;
        g_cfgWide = g_wide;
    }
    if (FILE *f = fopen("atv.cfg", "w")) {
        fprintf(f, "resolution=%d\n", g_cfgHeight);
        if (g_cfgWide >= 0)
            fprintf(f, "aspect=%s\n", g_cfgWide ? "16:9" : "4:3");
        if (g_buttons >= 0)
            fprintf(f, "buttons=%s\n", g_buttons ? "xbox" : "playstation");
        if (!g_isoPath.empty())
            fprintf(f, "iso=%s\n", g_isoPath.c_str());
        if (!g_iso1Path.empty())
            fprintf(f, "iso1=%s\n", g_iso1Path.c_str());
        if (!g_netJoin.empty())
            fprintf(f, "netjoin=%s\n", g_netJoin.c_str());
        fclose(f);
    }
}

static std::string askForImage(HWND owner, const char *title) {
    char file[MAX_PATH] = "";
    OPENFILENAMEA o = {};
    o.lStructSize = sizeof o;
    o.hwndOwner = owner;
    o.lpstrFilter = "Disc images (*.iso)\0*.iso\0All files\0*.*\0";
    o.lpstrFile = file;
    o.nMaxFile = sizeof file;
    o.lpstrTitle = title;
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameA(&o) ? file : "";
}
// The disc image (main.cpp): --iso, else iso= in atv.cfg, else asked for once with a file dialog (never in test runs).
std::string window_iso_path() {
    loadCfg();
    if (!g_isoPath.empty() || g_test)
        return g_isoPath;
    g_isoPath = askForImage(nullptr, "ATV Offroad Fury 2 (USA) disc image");
    if (!g_isoPath.empty())
        saveCfg();
    return g_isoPath;
}
// ATV Offroad Fury's disc image (g1content.cpp), which is not needed: "" if it was never chosen, "none" if the player does
// not want to be asked.
bool g1_isDisc(const std::string &image); // g1content.cpp
std::string window_iso1_path() {
    loadCfg();
    return g_iso1Path;
}
static bool chooseIso1(HWND owner) { // until it is the right one, or the player gives up
    for (;;) {
        const std::string image = askForImage(owner, "ATV Offroad Fury disc image");
        if (image.empty())
            return false;
        if (g1_isDisc(image)) {
            g_iso1Path = image;
            saveCfg();
            return true;
        }
        if (MessageBoxA(owner, "This is not a disc image of ATV Offroad Fury.\n\nChoose another one?",
                        "ATV Offroad Fury 2", MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND) != IDYES)
            return false;
    }
}
std::string window_ask_iso1() { // at the start, if none was found
    loadCfg();
    if (g_test || g_iso1Path == "none")
        return "";
    const int a = MessageBoxA(
        nullptr,
        "Do you also have a disc image of ATV Offroad Fury?\n\n"
        "ATV Offroad Fury Content (its tracks, quads, music and Pro-Career) can be added to this game. It is not\n"
        "needed to play.\n\n"
        "Yes: choose the disc image\n"
        "No: play without it and do not ask again (it can be added later: press F1 in the game)\n"
        "Cancel: play without it this time",
        "ATV Offroad Fury 2", MB_YESNOCANCEL | MB_ICONQUESTION | MB_SETFOREGROUND);
    if (a == IDNO) {
        g_iso1Path = "none";
        saveCfg();
    }
    return a == IDYES && chooseIso1(nullptr) ? g_iso1Path : "";
}
void window_forget_iso() { // the saved image did not open
    loadCfg();
    g_isoPath.clear();
    saveCfg();
}

// Online: Join (menus.cpp) asks where the host is: a box with one line to type in, the address typed last already in it.
// "" if the player gives up. Never in test runs.
static INT_PTR CALLBACK askProc(HWND d, UINT m, WPARAM wp, LPARAM lp) {
    static std::string *text;
    if (m == WM_INITDIALOG) {
        text = (std::string *)lp;
        SetDlgItemTextA(d, 100, text->c_str());
        SendDlgItemMessageA(d, 100, EM_SETSEL, 0, -1);
        SetFocus(GetDlgItem(d, 100));
        SetForegroundWindow(d);
        return FALSE;
    }
    if (m == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
        char b[200] = "";
        GetDlgItemTextA(d, 100, b, sizeof b);
        if (LOWORD(wp) == IDOK)
            *text = b;
        EndDialog(d, LOWORD(wp) == IDOK);
        return TRUE;
    }
    return FALSE;
}
std::string window_ask_address() {
    loadCfg();
    if (g_test)
        return "";
    // the dialog's description, as a resource would hold it: the box, then a line of text, the line to type in, OK, Cancel
    std::vector<WORD> d;
    auto text = [&](const char *s) {
        do
            d.push_back((u8)*s);
        while (*s++);
    };
    auto item = [&](DWORD style, short x, short y, short w, short h, WORD id, WORD cls, const char *s) {
        if (d.size() & 1)
            d.push_back(0);
        const DLGITEMTEMPLATE it = {style | WS_CHILD | WS_VISIBLE, 0, x, y, w, h, id};
        const WORD *p = (const WORD *)&it;
        d.insert(d.end(), p, p + sizeof it / 2);
        d.push_back(0xffff), d.push_back(cls);
        text(s);
        d.push_back(0);
    };
    const DLGTEMPLATE box = {
        DS_MODALFRAME | DS_CENTER | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 4, 0, 0, 230, 78};
    const WORD *p = (const WORD *)&box;
    d.insert(d.end(), p, p + sizeof box / 2);
    d.push_back(0), d.push_back(0);
    text("Online: Join");
    d.push_back(9);
    text("Segoe UI");
    item(SS_LEFT, 8, 8, 214, 20, 101, 0x0082,
         "The host's address, as the host gives it to you (for example 203.0.113.5, or a name). A port can follow "
         "after a colon.");
    item(ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 8, 32, 214, 13, 100, 0x0081, "");
    item(BS_DEFPUSHBUTTON | WS_TABSTOP, 116, 56, 50, 14, IDOK, 0x0080, "Join");
    item(BS_PUSHBUTTON | WS_TABSTOP, 172, 56, 50, 14, IDCANCEL, 0x0080, "Cancel");
    std::string address = g_netJoin;
    if (DialogBoxIndirectParamA(GetModuleHandleA(nullptr), (const DLGTEMPLATE *)d.data(), g_hwnd, askProc,
                                (LPARAM)&address) != 1)
        return "";
    while (!address.empty() && isspace((u8)address.back()))
        address.pop_back();
    while (!address.empty() && isspace((u8)address.front()))
        address.erase(0, 1);
    if (address.empty())
        return "";
    g_netJoin = address;
    saveCfg();
    return address;
}

void window_note(const char *text) { // something the player has to know (net.cpp); never in test runs
    if (!g_test)
        MessageBoxA(g_hwnd, text, "ATV Offroad Fury 2", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
}

static void toggleFullscreen(HWND h) {
    static WINDOWPLACEMENT wp = {};
    static bool full = false;
    full = !full;
    if (full) {
        wp.length = sizeof wp;
        GetWindowPlacement(h, &wp);
        MONITORINFO mi = {};
        mi.cbSize = sizeof mi;
        GetMonitorInfoA(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
        SetWindowLongA(h, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(h, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED);
        ShowCursor(FALSE);
    } else {
        SetWindowLongA(h, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPlacement(h, &wp);
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        ShowCursor(TRUE);
    }
}
void *window_handle() {
    while (!__atomic_load_n(&g_hwnd, __ATOMIC_ACQUIRE))
        Sleep(1);
    return g_hwnd;
}
static void initDisplay() {
    if (g_hIdx >= 0)
        return;
    loadCfg();
    int h = g_cfgHeight;
    if (const char *e = getenv("ATV_RES"))
        h = atoi(e);
    int wide = g_cfgWide >= 0 ? g_cfgWide : 1;
    if (const char *e = getenv("ATV_ASPECT"))
        wide = !strcmp(e, "16:9");
    if (h <= 0) // default: the largest one that the screen shows without shrinking
        h = GetSystemMetrics(SM_CYSCREEN);
    int idx = -1;
    if (getenv("ATV_RES") && h == kModes[0].h)
        idx = 0;
    else {
        for (
            int k = FIRST; k < NHEIGHTS;
            k++) // of that aspect: the tallest one that is not taller (an older atv.cfg had any height with any aspect)
            if (kModes[k].wide == wide && kModes[k].h <= h && (idx < 0 || kModes[k].h > kModes[idx].h))
                idx = k;
        if (idx < 0)
            idx = wide ? FIRST : 5;
        wide = kModes[idx].wide;
    }
    g_wide = wide;
    g_hIdx = idx;
}
DisplayMode window_display() {
    initDisplay();
    DisplayMode m;
    m.wide = g_wide != 0;
    m.h = kModes[g_hIdx].h;
    m.w = kModes[g_hIdx].w;
    m.gen = g_dispGen;
    snprintf(m.name, sizeof m.name, "%s %s",
             g_hIdx == 0 ? "Original (640x448)" : (std::to_string(m.w) + "x" + std::to_string(m.h)).c_str(),
             m.wide ? "16:9" : "4:3");
    return m;
}
bool window_wide() {
    initDisplay();
    return g_wide != 0 && g_hwActive;
}
static void setDisplay(int idx) {
    initDisplay();
    const int was = g_wide;
    g_hIdx = idx >= NHEIGHTS || idx < FIRST ? FIRST : idx;
    g_wide = kModes[g_hIdx].wide;
    g_dispGen++;
    rt_log("[window] resolution %dx%d, %s\n", kModes[g_hIdx].w, kModes[g_hIdx].h, g_wide ? "16:9" : "4:3");
    saveCfg();
    if (was != g_wide && g_hwnd)
        PostMessageA(g_hwnd, WM_FITWINDOW, 0, 0);
}
static void nextRes() { // F8: the next one of the same aspect
    initDisplay();
    for (int k = 1; k < NHEIGHTS; k++) {
        const int idx = FIRST + (g_hIdx - FIRST + k) % (NHEIGHTS - FIRST);
        if (kModes[idx].wide == g_wide)
            return setDisplay(idx);
    }
}
static void otherAspect() { // F9: the other aspect, at the height nearest to this one
    initDisplay();
    int best = -1;
    for (int k = FIRST; k < NHEIGHTS; k++)
        if (kModes[k].wide != g_wide &&
            (best < 0 || abs(kModes[k].h - kModes[g_hIdx].h) < abs(kModes[best].h - kModes[g_hIdx].h)))
            best = k;
    setDisplay(best);
}
// for the game's Game Settings page (menus.cpp): 0 to 8, the modes in kModes' order
int window_res() {
    initDisplay();
    return std::max<int>(g_hIdx, FIRST) - FIRST;
}
void window_set_res(int k) {
    initDisplay();
    if (k >= 0 && k < NHEIGHTS - FIRST && k + FIRST != g_hIdx)
        setDisplay(k + FIRST);
}
void window_set_res_name(const char *name) {
    g_hwActive = true;
    char t[160];
    snprintf(t, sizeof t, "ATV Offroad Fury 2 recomp%s - %s   (F1: display menu, F11: full screen)",
             g_test ? " (test run)" : "", name);
    SetWindowTextA((HWND)window_handle(), t);
}
int window_buttons() {
    loadCfg();
    return g_buttons;
}
static void displayMenu(HWND h, int x, int y) {
    if (!g_hwActive)
        return;
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING | MF_GRAYED, 0, "Display");
    AppendMenuA(m, MF_SEPARATOR, 0, nullptr);
    for (int k = FIRST; k < NHEIGHTS; k++) {
        char s[64];
        snprintf(s, sizeof s, "%dx%d (%s)", kModes[k].w, kModes[k].h,
                 kModes[k].wide ? "16:9 widescreen" : "4:3 original");
        if (k > FIRST && kModes[k].wide != kModes[k - 1].wide)
            AppendMenuA(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuA(m, MF_STRING | (k == g_hIdx ? MF_CHECKED : 0), 100 + k, s);
    }
    AppendMenuA(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuA(m, MF_STRING, 300, "Full screen\tF11");
    AppendMenuA(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuA(m, MF_STRING | MF_GRAYED, 0, "Button pictures");
    AppendMenuA(m, MF_STRING | (g_buttons < 0 ? MF_CHECKED : 0), 500, "By the controller in use");
    AppendMenuA(m, MF_STRING | (g_buttons == 1 ? MF_CHECKED : 0), 501, "Xbox");
    AppendMenuA(m, MF_STRING | (g_buttons == 0 ? MF_CHECKED : 0), 502, "PlayStation");
    bool g1_present();
    AppendMenuA(m, MF_SEPARATOR, 0, nullptr);
    if (g1_present())
        AppendMenuA(m, MF_STRING | MF_GRAYED | MF_CHECKED, 0, "ATV Offroad Fury Content");
    else
        AppendMenuA(m, MF_STRING, 400, "Add ATV Offroad Fury Content...");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY, x, y, 0, h, nullptr);
    DestroyMenu(m);
    if (cmd >= 100 && cmd < 100 + NHEIGHTS)
        setDisplay(cmd - 100);
    else if (cmd == 300)
        PostMessageA(h, WM_KEYDOWN, VK_F11, 0);
    else if (cmd >= 500 &&
             cmd <= 502) { // used as pictures are loaded: the menus' when a page opens, a few only at the start
        g_buttons = cmd == 500 ? -1 : cmd == 501 ? 1 : 0;
        saveCfg();
    } else if (cmd == 400 && chooseIso1(h))
        MessageBoxA(h, "ATV Offroad Fury Content will be in the menus the next time the game starts.",
                    "ATV Offroad Fury 2", MB_OK | MB_ICONINFORMATION);
}

static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            std::lock_guard<std::mutex> lk(g_mx);
            if (g_w && g_h) { // software renderer only
                BITMAPINFO bi = {};
                bi.bmiHeader.biSize = sizeof bi.bmiHeader;
                bi.bmiHeader.biWidth = g_w;
                bi.bmiHeader.biHeight = -g_h;
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                SetStretchBltMode(dc, HALFTONE);
                int w = rc.right, hh = rc.bottom, pw = std::min(w, hh * 4 / 3), ph = std::min(hh, w * 3 / 4),
                    px = (w - pw) / 2, py = (hh - ph) / 2;
                PatBlt(dc, 0, 0, w, py, BLACKNESS);
                PatBlt(dc, 0, py + ph, w, hh - py - ph, BLACKNESS);
                PatBlt(dc, 0, py, px, ph, BLACKNESS);
                PatBlt(dc, px + pw, py, w - px - pw, ph, BLACKNESS);
                StretchDIBits(dc, px, py, pw, ph, 0, 0, g_w, g_h, g_front.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
            }
            EndPaint(h, &ps);
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_F11) {
                toggleFullscreen(h);
                return 0;
            }
            if (wp == VK_F8 && g_hwActive && !(lp & (1 << 30))) {
                nextRes();
                return 0;
            }
            if (wp == VK_F9 && g_hwActive && !(lp & (1 << 30))) {
                otherAspect();
                return 0;
            }
            if (wp == VK_F1 && !(lp & (1 << 30))) {
                RECT rc;
                GetWindowRect(h, &rc);
                displayMenu(h, rc.left + 40, rc.top + 40);
                return 0;
            }
            break;
        case WM_CONTEXTMENU: {
            POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
            if (pt.x == -1 && pt.y == -1)
                GetCursorPos(&pt);
            displayMenu(h, pt.x, pt.y);
            return 0;
        }
        case WM_FITWINDOW: // not when it fills the screen
            if ((GetWindowLongA(h, GWL_STYLE) & WS_CAPTION) && !IsZoomed(h) && !IsIconic(h)) {
                RECT rc;
                GetClientRect(h, &rc);
                RECT r = {0, 0, g_wide ? rc.bottom * 16 / 9 : rc.bottom * 4 / 3, rc.bottom};
                AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
                SetWindowPos(h, nullptr, 0, 0, r.right - r.left, r.bottom - r.top,
                             SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            return 0;
        case WM_SYSKEYDOWN:
            if (wp == VK_RETURN) {
                toggleFullscreen(h);
                return 0;
            }
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        case WM_CLOSE:
            rt_log("[window] closed\n");
            ExitProcess(0);
    }
    return DefWindowProcA(h, m, wp, lp);
}

void window_start() {
    SetProcessDPIAware();
    if (g_test)
        SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    std::thread([] {
        WNDCLASSA wc = {};
        wc.lpfnWndProc = wndProc;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "AtvGS";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconA(wc.hInstance, MAKEINTRESOURCEA(1)); // the quad (res/atv2.ico)
        RegisterClassA(&wc);
        initDisplay();
        int hh = std::max(896, GetSystemMetrics(SM_CYSCREEN) * 3 / 4); // three quarters of the screen height
        hh = std::min(hh, GetSystemMetrics(SM_CYSCREEN) * 85 / 100);
        int ww = g_wide ? hh * 16 / 9 : hh * 4 / 3;
        if (ww > GetSystemMetrics(SM_CXSCREEN) * 9 / 10) {
            ww = GetSystemMetrics(SM_CXSCREEN) * 9 / 10;
            hh = g_wide ? ww * 9 / 16 : ww * 3 / 4;
        }
        RECT r = {0, 0, ww, hh};
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        // test runs: never shown (no WS_VISIBLE, no ShowWindow), no activation
        HWND w = CreateWindowExA(g_test ? WS_EX_NOACTIVATE : 0, "AtvGS", "ATV Offroad Fury 2 recomp",
                                 WS_OVERLAPPEDWINDOW | (g_test ? 0 : WS_VISIBLE), CW_USEDEFAULT, CW_USEDEFAULT,
                                 r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
        __atomic_store_n(&g_hwnd, w, __ATOMIC_RELEASE);
        MSG msg;
        while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }).detach();
}

bool window_want_shot() { // ATV_SHOTS=<every n presents>: frames saved as BMP files for inspection
    static const char *e = getenv("ATV_SHOTS");
    if (!e)
        return false;
    static int shots = 0, frame = 0;
    static const int every = std::max(1, atoi(e)), maxShots = 90;
    static const int from = getenv("ATV_SHOTS_FROM") ? atoi(getenv("ATV_SHOTS_FROM")) : 0; // first VBLANK to save at
    extern int g_vblankCount;
    if (g_vblankCount < from || ++frame % every || shots >= maxShots)
        return false;
    shots++;
    return true;
}
void window_save_shot(const u32 *rgba, int w, int h) {
    static int shots = 0;
    extern int g_vblankCount;
    char fn[64];
    snprintf(fn, sizeof fn, "frame_%02d_v%05d.bmp", shots++, g_vblankCount);
    if (FILE *f = fopen(fn, "wb")) {
        BITMAPFILEHEADER fh = {};
        BITMAPINFOHEADER ih = {};
        ih.biSize = sizeof ih;
        ih.biWidth = w;
        ih.biHeight = -h;
        ih.biPlanes = 1;
        ih.biBitCount = 32;
        fh.bfType = 0x4d42;
        fh.bfOffBits = sizeof fh + sizeof ih;
        fh.bfSize = fh.bfOffBits + w * h * 4;
        fwrite(&fh, sizeof fh, 1, f);
        fwrite(&ih, sizeof ih, 1, f);
        fwrite(rgba, 4, (size_t)w * h, f);
        fclose(f);
    }
}
void window_present(const u32 *rgba, int w, int h) {
    {
        std::lock_guard<std::mutex> lk(g_mx);
        g_front.assign(rgba, rgba + (size_t)w * h);
        g_w = w;
        g_h = h;
    }
    if (g_hwnd)
        InvalidateRect(g_hwnd, nullptr, FALSE);
    if (window_want_shot())
        window_save_shot(rgba, w, h);
}
