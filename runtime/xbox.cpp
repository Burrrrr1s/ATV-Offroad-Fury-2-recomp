// Xbox controllers in the menus: the buttons' pictures (A B X Y, LB RB LT RT, Menu, View in place of the PlayStation
// shapes) and the controller that turns in Options > Controller Settings. Everything is drawn here; nothing is taken from
// anywhere else.
// How the game gets them: it looks a file up in the archives it has mounted and, if it is in none of them, asks the disc for
// it. For the files below the first lookup is answered with "not there" and the disc layer (iso.cpp) serves ours.
// Which look: atv.cfg buttons=xbox|playstation (F1 menu), else Xbox when an Xbox controller is connected and no PlayStation
// one. Pictures are loaded when a page opens, the bar's four when the game starts.
#include "rt.h"
#include "hle_names.h"
#include "iso.h"
#include "g1convert.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define WRAP(name) void W_##name(R5900 *c)
int window_buttons(); // window.cpp: -1 by the controller, 0 PlayStation, 1 Xbox
bool pad_xbox(); // pad.cpp

static bool xboxLook() {
    if (const char *e = getenv("ATV_BUTTONS"))
        return !strcmp(e, "xbox");
    const int b = window_buttons();
    return b < 0 ? pad_xbox() : b == 1;
}

// ------------------------------------------------------------------ drawing
namespace {
struct Rgb {
    float r, g, b;
};
Rgb rgb(u32 v) {
    return {(float)(v >> 16 & 255), (float)(v >> 8 & 255), (float)(v & 255)};
}
struct Canvas { // S x S samples a pixel; colours are not multiplied by alpha
    enum { S = 6 };
    int w, h;
    std::vector<float> px; // r g b a (a: 0-1)
    Canvas(int w_, int h_) : w(w_), h(h_), px((size_t)w_ * S * h_ * S * 4) {}
    template <class In> void fill(In in, Rgb c, float alpha = 1) { // in(x, y) in pixels
        for (int y = 0; y < h * S; y++)
            for (int x = 0; x < w * S; x++)
                if (in((x + .5f) / S, (y + .5f) / S)) {
                    float *p = &px[((size_t)y * w * S + x) * 4];
                    const float a = alpha + p[3] * (1 - alpha);
                    if (a > 0) {
                        p[0] = (c.r * alpha + p[0] * p[3] * (1 - alpha)) / a;
                        p[1] = (c.g * alpha + p[1] * p[3] * (1 - alpha)) / a;
                        p[2] = (c.b * alpha + p[2] * p[3] * (1 - alpha)) / a;
                    }
                    p[3] = a;
                }
    }
    void disc(float cx, float cy, float r, Rgb c, float alpha = 1) {
        fill([=](float x, float y) { return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r; }, c, alpha);
    }
    void ring(float cx, float cy, float r0, float r1, Rgb c, float alpha = 1) {
        fill(
            [=](float x, float y) {
                const float d = (x - cx) * (x - cx) + (y - cy) * (y - cy);
                return d >= r0 * r0 && d <= r1 * r1;
            },
            c, alpha);
    }
    void box(float x0, float y0, float x1, float y1, float round, Rgb c, float alpha = 1) {
        fill(
            [=](float x, float y) {
                const float dx = std::max({x0 + round - x, x - (x1 - round), 0.f}),
                            dy = std::max({y0 + round - y, y - (y1 - round), 0.f});
                return x >= x0 && x <= x1 && y >= y0 && y <= y1 && dx * dx + dy * dy <= round * round;
            },
            c, alpha);
    }
    void text(const char *words, float cx, float cy, float height, Rgb c) { // capital letters, their middle at (cx, cy)
        const int W = w * S, H = h * S;
        HDC dc = CreateCompatibleDC(nullptr);
        BITMAPINFO info = {};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        void *bits = nullptr;
        HBITMAP bmp = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dc || !bmp) {
            DeleteDC(dc);
            return;
        }
        HGDIOBJ old = SelectObject(dc, bmp);
        HFONT font =
            CreateFontA(-(int)lrintf(height * S / 0.716f), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, ANSI_CHARSET,
                        OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Arial");
        HGDIOBJ oldFont = SelectObject(dc, font);
        SIZE size = {};
        TEXTMETRICA tm = {};
        GetTextExtentPoint32A(dc, words, (int)strlen(words), &size);
        GetTextMetricsA(dc, &tm);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, 0xffffff);
        TextOutA(dc, (int)lrintf(cx * S - size.cx / 2.f), (int)lrintf(cy * S + height * S / 2 - tm.tmAscent), words,
                 (int)strlen(words));
        GdiFlush();
        const u8 *ink = (const u8 *)bits;
        fill([&](float x, float y) { return ink[((size_t)(int)(y * S) * W + (int)(x * S)) * 4] > 127; }, c);
        SelectObject(dc, oldFont);
        SelectObject(dc, old);
        DeleteObject(font);
        DeleteObject(bmp);
        DeleteDC(dc);
    }
    Bytes pixels(Rgb clear)
        const { // 32-bit; where nothing is, the colour "clear" without alpha (no dark edges when it is stretched)
        Bytes out((size_t)w * h * 4);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                float sum[4] = {};
                for (int k = 0; k < S * S; k++) {
                    const float *p = &px[(((size_t)y * S + k / S) * w * S + x * S + k % S) * 4];
                    sum[0] += p[0] * p[3], sum[1] += p[1] * p[3], sum[2] += p[2] * p[3], sum[3] += p[3];
                }
                u8 *d = &out[((size_t)y * w + x) * 4];
                const float c[3] = {clear.r, clear.g, clear.b};
                for (int i = 0; i < 3; i++)
                    d[i] = (u8)std::clamp(sum[3] > 0 ? sum[i] / sum[3] : c[i], 0.f, 255.f);
                d[3] = (u8)lrintf(sum[3] * 255 / (S * S));
            }
        return out;
    }
};
template <class T> void put(Bytes &b, T v) {
    const u8 *p = (const u8 *)&v;
    b.insert(b.end(), p, p + sizeof v);
}
// .pst with 16 colours: {1, 0, 1 size}, the colours, {h, w, 0, 0}, the pixels (4 bits, low half first)
Bytes pst16(int w, int h, const Bytes &px) {
    struct Col {
        float c[4];
        float n;
    };
    std::map<u32, float> count; // colours, a little rounded
    for (size_t k = 0; k < px.size(); k += 4) {
        u32 v;
        memcpy(&v, &px[k], 4);
        if (!px[k + 3])
            v &= 0x00ffffff;
        count[v & 0xf8f8f8f8]++;
    }
    std::vector<Col> all, pal;
    for (auto &e : count)
        all.push_back({{(float)(e.first & 255), (float)(e.first >> 8 & 255), (float)(e.first >> 16 & 255),
                        (float)(e.first >> 24)},
                       e.second});
    std::sort(all.begin(), all.end(), [](const Col &a, const Col &b) { return a.n > b.n; });
    auto apart = [](const Col &a, const Col &b) {
        float d = 0;
        for (int i = 0; i < 4; i++)
            d += (a.c[i] - b.c[i]) * (a.c[i] - b.c[i]) *
                 (i == 3 ? 3 : (a.c[3] + b.c[3]) / 510 + 0.02f); // colour counts where it shows
        return d;
    };
    for (const Col &c : all) { // start: the colour farthest from those taken, 16 times
        if (pal.empty())
            pal.push_back(c);
    }
    while (pal.size() < 16 && pal.size() < all.size()) {
        const Col *best = nullptr;
        float most = -1;
        for (const Col &c : all) {
            float least = 1e30f;
            for (const Col &p : pal)
                least = std::min(least, apart(c, p));
            if (least * sqrtf(c.n) > most)
                most = least * sqrtf(c.n), best = &c;
        }
        pal.push_back(*best);
    }
    auto nearest = [&](const Col &c) {
        int at = 0;
        float least = 1e30f;
        for (size_t i = 0; i < pal.size(); i++)
            if (const float d = apart(c, pal[i]); d < least)
                least = d, at = (int)i;
        return at;
    };
    for (int round = 0; round < 6; round++) { // and moved to the middle of the colours each stands for
        std::vector<Col> sum(pal.size(), Col{{0, 0, 0, 0}, 0});
        for (const Col &c : all) {
            Col &s = sum[nearest(c)];
            for (int i = 0; i < 4; i++)
                s.c[i] += c.c[i] * c.n;
            s.n += c.n;
        }
        for (size_t i = 0; i < pal.size(); i++)
            if (sum[i].n > 0)
                for (int k = 0; k < 4; k++)
                    pal[i].c[k] = sum[i].c[k] / sum[i].n;
    }
    Bytes b;
    put<u32>(b, 1), put<u32>(b, 0), put<u32>(b, 1);
    for (size_t i = 0; i < 16; i++)
        for (int k = 0; k < 4; k++)
            b.push_back(i < pal.size() ? (u8)lrintf(pal[i].c[k]) : 0);
    put<u32>(b, (u32)h), put<u32>(b, (u32)w), put<u32>(b, 0), put<u32>(b, 0); // height first
    const size_t at = b.size();
    b.resize(at + (size_t)w * h / 2);
    for (size_t k = 0; k < (size_t)w * h; k++) {
        const Col c = {{(float)px[k * 4], (float)px[k * 4 + 1], (float)px[k * 4 + 2], (float)px[k * 4 + 3]}, 1};
        b[at + k / 2] |= (u8)(nearest(c) << ((k & 1) * 4));
    }
    return b;
}
Bytes film(const std::vector<Bytes> &frames) { // .atm: {1, frames, 0}, then each frame as a whole .pst
    Bytes b;
    put<u32>(b, 1), put<u32>(b, (u32)frames.size()), put<u32>(b, 0);
    for (const Bytes &f : frames)
        b.insert(b.end(), f.begin(), f.end());
    return b;
}

const u32 GREEN = 0x5fb832, RED = 0xdc3a2e, BLUE = 0x2f7be0, YELLOW = 0xeab818, GREY = 0x5c6679, DARK = 0x232830,
          WHITE = 0xffffff;
Rgb shade(Rgb c, float f) {
    return {c.r * f, c.g * f, c.b * f};
}
// a round button with its letter; r: radius, at (cx, cy)
void face(Canvas &c, float cx, float cy, float r, u32 colour, const char *letter) {
    c.disc(cx, cy, r, shade(rgb(colour), 0.5f));
    c.disc(cx, cy, r - std::max(1.f, r * 0.12f), rgb(colour));
    c.text(letter, cx, cy, r * 1.25f, rgb(WHITE));
}
void shoulder(Canvas &c, float x0, float y0, float x1, float y1, const char *words, bool trigger) {
    const float round = trigger ? (x1 - x0) * 0.3f : (y1 - y0) * 0.3f, edge = std::max(1.f, (y1 - y0) * 0.07f);
    c.box(x0, y0, x1, y1, round, rgb(DARK));
    c.box(x0 + edge, y0 + edge, x1 - edge, y1 - edge, round - edge, rgb(GREY));
    c.text(words, (x0 + x1) / 2, (y0 + y1) / 2, (y1 - y0) * (trigger ? 0.42f : 0.56f), rgb(WHITE));
}
Bytes barIcon(u32 colour,
              const char *letter) { // the bar at the bottom of every page: 32 x 32, the button about 18 wide
    Canvas c(32, 32);
    face(c, 16, 16, 9.5f, colour, letter);
    return pst16(32, 32, c.pixels(rgb(colour)));
}
Bytes barIconOn(u32 colour, const char *letter, int frames) { // pressed: a ring runs out from it and back
    std::vector<Bytes> all;
    for (int k = 0; k < frames; k++) {
        const float t = sinf(3.14159265f * k / (frames - 1));
        Canvas c(64, 64);
        if (t > 0.02f)
            c.ring(32, 32, 10 + 18 * t, 12.2f + 18 * t, rgb(colour), 0.85f * (1 - 0.75f * t));
        face(c, 32, 32, 9.5f, colour, letter);
        all.push_back(pst16(64, 64, c.pixels(rgb(colour))));
    }
    return film(all);
}
Bytes bigIcon(u32 colour, const char *letter) { // Controller Settings: 32 x 32, filled
    Canvas c(32, 32);
    face(c, 16, 16, 13.5f, colour, letter);
    return pst16(32, 32, c.pixels(rgb(colour)));
}
Bytes largeShoulder(const char *words, bool trigger) {
    Canvas c(32, 32);
    if (trigger)
        shoulder(c, 4, 3, 28, 29, words, true);
    else
        shoulder(c, 2, 7, 30, 25, words, false);
    return pst16(32, 32, c.pixels(rgb(GREY)));
}
Bytes menuButton() { // "Menu" (three lines), where START is
    Canvas c(32, 32);
    c.disc(16, 16, 12, rgb(DARK));
    c.disc(16, 16, 10.6f, rgb(GREY));
    for (int k = -1; k <= 1; k++)
        c.box(10.5f, 15 + k * 4.2f, 21.5f, 17 + k * 4.2f, 0.6f, rgb(WHITE));
    return pst16(32, 32, c.pixels(rgb(GREY)));
}
Bytes viewButton() { // "View" (two windows), where SELECT is: 32 x 16
    Canvas c(32, 16);
    c.disc(16, 8, 7.6f, rgb(DARK));
    c.disc(16, 8, 6.6f, rgb(GREY));
    c.box(12, 4.6f, 17.6f, 9, 0.5f, rgb(WHITE));
    c.box(13, 5.6f, 16.6f, 8, 0.2f, rgb(GREY));
    c.box(14.4f, 7, 20, 11.4f, 0.5f, rgb(WHITE));
    c.box(15.4f, 8, 19, 10.4f, 0.2f, rgb(GREY));
    return pst16(32, 16, c.pixels(rgb(GREY)));
}
Bytes bumper(float glow) { // 64 x 64 with 256 colours: "RB" where a page shows R1
    Canvas c(64, 64);
    if (glow > 0)
        c.box(3, 13, 61, 51, 13, rgb(WHITE), 0.5f * glow);
    shoulder(c, 7, 17, 57, 47, "RB", false);
    return g1Picture(64, 64, c.pixels(rgb(GREY)));
}

// ------------------------------------------------------------------ the controller
// Built with x to the right, y up, z towards the player (turned round at the end); about 5.2 wide, as the game's own one.
typedef G1Model::Vertex Vertex;
typedef std::vector<std::vector<Vertex>> Strips;
const int SWATCHES = 4; // the texture: 4 x 4 plain squares
enum { BODY, STICK, PAD, SHOULDER, C_A, C_B, C_X, C_Y, GUIDE, TINY, WELL };
const u32 SWATCH[16] = {0x2b2d31, 0x4b4e54, 0x3d4046, 0x33363b, GREEN, RED, BLUE, YELLOW, 0xe4e6e8, 0x8b8e94, 0x17181a};
Vertex vertex(float x, float y, float z, float nx, float ny, float nz, int colour) {
    Vertex v;
    const float l = std::max(1e-6f, sqrtf(nx * nx + ny * ny + nz * nz));
    v.pos[0] = x, v.pos[1] = y, v.pos[2] = z;
    v.normal[0] = nx / l, v.normal[1] = ny / l, v.normal[2] = nz / l;
    v.uv[0] = (colour % SWATCHES + .5f) / SWATCHES, v.uv[1] = (colour / SWATCHES + .5f) / SWATCHES;
    return v;
}
float capsule(float x, float y, float ax, float ay, float bx, float by, float r) { // distance to a line with round ends
    const float px = x - ax, py = y - ay, dx = bx - ax, dy = by - ay,
                t = std::clamp((px * dx + py * dy) / (dx * dx + dy * dy), 0.f, 1.f);
    return hypotf(px - dx * t, py - dy * t) - r;
}
float blend(float a, float b, float k) { // the smaller, with a round join
    const float h = std::clamp(0.5f + 0.5f * (b - a) / k, 0.f, 1.f);
    return b + (a - b) * h - k * h * (1 - h);
}
float outline(float x, float y) { // < 0 inside the controller seen from the front
    x = fabsf(x);
    const float qx = std::max(x - 1.15f, 0.f), qy = std::max(fabsf(y - 0.5f) - 0.2f, 0.f),
                mid = hypotf(qx, qy) - 0.62f; // the middle
    const float grip = capsule(x, y, 1.6f, 0.55f, 2.02f, -1.12f, 0.56f);
    return blend(mid, grip, 0.45f);
}
float thick(float x, float y, bool front) { // how far the surface is from the middle plane
    const float d = -outline(x, y), edge = front ? 0.42f : 0.55f;
    if (d <= 0)
        return 0;
    const float u = std::min(d / edge, 1.f), round = sqrtf(1 - (1 - u) * (1 - u));
    float t = (front ? 0.40f : 0.50f) * round;
    if (!front) // the grips are fuller behind
        t += 0.22f * round * std::clamp((fabsf(x) - 1.0f) / 0.8f, 0.f, 1.f);
    return t;
}
void body(Strips &out) {
    const int NX = 60, NY = 40;
    const float X0 = -2.75f, X1 = 2.75f, Y0 = -1.85f, Y1 = 1.3f, dx = (X1 - X0) / NX, dy = (Y1 - Y0) / NY;
    struct P {
        float x, y;
        bool in;
    };
    std::vector<P> p((NX + 1) * (NY + 1));
    for (int j = 0; j <= NY; j++)
        for (int i = 0; i <= NX; i++) {
            P &q = p[j * (NX + 1) + i];
            q.x = X0 + i * dx, q.y = Y0 + j * dy;
            q.in = outline(q.x, q.y) < 0;
            for (int k = 0; k < 8 && !q.in; k++) { // points outside go to the edge
                const float e = 1e-3f, d = outline(q.x, q.y), gx = (outline(q.x + e, q.y) - d) / e,
                            gy = (outline(q.x, q.y + e) - d) / e, g = std::max(1e-6f, gx * gx + gy * gy);
                q.x -= gx * d / g, q.y -= gy * d / g;
            }
        }
    for (int side = 0; side < 2; side++) {
        const bool front = !side;
        auto at = [&](const P &q) {
            const float e = 2e-3f, s = front ? 1.f : -1.f, z = thick(q.x, q.y, front);
            if (!q.in) { // on the edge: the normal points outwards
                const float d = outline(q.x, q.y);
                return vertex(q.x, q.y, 0, (outline(q.x + e, q.y) - d) / e, (outline(q.x, q.y + e) - d) / e, s * 0.15f,
                              BODY);
            }
            float nx = -(thick(q.x + e, q.y, front) - thick(q.x - e, q.y, front)) / (2 * e),
                  ny = -(thick(q.x, q.y + e, front) - thick(q.x, q.y - e, front)) / (2 * e);
            const float steep = hypotf(nx, ny);
            if (steep > 6)
                nx *= 6 / steep, ny *= 6 / steep;
            return vertex(q.x, q.y, s * z, nx, ny, s, BODY);
        };
        for (int j = 0; j < NY; j++) {
            std::vector<Vertex> strip;
            for (int i = 0; i <= NX; i++) {
                const P &a = p[j * (NX + 1) + i], &b = p[(j + 1) * (NX + 1) + i];
                // a column belongs to the strip if a cell beside it has a corner inside
                auto cell = [&](int ci) {
                    if (ci < 0 || ci >= NX)
                        return false;
                    return p[j * (NX + 1) + ci].in || p[j * (NX + 1) + ci + 1].in || p[(j + 1) * (NX + 1) + ci].in ||
                           p[(j + 1) * (NX + 1) + ci + 1].in;
                };
                if (cell(i - 1) || cell(i)) {
                    if (front)
                        strip.push_back(at(a)), strip.push_back(at(b));
                    else
                        strip.push_back(at(b)), strip.push_back(at(a));
                }
                if (!cell(i) && strip.size() >= 4)
                    out.push_back(strip);
                if (!cell(i))
                    strip.clear();
            }
        }
    }
}
// a round thing standing on the face at (cx, cy, z): side wall of radius r up to z + h, then a cap that bulges by "dome"
void knob(Strips &out, float cx, float cy, float z, float r, float h, float dome, int colour, int n = 14) {
    const float PI2 = 6.2831853f;
    std::vector<Vertex> wall;
    for (int k = 0; k <= n; k++) {
        const float c = cosf(PI2 * k / n), s = sinf(PI2 * k / n);
        wall.push_back(vertex(cx + r * c, cy + r * s, z + h, c, s, 0.2f, colour));
        wall.push_back(vertex(cx + r * c, cy + r * s, z - 0.05f, c, s, 0, colour));
    }
    out.push_back(wall);
    const int RINGS = 3;
    for (int j = 0; j < RINGS; j++) {
        std::vector<Vertex> cap;
        for (int k = 0; k <= n; k++) {
            const float c = cosf(PI2 * k / n), s = sinf(PI2 * k / n);
            for (int e = 1; e >= 0; e--) {
                const float f = (float)(j + e) / RINGS, rr = r * f, zz = z + h + dome * (1 - f * f),
                            slope = 2 * dome * f / std::max(r, 1e-3f);
                cap.push_back(vertex(cx + rr * c, cy + rr * s, zz, c * slope, s * slope, 1, colour));
            }
        }
        out.push_back(cap);
    }
}
void block(Strips &out, float x0, float y0, float x1, float y1, float z0, float z1,
           int colour) { // a box without its back
    auto quad = [&](const float (&a)[3], const float (&b)[3], const float (&c)[3], const float (&d)[3], float nx,
                    float ny, float nz) {
        out.push_back({vertex(a[0], a[1], a[2], nx, ny, nz, colour), vertex(b[0], b[1], b[2], nx, ny, nz, colour),
                       vertex(c[0], c[1], c[2], nx, ny, nz, colour), vertex(d[0], d[1], d[2], nx, ny, nz, colour)});
    };
    quad({x0, y0, z1}, {x1, y0, z1}, {x0, y1, z1}, {x1, y1, z1}, 0, 0, 1);
    quad({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z0}, {x0, y1, z1}, -1, 0, 0);
    quad({x1, y0, z1}, {x1, y0, z0}, {x1, y1, z1}, {x1, y1, z0}, 1, 0, 0);
    quad({x0, y0, z0}, {x1, y0, z0}, {x0, y0, z1}, {x1, y0, z1}, 0, -1, 0);
    quad({x0, y1, z1}, {x1, y1, z1}, {x0, y1, z0}, {x1, y1, z0}, 0, 1, 0);
}
void blob(Strips &out, float cx, float cy, float cz, float rx, float ry, float rz, int colour) { // an ellipsoid
    const int NA = 12, NB = 7;
    const float PI = 3.14159265f;
    for (int j = 0; j < NB; j++) {
        std::vector<Vertex> s;
        for (int k = 0; k <= NA; k++)
            for (int e = 0; e < 2; e++) {
                const float b = PI * (j + e) / NB - PI / 2, a = 2 * PI * k / NA, x = cosf(b) * cosf(a), y = sinf(b),
                            z = cosf(b) * sinf(a);
                s.push_back(vertex(cx + rx * x, cy + ry * y, cz + rz * z, x / rx, y / ry, z / rz, colour));
            }
        out.push_back(s);
    }
}
G1Model controller(const std::string &material) {
    Strips s;
    body(s);
    auto top = [](float x, float y) {
        return thick(x, y, true);
    };
    for (float side : {-1.f, 1.f}) { // bumpers and triggers, behind the top edge
        blob(s, side * 1.5f, 1.02f, -0.12f, 0.62f, 0.2f, 0.3f, SHOULDER);
        blob(s, side * 1.52f, 0.86f, -0.52f, 0.36f, 0.36f, 0.34f, SHOULDER);
    }
    const float LX = -1.5f, LY = 0.62f, RX = 0.72f, RY = -0.12f; // the sticks: left one up, right one down
    for (int k = 0; k < 2; k++) {
        const float x = k ? RX : LX, y = k ? RY : LY, z = top(x, y);
        knob(s, x, y, z - 0.02f, 0.4f, 0.03f, 0.0f, WELL, 16);
        knob(s, x, y, z, 0.15f, 0.26f, 0, STICK, 10);
        knob(s, x, y, z + 0.24f, 0.3f, 0.07f, 0.05f, STICK, 16);
    }
    {
        const float x = -0.72f, y = -0.12f, z = top(x, y); // the pad
        knob(s, x, y, z - 0.02f, 0.4f, 0.03f, 0, WELL, 16);
        block(s, x - 0.33f, y - 0.11f, x + 0.33f, y + 0.11f, z, z + 0.1f, PAD);
        block(s, x - 0.11f, y - 0.33f, x + 0.11f, y + 0.33f, z, z + 0.1f, PAD);
    }
    const float BX = 1.5f, BY = 0.62f, D = 0.29f; // A below, B right, X left, Y above
    const struct {
        float x, y;
        int colour;
    } FACE[4] = {{0, -D, C_A}, {D, 0, C_B}, {-D, 0, C_X}, {0, D, C_Y}};
    for (auto &f : FACE)
        knob(s, BX + f.x, BY + f.y, top(BX + f.x, BY + f.y), 0.145f, 0.05f, 0.05f, f.colour, 12);
    knob(s, 0, 0.93f, top(0, 0.93f), 0.2f, 0.03f, 0.06f, GUIDE, 16);
    for (float side : {-1.f, 1.f})
        knob(s, side * 0.42f, 0.58f, top(side * 0.42f, 0.58f), 0.075f, 0.02f, 0.02f, TINY, 8);
    for (auto &strip : s) // the middle of the box in the middle
        for (Vertex &v : strip)
            v.pos[1] += 0.27f, v.pos[2] = -v.pos[2], v.normal[2] = -v.normal[2]; // the game looks at it from -z
    G1Model m;
    m.lods.resize(1);
    m.lods[0].resize(1);
    m.lods[0][0].texture = material;
    m.lods[0][0].strips = std::move(s);
    return m;
}
Bytes swatches(u8 alpha) { // 64 x 64, 16 plain colours
    Bytes px(64 * 64 * 4);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            const u32 c = SWATCH[y / 16 * SWATCHES + x / 16];
            u8 *d = &px[(y * 64 + x) * 4];
            d[0] = (u8)(c >> 16), d[1] = (u8)(c >> 8), d[2] = (u8)c, d[3] = alpha;
        }
    return pst16(64, 64, px);
}

std::map<std::string, Bytes> g_files; // by name without folders, lower case
void build() {
    static bool done = false;
    if (done)
        return;
    done = true;
    const struct {
        const char *shape, *letter;
        u32 colour;
        int frames;
    } FOUR[4] = {
        {"x", "A", GREEN, 17}, {"circle", "B", RED, 17}, {"square", "X", BLUE, 17}, {"triangle", "Y", YELLOW, 11}};
    for (auto &f : FOUR) {
        g_files[std::string("icon_") + f.shape + ".pst"] = barIcon(f.colour, f.letter);
        g_files[std::string("icon_") + f.shape + "_on.atm"] = barIconOn(f.colour, f.letter, f.frames);
        g_files[std::string("button_") + f.shape + ".pst"] = bigIcon(f.colour, f.letter);
    }
    g_files["button_x_sm.pst"] = barIcon(GREEN, "A");
    g_files["button_l1.pst"] = largeShoulder("LB", false);
    g_files["button_r1.pst"] = largeShoulder("RB", false);
    g_files["button_l2.pst"] = largeShoulder("LT", true);
    g_files["button_r2.pst"] = largeShoulder("RT", true);
    g_files["button_start.pst"] = menuButton();
    g_files["button_select.pst"] = viewButton();
    g_files["icon_r1.pst"] = bumper(0);
    {
        std::vector<Bytes> frames;
        for (int k = 0; k < 6; k++)
            frames.push_back(bumper(sinf(3.14159265f * k / 5)));
        g_files["icon_r1_on.atm"] = film(frames);
    }
    g_files["controller.psg"] = controller("ps2_buttons").psg("controller");
    g_files["controller_alpha.psg"] = controller("ps2_buttons_alpha").psg("controller");
    g_files["ps2_buttons.pst"] = swatches(255);
    g_files["ps2_buttons_alpha.pst"] = swatches(96); // the other players' controllers, until they join
    size_t bytes = 0;
    for (auto &f : g_files)
        bytes += f.second.size();
    rt_log("[xbox] %zu files drawn (%zu bytes)\n", g_files.size(), bytes);
}
} // namespace

// The game's own way to a file of its own on the disc only works for a name that no archive has: an archive's entry of that
// name is hidden first (its name gets another first letter). With the PlayStation look it is our file that is hidden.
WRAP(ArcFind) { // file layer a0, name a1 -> index, or -1: not in an archive (then the disc is asked)
    static const bool off = getenv("ATV_NOXBOX") != nullptr;
    const u32 fs = arg(c, 0), nameAt = arg(c, 1);
    O_ArcFind(c);
    if (off || !rd32(fs + 0x138))
        return;
    std::string name = guest_str(nameAt, 200), base;
    for (char &ch : name)
        ch = (char)tolower((unsigned char)ch);
    base = name.substr(name.find_last_of("\\/") + 1);
    if (base.size() < 7 || (base.compare(0, 5, "icon_") && base.compare(0, 7, "button_") &&
                            base.compare(0, 10, "controller") && base.compare(0, 11, "ps2_buttons")))
        return;
    build();
    const auto it = g_files.find(base);
    if (it == g_files.end())
        return;
    const bool want = xboxLook();
    for (int tries = 0; tries < 8 && c->r[2].w[0] != (u32)-1; tries++) {
        const u32 entry = rd32(fs + 0x11c) + c->r[2].w[0] * 0x20, from = rd32(fs + 0x14) + rd32(entry) * 0x28;
        const bool ours = (rd32(from + 0xc) & 4) != 0; // a file of its own
        if (ours == want)
            return;
        wr8(rd32(entry + 8), '~');
        c->r[4].w[0] = fs, c->r[5].w[0] = nameAt;
        O_ArcFind(c);
    }
    if (!want)
        return;
    for (char &ch : name)
        ch = (char)toupper((unsigned char)ch);
    u32 lsn, size;
    if (!iso_overlaid(name, lsn, size))
        iso_overlay(name, it->second);
    if (getenv("ATV_FILELOG"))
        rt_log("[xbox] %s\n", name.c_str());
}