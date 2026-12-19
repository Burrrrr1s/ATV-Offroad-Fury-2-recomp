// Direct3D 11 backend of the GS (see gs_hw.h).
//
// Render targets live on the graphics card only, at g_sx x g_sy times the PS2 size.  The game never reads drawn pixels back
// with the CPU; it only textures from its own targets (glow effect), which is handled by binding the target itself.
#include "rt.h"
#include "gs_hw.h"
#include "texpack.h"
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <cstring>
#include <atomic>
#include <map>
#include <unordered_map>
#include <vector>

static ID3D11Device *dev;
static ID3D11DeviceContext *dc;
static IDXGISwapChain1 *swap;
static ID3D11RenderTargetView *backRtv;
static int backW, backH;
static float g_sx = 1, g_sy = 1; // render size / PS2 size (fractional: 1920x1080 is 3 x 2.41)
static int sxi(float v) {
    return (int)lroundf(v * g_sx);
}
static int syi(float v) {
    return (int)lroundf(v * g_sy);
}
static u64 g_frame;

template <class T> static void rel(T *&p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}
static bool bad(HRESULT hr, const char *what) {
    if (SUCCEEDED(hr))
        return false;
    static int n = 0;
    if (n++ < 20)
        rt_log("[d3d] %s failed: %08x\n", what, (unsigned)hr);
    return true;
}

// ------------------------------------------------------------------ shaders
static const char *g_hlsl = R"(
cbuffer C : register(b0) {
    float4 posScale;    // xy: pixels -> clip scale, zw: offset
    float4 uvScale;     // xy: uv scale, z: depth scale, w: fixed texture alpha (<0: none)
    float4 uvClamp;     // u0,u1,v0,v1
    float4 fogCol;
    int4 m0;            // tme, tfx, tcc, fge
    int4 m1;            // ate, atst, aref, blend mode
    float4 m2;          // x: FIX alpha (<0: source alpha), y: clamp u, z: clamp v, w: depth bias (Z units)
};
Texture2D tex : register(t0);
SamplerState smp : register(s0);
struct VI { float2 p : P; float z : Z; float4 c : C; float3 stq : T; float f : F; };
struct VO { float4 p : SV_Position; linear float4 c : C; linear float3 stq : T; linear float f : F; };
VO vs(VI i) {
    VO o;
    o.p = float4(i.p * posScale.xy + posScale.zw, (i.z + m2.w) * uvScale.z, 1);
    o.c = i.c; o.stq = i.stq; o.f = i.f;
    return o;
}
struct PO { float4 c : SV_Target0; float4 a : SV_Target1; };
PO ps(VO i) {
    float4 c = i.c;
    if (m0.x) {
        float q = i.stq.z; if (q == 0) q = 1e-10;
        float2 uv = i.stq.xy / q;
        if (m2.y) uv.x = clamp(uv.x, uvClamp.x, uvClamp.y);
        if (m2.z) uv.y = clamp(uv.y, uvClamp.z, uvClamp.w);
        float4 t = tex.Sample(smp, uv * uvScale.xy);
        if (uvScale.w >= 0) t.a = uvScale.w;
        float4 o;
        const float k = 255.0 / 128.0;
        if (m0.y == 0) o = t * c * k;
        else if (m0.y == 1) o = t;
        else if (m0.y == 2) o = float4(t.rgb * c.rgb * k + c.a, t.a + c.a);
        else o = float4(t.rgb * c.rgb * k + c.a, t.a);
        if (!m0.z) o.a = c.a;
        c = saturate(o);
    }
    if (m1.x) {
        int a = (int)(c.a * 255.0 + 0.5), r = m1.z; bool ok = true;
        switch (m1.y) {
        case 0: ok = false; break; case 2: ok = a < r; break; case 3: ok = a <= r; break; case 4: ok = a == r; break;
        case 5: ok = a >= r; break; case 6: ok = a > r; break; case 7: ok = a != r; break;
        }
        if (!ok) discard;
    }
    if (m0.w) c.rgb = lerp(fogCol.rgb, c.rgb, saturate(i.f / 255.0));
    float as = m2.x >= 0 ? m2.x : c.a * 255.0 / 128.0;
    PO o;
    o.a = saturate(as).xxxx;
    if (m1.w == 1) o.c = float4(saturate(c.rgb * as), c.a);
    else if (m1.w == 2) o.c = float4(saturate(as).xxx, c.a);
    else o.c = c;
    return o;
}
// whole-target copies
cbuffer B : register(b1) { float4 src; float4 px; };   // src: uv origin, uv size; px: output pixel in uv
struct BO { float4 p : SV_Position; float2 uv : T; };
BO vsb(uint id : SV_VertexID) {
    BO o; float2 t = float2((id & 1) * 2, (id & 2));
    o.p = float4(t.x * 2 - 1, 1 - t.y * 2, 0, 1); o.uv = src.xy + t * src.zw;
    return o;
}
float4 psb(BO i) : SV_Target {
    float2 d = px.xy * 0.25;
    return float4((tex.Sample(smp, i.uv + d).rgb + tex.Sample(smp, i.uv - d).rgb
        + tex.Sample(smp, i.uv + float2(d.x, -d.y)).rgb + tex.Sample(smp, i.uv + float2(-d.x, d.y)).rgb) * 0.25, 1);
}
float4 psc(BO i) : SV_Target { return tex.Sample(smp, i.uv); }
)";

struct CB {
    float posScale[4], uvScale[4], uvClamp[4], fogCol[4];
    int m0[4], m1[4];
    float m2[4];
};

static ID3D11VertexShader *g_vs, *g_vsb;
static ID3D11PixelShader *g_ps, *g_psb, *g_psc;
static ID3D11InputLayout *g_il;
static ID3D11Buffer *g_vb, *g_cb, *g_cbb;
static ID3D11RasterizerState *g_rs, *g_rsNoSc;
static ID3D11SamplerState *g_smp[2][2][2]; // [wrap u][wrap v][mip]
static const u32 VB_VERTS = 1u << 20;

static ID3DBlob *compile(const char *entry, const char *target) {
    ID3DBlob *b = nullptr, *e = nullptr;
    HRESULT hr = D3DCompile(g_hlsl, strlen(g_hlsl), "gs", nullptr, nullptr, entry, target,
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &b, &e);
    if (FAILED(hr))
        rt_log("[d3d] shader %s: %s\n", entry, e ? (const char *)e->GetBufferPointer() : "?");
    rel(e);
    return b;
}

// ------------------------------------------------------------------ resolution
static DisplayMode g_dm = {640, 448, false, -1, ""};
static bool g_wideNow = false;
static void freeTargets();
static void setMode(const DisplayMode &dm) {
    g_dm = dm;
    g_sx = dm.w / 640.f;
    g_sy = dm.h / 448.f;
    freeTargets();
    window_set_res_name(dm.name);
    rt_log("[d3d] display: %s (%dx%d)\n", dm.name, dm.w, dm.h);
}

// ------------------------------------------------------------------ targets
struct Rt {
    u32 bp, bw, psm;
    int w, h; // real size in pixels
    ID3D11Texture2D *t;
    ID3D11RenderTargetView *rtv;
    ID3D11ShaderResourceView *srv;
    int rows; // GS rows drawn so far (extent in memory)
    bool valid, stale; // stale: the CPU wrote the same buffer; reload before use
};
struct Zb {
    u32 bp, bw;
    ID3D11Texture2D *t;
    ID3D11DepthStencilView *dsv;
};
static std::map<u32, Rt> g_rt; // by bp
static std::map<u64, Zb> g_zb; // by bp, bw

static void freeTargets() {
    for (auto &k : g_rt) {
        rel(k.second.t);
        rel(k.second.rtv);
        rel(k.second.srv);
    }
    for (auto &k : g_zb) {
        rel(k.second.t);
        rel(k.second.dsv);
    }
    g_rt.clear();
    g_zb.clear();
}
static void blit(ID3D11ShaderResourceView *srv, ID3D11RenderTargetView *rtv, float x, float y, float w, float h,
                 float u, float v, float uw, float vh, ID3D11PixelShader *ps) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (bad(dc->Map(g_cbb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "map"))
        return;
    float b[8] = {u, v, uw, vh, w > 0 ? uw / w : 0, h > 0 ? vh / h : 0, 0, 0};
    memcpy(m.pData, b, sizeof b);
    dc->Unmap(g_cbb, 0);
    ID3D11ShaderResourceView *none = nullptr;
    dc->PSSetShaderResources(0, 1, &none);
    dc->OMSetRenderTargets(1, &rtv, nullptr);
    dc->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    dc->OMSetDepthStencilState(nullptr, 0);
    D3D11_VIEWPORT vp = {x, y, w, h, 0, 1};
    dc->RSSetViewports(1, &vp);
    dc->RSSetState(g_rsNoSc);
    dc->IASetInputLayout(nullptr);
    dc->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dc->VSSetShader(g_vsb, nullptr, 0);
    dc->PSSetShader(ps, nullptr, 0);
    dc->VSSetConstantBuffers(1, 1, &g_cbb);
    dc->PSSetConstantBuffers(1, 1, &g_cbb);
    dc->PSSetShaderResources(0, 1, &srv);
    dc->PSSetSamplers(0, 1, &g_smp[1][1][0]);
    dc->Draw(3, 0);
    dc->PSSetShaderResources(0, 1, &none);
}
static ID3D11ShaderResourceView *tempTex(const u32 *rgba, int w, int h) {
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = w;
    d.Height = h;
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_IMMUTABLE;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA s = {rgba, (UINT)w * 4, 0};
    ID3D11Texture2D *t = nullptr;
    ID3D11ShaderResourceView *v = nullptr;
    if (bad(dev->CreateTexture2D(&d, &s, &t), "temp texture"))
        return nullptr;
    bad(dev->CreateShaderResourceView(t, nullptr, &v), "temp view");
    rel(t);
    return v;
}
// bring a target up to date with what the CPU put into local memory
static void loadFromMemory(Rt &r) {
    r.stale = false;
    int w = (int)r.bw * 64, h = 448;
    std::vector<u32> px((size_t)w * h);
    gs_decode_frame(r.psm, r.bp, r.bw, 0, 0, w, h, px.data());
    if (ID3D11ShaderResourceView *v = tempTex(px.data(), w, h)) {
        blit(v, r.rtv, 0, 0, (float)w * g_sx, (float)h * g_sy, 0, 0, 1, 1, g_psc);
        v->Release();
    }
}
static Rt *getRt(u32 bp, u32 bw, u32 psm) {
    if (!bw)
        bw = 1;
    auto it = g_rt.find(bp);
    if (it != g_rt.end() && it->second.bw != bw) {
        rel(it->second.t);
        rel(it->second.rtv);
        rel(it->second.srv);
        g_rt.erase(it);
        it = g_rt.end();
    }
    if (it == g_rt.end()) {
        Rt r = {};
        r.bp = bp;
        r.bw = bw;
        r.psm = psm;
        r.w = sxi(bw * 64.f);
        r.h = syi(512.f);
        D3D11_TEXTURE2D_DESC d = {};
        d.Width = r.w;
        d.Height = r.h;
        d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        if (bad(dev->CreateTexture2D(&d, nullptr, &r.t), "target") ||
            bad(dev->CreateRenderTargetView(r.t, nullptr, &r.rtv), "rtv") ||
            bad(dev->CreateShaderResourceView(r.t, nullptr, &r.srv), "srv"))
            return nullptr;
        float black[4] = {0, 0, 0, 0};
        dc->ClearRenderTargetView(r.rtv, black);
        rt_log("[d3d] target %x: %dx%d\n", bp, r.w, r.h);
        it = g_rt.emplace(bp, r).first;
        it->second.stale = bw == 8; // a screen: start from what memory holds
    }
    Rt &r = it->second;
    r.psm = psm;
    r.valid = true;
    if (r.stale)
        loadFromMemory(r);
    return &r;
}
static Zb *getZb(u32 bp, u32 bw) {
    if (!bw)
        bw = 1;
    u64 k = (u64)bp << 32 | bw;
    auto it = g_zb.find(k);
    if (it == g_zb.end()) {
        Zb z = {};
        z.bp = bp;
        z.bw = bw;
        D3D11_TEXTURE2D_DESC d = {};
        d.Width = sxi(bw * 64.f);
        d.Height = syi(512.f);
        d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_D32_FLOAT;
        d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        if (bad(dev->CreateTexture2D(&d, nullptr, &z.t), "depth") ||
            bad(dev->CreateDepthStencilView(z.t, nullptr, &z.dsv), "dsv"))
            return nullptr;
        dc->ClearDepthStencilView(z.dsv, D3D11_CLEAR_DEPTH, 0.0f, 0);
        it = g_zb.emplace(k, z).first;
    }
    return &it->second;
}

// ------------------------------------------------------------------ textures
struct HwTex {
    ID3D11Texture2D *t;
    ID3D11ShaderResourceView *v;
    u64 used, made; // frames
    u32 bytes;
    bool big;
};
static std::unordered_map<u64, HwTex> g_tex;
static u64 g_texBytes, g_texMade;

HwTex *hw_tex_find(u64 key) {
    auto it = g_tex.find(key);
    if (it == g_tex.end())
        return nullptr;
    it->second.used = g_frame;
    return &it->second;
}
static void takeReplacements() {
    std::vector<TexDone> done;
    if (texpack_take(done))
        for (TexDone &r : done) { // replacements that finished loading
            auto it = g_tex.find(r.key);
            ID3D11ShaderResourceView *v = nullptr;
            if (it == g_tex.end() || FAILED(dev->CreateShaderResourceView(r.tex, nullptr, &v))) {
                r.tex->Release();
                continue;
            }
            HwTex &x = it->second;
            rel(x.v);
            rel(x.t);
            x.v = v;
            x.t = r.tex;
            g_texBytes += r.bytes;
            g_texBytes -= x.bytes;
            x.bytes = r.bytes;
        }
}
HwTex *hw_tex_make(u64 key, const u32 *rgba, int w, int h) {
    HwTex x = {};
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = w;
    d.Height = h;
    d.MipLevels = 0;
    d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    if (bad(dev->CreateTexture2D(&d, nullptr, &x.t), "texture") ||
        bad(dev->CreateShaderResourceView(x.t, nullptr, &x.v), "texture view")) {
        rel(x.t);
        return nullptr;
    }
    dc->UpdateSubresource(x.t, 0, nullptr, rgba, w * 4, 0);
    dc->GenerateMips(x.v);
    x.used = x.made = g_frame;
    x.big = w * h >= 0x40000;
    x.bytes = w * h * 16 / 3;
    g_texBytes += x.bytes;
    g_texMade++;
    g_tex[key] = x;
    texpack_request(key, rgba, w, h);
    takeReplacements();
    return &g_tex[key];
}
static void trimTextures() { // only between frames: no draw is pending
    takeReplacements();
    if (g_frame % 30 == 0) // movie pictures: each is a new texture, shown for a frame or two
        for (auto it = g_tex.begin(); it != g_tex.end();) {
            const HwTex &x = it->second;
            if (x.big && x.used - x.made <= 4 && g_frame - x.used > 30) {
                g_texBytes -= x.bytes;
                rel(it->second.v);
                rel(it->second.t);
                it = g_tex.erase(it);
            } else
                ++it;
        }
    if (g_texBytes < (4ull << 30))
        return;
    for (auto it = g_tex.begin(); it != g_tex.end();) {
        if (g_frame - it->second.used > 120) {
            g_texBytes -= it->second.bytes;
            rel(it->second.v);
            rel(it->second.t);
            it = g_tex.erase(it);
        } else
            ++it;
    }
}

// ------------------------------------------------------------------ drawing
static std::vector<HwVtx> g_verts;
static HwDraw g_d;
static bool g_haveState;
static u32 g_vbPos;
static u64 g_draws, g_tris;
static std::map<u32, ID3D11BlendState *> g_bs;
static std::map<u32, ID3D11DepthStencilState *> g_ds;

// B_MIX: Cs*As + Cd*(1-As); B_DSTADD: Cd + Cd*As (first half of Cd*(1+As) - Cs*As)
enum { B_NONE, B_MIX, B_ADD, B_SUB, B_DSTADD };
static ID3D11BlendState *blendState(int kind, u32 mask) {
    u32 k = kind | mask << 4;
    auto &s = g_bs[k];
    if (!s) {
        D3D11_BLEND_DESC d = {};
        auto &t = d.RenderTarget[0];
        t.RenderTargetWriteMask = (UINT8)mask;
        t.BlendEnable = kind != B_NONE;
        t.SrcBlend = kind == B_DSTADD ? D3D11_BLEND_DEST_COLOR : D3D11_BLEND_ONE;
        t.DestBlend = kind == B_MIX ? D3D11_BLEND_INV_SRC1_ALPHA : D3D11_BLEND_ONE;
        t.BlendOp = kind == B_SUB ? D3D11_BLEND_OP_REV_SUBTRACT : D3D11_BLEND_OP_ADD;
        t.SrcBlendAlpha = D3D11_BLEND_ONE;
        t.DestBlendAlpha = D3D11_BLEND_ZERO;
        t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bad(dev->CreateBlendState(&d, &s), "blend state");
    }
    return s;
}
static ID3D11DepthStencilState *depthState(u32 ztst, bool write) {
    auto &s = g_ds[ztst | write << 4];
    if (!s) {
        D3D11_DEPTH_STENCIL_DESC d = {};
        d.DepthEnable = TRUE;
        d.DepthWriteMask = write ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        d.DepthFunc = ztst == 0   ? D3D11_COMPARISON_NEVER
                      : ztst == 1 ? D3D11_COMPARISON_ALWAYS
                      : ztst == 2 ? D3D11_COMPARISON_GREATER_EQUAL
                                  : D3D11_COMPARISON_GREATER;
        bad(dev->CreateDepthStencilState(&d, &s), "depth state");
    }
    return s;
}

static void flush() {
    if (g_verts.empty())
        return;
    const HwDraw &d = g_d;
    Rt *rt = getRt(d.fbp, d.fbw, d.fpsm);
    Rt *src = nullptr;
    if (d.tme && d.fromRt) {
        auto it = g_rt.find(d.rtBp);
        if (it != g_rt.end()) {
            src = &it->second;
            if (src->stale)
                loadFromMemory(*src);
        }
    }
    if (!rt || src == rt) {
        g_verts.clear();
        return;
    }
    float maxY = 0;
    for (auto &v : g_verts)
        maxY = std::max(maxY, v.y);
    // ATV_HWLOG=<from>-<to>: one line per batch drawn in that VBLANK range (debug)
    static int logFrom = -1, logTo = -1;
    static bool logInit = false;
    if (!logInit) {
        logInit = true;
        if (const char *e = getenv("ATV_HWLOG"))
            sscanf(e, "%d-%d", &logFrom, &logTo);
    }
    extern int g_vblankCount;
    if (g_vblankCount >= logFrom && g_vblankCount <= logTo) {
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, z0 = 1e30f, z1 = -1e30f;
        for (auto &v : g_verts) {
            x0 = std::min(x0, v.x), x1 = std::max(x1, v.x), y0 = std::min(y0, v.y), y1 = std::max(y1, v.y);
            z0 = std::min(z0, v.z), z1 = std::max(z1, v.z);
        }
        rt_log("[hw] v%d fbp %x fbw %u psm %x msk %08x zbp %x zpsm %x ztst %u zmsk %u tme %u rt %u(%x) abe %u "
               "A%u%u%u%u ate %u "
               "atst %u aref %u n %zu box %.0f-%.0f,%.0f-%.0f z %g-%g sc %d-%d,%d-%d\n",
               g_vblankCount, d.fbp, d.fbw, d.fpsm, d.fbmsk, d.zbp, d.zpsm, d.ztst, d.zmsk, d.tme, d.fromRt, d.rtBp,
               d.abe, d.abA, d.abB, d.abC, d.abD, d.ate, d.atst, d.aref, g_verts.size() / 3, x0, x1, y0, y1, z0, z1,
               d.scx0, d.scx1, d.scy0, d.scy1);
    }
    rt->rows = std::max(rt->rows, std::min({(int)maxY + 1, d.scy1 + 1, 512}));

    // depth: not bound when it has no effect (the effect targets are smaller than the Z buffer)
    const bool useZ = !(d.zmsk && d.ztst == 1);
    Zb *z = useZ ? getZb(d.zbp, d.fbw) : nullptr;
    ID3D11ShaderResourceView *none = nullptr;
    dc->PSSetShaderResources(0, 1, &none);
    dc->OMSetRenderTargets(1, &rt->rtv, z ? z->dsv : nullptr);
    dc->OMSetDepthStencilState(z ? depthState(d.ztst, !d.zmsk) : nullptr, 0);

    CB c = {};
    c.posScale[0] = 2.0f * g_sx / rt->w;
    c.posScale[1] = -2.0f * g_sy / rt->h; // GS samples at pixel corners, D3D at centres: + half a real pixel
    c.posScale[2] = -1.0f + 1.0f / rt->w;
    c.posScale[3] = 1.0f - 1.0f / rt->h;
    c.uvScale[0] = c.uvScale[1] = 1;
    c.uvScale[3] = -1;
    c.uvScale[2] = d.zpsm == 0x30 ? 1.0f / 4294967296.0f : d.zpsm == 0x31 ? 1.0f / 16777216.0f : 1.0f / 65536.0f;
    if (src) {
        c.uvScale[0] = (float)d.tw / (src->bw * 64);
        c.uvScale[1] = (float)d.th / 512;
        c.uvScale[3] = d.rtTa;
    }
    // Blended passes drawn again over the same surface with ZTST >= (track decals, terrain layers): the GS compares the
    // same integer depths, but D3D interpolates in floats per triangle, and where the passes are split into triangles
    // differently the second one lands a hair behind, losing whole scanline runs (streaks, worst when upscaled). A couple
    // of Z units in its favour; ATV_ZBIAS sets it (0: off).
    static const float zbias = getenv("ATV_ZBIAS") ? (float)atof(getenv("ATV_ZBIAS")) : 2.0f;
    c.m2[3] = d.abe && d.ztst == 2 ? zbias : 0.0f;
    c.uvClamp[0] = d.u0;
    c.uvClamp[1] = d.u1;
    c.uvClamp[2] = d.v0;
    c.uvClamp[3] = d.v1;
    for (int k = 0; k < 3; k++)
        c.fogCol[k] = ((d.fogcol >> (k * 8)) & 255) / 255.0f;
    c.m0[0] = d.tme && (src || d.tex);
    c.m0[1] = d.tfx;
    c.m0[2] = d.tcc;
    c.m0[3] = d.fge;
    c.m1[0] = d.ate;
    c.m1[1] = d.atst;
    c.m1[2] = d.aref;
    c.m2[0] = d.abC == 2 ? d.fix / 128.0f : d.abC == 1 ? 1.0f : -1.0f;
    c.m2[1] = d.wms == 2;
    c.m2[2] = d.wmt == 2;

    // blending: (A - B) * C + D
    int kind = B_NONE, second = -1, ps1 = 0, ps2 = 0;
    if (d.abe) {
        u32 f = d.abA | d.abB << 4 | d.abD << 8;
        // Cs*As + Cd*(1-As)
        if (f == 0x110) {
            kind = B_MIX;
            ps1 = 1;
        }
        // Cd + Cs*As
        else if (f == 0x120) {
            kind = B_ADD;
            ps1 = 1;
        }
        // Cd - Cs*As
        else if (f == 0x102) {
            kind = B_SUB;
            ps1 = 1;
        }
        // Cd*(1+As) - Cs*As
        else if (f == 0x101) {
            kind = B_DSTADD;
            ps1 = 2;
            second = B_SUB;
            ps2 = 1;
        }
        // Cs*As
        else if (f == 0x220) {
            kind = B_NONE;
            ps1 = 1;
        } else {
            static std::map<u32, int> seen;
            if (!seen[f]++)
                rt_log("[d3d] blend A%u B%u D%u not supported\n", d.abA, d.abB, d.abD);
            kind = B_MIX;
            ps1 = 1;
        }
    }
    u32 mask = 0;
    for (int k = 0; k < 4; k++)
        if (((d.fbmsk >> (k * 8)) & 255) != 255)
            mask |= 1u << k;
    if (d.fpsm == 1 || d.fpsm == 0x31)
        mask &= 7;

    // vertices
    const u32 n = (u32)g_verts.size();
    if (g_vbPos + n > VB_VERTS)
        g_vbPos = 0;
    D3D11_MAPPED_SUBRESOURCE m;
    if (bad(dc->Map(g_vb, 0, g_vbPos ? D3D11_MAP_WRITE_NO_OVERWRITE : D3D11_MAP_WRITE_DISCARD, 0, &m), "map vb")) {
        g_verts.clear();
        return;
    }
    memcpy((HwVtx *)m.pData + g_vbPos, g_verts.data(), n * sizeof(HwVtx));
    dc->Unmap(g_vb, 0);

    UINT stride = sizeof(HwVtx), off = 0;
    dc->IASetInputLayout(g_il);
    dc->IASetVertexBuffers(0, 1, &g_vb, &stride, &off);
    dc->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dc->VSSetShader(g_vs, nullptr, 0);
    dc->PSSetShader(g_ps, nullptr, 0);
    dc->VSSetConstantBuffers(0, 1, &g_cb);
    dc->PSSetConstantBuffers(0, 1, &g_cb);
    D3D11_VIEWPORT vp = {0, 0, (float)rt->w, (float)rt->h, 0, 1};
    dc->RSSetViewports(1, &vp);
    D3D11_RECT sc = {sxi(d.scx0), syi(d.scy0), sxi(d.scx1 + 1), syi(d.scy1 + 1)};
    dc->RSSetScissorRects(1, &sc);
    dc->RSSetState(g_rs);
    if (c.m0[0]) {
        ID3D11ShaderResourceView *v = src ? src->srv : d.tex->v;
        dc->PSSetShaderResources(0, 1, &v);
        dc->PSSetSamplers(0, 1, &g_smp[src || d.wms != 0][src || d.wmt != 0][!src && d.mip]);
    }
    // Alpha test with AFAIL: pixels that fail still write colour (1), Z only (2) or RGB only (3). Drawn as a second set of
    // passes with the inverted test and only those writes. ATST NEVER + Z only is how the game clears depth inside a
    // window without touching the picture (Rider & ATV preview, the freestyle screen).
    struct Variant {
        bool ate;
        int atst;
        u32 mask;
        bool zw;
    };
    Variant vars[2];
    int nv = 0;
    const bool zw = !d.zmsk;
    if (!d.ate || d.afail == 0 || d.atst == 1)
        vars[nv++] = {(bool)d.ate, (int)d.atst, mask, zw};
    else {
        static const int inv[8] = {1, 0, 5, 6, 7, 2, 3, 4};
        if (d.atst != 0)
            vars[nv++] = {true, (int)d.atst, mask, zw};
        u32 fm = d.afail == 2 ? 0 : d.afail == 3 ? (mask & 7) : mask;
        bool fz = d.afail == 2 && zw;
        if (fm || fz)
            vars[nv++] = {d.atst != 0, inv[d.atst & 7], fm, fz};
    }
    for (int v = 0; v < nv; v++) {
        c.m1[0] = vars[v].ate;
        c.m1[1] = vars[v].atst;
        dc->OMSetDepthStencilState(z ? depthState(d.ztst, vars[v].zw) : nullptr, 0);
        for (int pass = 0; pass < (second >= 0 ? 2 : 1); pass++) {
            c.m1[3] = pass ? ps2 : ps1;
            D3D11_MAPPED_SUBRESOURCE mc;
            if (bad(dc->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mc), "map cb"))
                break;
            memcpy(mc.pData, &c, sizeof c);
            dc->Unmap(g_cb, 0);
            dc->OMSetBlendState(blendState(pass ? second : kind, vars[v].mask), nullptr, 0xffffffff);
            dc->Draw(n, g_vbPos);
        }
    }
    g_vbPos += n;
    g_draws++;
    g_tris += n / 3;
    g_verts.clear();
}

void hw_set(const HwDraw &d) {
    flush();
    g_d = d;
    g_haveState = true;
}
// The HUD is drawn in screen coordinates (Q = 1, at the nearest depth) after the 3D view, which the 16:9 mode widens. Its
// triangles are squeezed by 3/4, so on a 16:9 screen they keep the shapes of the 4:3 original, and they keep their distance
// to the side they belong to: what starts in the left quarter of the screen goes with the left edge, what starts in the right
// quarter with the right edge, the rest with the middle. A triangle that touches the one before it (the next letter of a
// text, the other half of a picture) goes where that one went. Boxes (pause menu, questions, results) are built of big
// pieces: from the first of those on, everything in the frame stays in the middle, so a box and its texts stay together.
// Flat triangles at other depths are things in the world (far trees) and are left alone, as are full-width ones (fades,
// screen effects). Textured ones mark the start of the overlay in a frame; untextured ones count only after that.
static bool g_hudPhase = false, g_hudBox = false;
static struct {
    float x0, x1, y0, y1;
    int side;
} g_hudLast = {0, 0, 0, 0, -2};
static bool hud2d(HwVtx *w) {
    if (w[0].q != 1.0f || w[1].q != 1.0f || w[2].q != 1.0f || (g_d.tme && g_d.fromRt))
        return false; // not 2D, or a screen effect drawn from a picture of the screen
    if (w[0].z < 16777000.0f || w[1].z < 16777000.0f || w[2].z < 16777000.0f)
        return false; // in the world
    const float x0 = std::min({w[0].x, w[1].x, w[2].x}), x1 = std::max({w[0].x, w[1].x, w[2].x});
    const float y0 = std::min({w[0].y, w[1].y, w[2].y}), y1 = std::max({w[0].y, w[1].y, w[2].y});
    if (x1 - x0 >= 600)
        return false; // full width: stays where it is
    if (g_d.tme)
        g_hudPhase = true;
    else if (!g_hudPhase)
        return false;
    if (x1 - x0 >= 120 && y1 - y0 >= 100 && x1 > 160 && x0 < 480)
        g_hudBox = true;
    int side;
    const float overlap = std::min(y1, g_hudLast.y1) - std::max(y0, g_hudLast.y0);
    if (g_hudBox)
        side = 0;
    else if (g_hudLast.side != -2 && overlap > 0.5f * std::min(y1 - y0, g_hudLast.y1 - g_hudLast.y0) &&
             x0 >= g_hudLast.x0 - 2 && x0 <= g_hudLast.x1 + 4)
        side = g_hudLast.side;
    else {
        const float mid = (x0 + x1) * 0.5f;
        side = mid < 160 ? -1 : mid > 480 ? 1 : 0;
    }
    g_hudLast = {x0, x1, y0, y1, side};
    const float at = side < 0 ? 0.0f : side > 0 ? 640.0f : 320.0f;
    for (int k = 0; k < 3; k++)
        w[k].x = at + (w[k].x - at) * 0.75f;
    return true;
}
void hw_tri(const HwVtx *v) {
    if (!g_haveState)
        return;
    if (g_wideNow && g_d.fbw == 10) { // 16:9 3D frame on a screen buffer: keep the 2D overlay at 4:3 (hud2d)
        HwVtx w[3] = {v[0], v[1], v[2]};
        if (hud2d(w))
            v = w;
        g_verts.insert(g_verts.end(), v, v + 3);
        if (g_verts.size() >= 300000)
            flush();
        return;
    }
    g_verts.insert(g_verts.end(), v, v + 3);
    if (g_verts.size() >= 300000)
        flush();
}

bool hw_rt_usable(u32 bp, u32 bw) {
    if (g_haveState && g_d.fbp == bp && !g_verts.empty())
        return g_d.fbw == bw; // about to exist
    auto it = g_rt.find(bp);
    return it != g_rt.end() && it->second.valid && it->second.bw == bw;
}
void hw_upload_range(u32 b0, u32 b1, bool high, u32 bp, u32 bw, u32 psm) {
    for (auto &k : g_rt) {
        Rt &r = k.second;
        if (!r.valid)
            continue;
        if (high && r.psm == 1)
            continue; // the unused top byte of a 24-bit buffer
        u32 e = r.bp + r.bw * 32 * ((std::max(r.rows, 1) + 31) / 32);
        if (b1 < r.bp || b0 >= e)
            continue;
        flush();
        if (bp == r.bp && bw == r.bw && (psm == 0 || psm == 1)) {
            r.stale = true;
            r.psm = psm;
        } else
            r.valid = false, r.rows = 0;
    }
}

// a target now drawn in software: the card's copy is out of date (reloaded from local memory if used again)
void hw_invalidate(u32 bp) {
    auto it = g_rt.find(bp);
    if (it != g_rt.end())
        it->second.stale = true;
}

// ------------------------------------------------------------------ readback (GS local -> host transfers)
// A colour target drawn on the graphics card, read at GS resolution (one sample per GS pixel). false: the card has no
// newer copy of that buffer than local memory.
bool hw_readback(u32 bp, u32 bw, int x0, int y0, int w, int h, u32 *out) {
    auto it = g_rt.find(bp);
    if (it == g_rt.end() || !it->second.valid || it->second.stale || it->second.bw != (bw ? bw : 1) || w <= 0 || h <= 0)
        return false;
    flush();
    Rt &r = it->second;
    D3D11_TEXTURE2D_DESC d;
    r.t->GetDesc(&d);
    // only the scaled rectangle: the targets are display-sized
    int sx0 = std::min((int)(x0 * g_sx), (int)d.Width - 1), sy0 = std::min((int)(y0 * g_sy), (int)d.Height - 1);
    int sx1 = std::clamp((int)ceilf((x0 + w) * g_sx), sx0 + 1, (int)d.Width),
        sy1 = std::clamp((int)ceilf((y0 + h) * g_sy), sy0 + 1, (int)d.Height);
    static ID3D11Texture2D *s = nullptr;
    static UINT sw = 0, sh = 0;
    if (!s || sw < (UINT)(sx1 - sx0) || sh < (UINT)(sy1 - sy0)) {
        rel(s);
        sw = std::max<UINT>(sw, sx1 - sx0);
        sh = std::max<UINT>(sh, sy1 - sy0);
        D3D11_TEXTURE2D_DESC sd = d;
        sd.Width = sw;
        sd.Height = sh;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.BindFlags = 0;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        sd.MiscFlags = 0;
        if (bad(dev->CreateTexture2D(&sd, nullptr, &s), "readback staging")) {
            s = nullptr;
            sw = sh = 0;
            return false;
        }
    }
    D3D11_BOX box = {(UINT)sx0, (UINT)sy0, 0, (UINT)sx1, (UINT)sy1, 1};
    dc->CopySubresourceRegion(s, 0, 0, 0, 0, r.t, 0, &box);
    D3D11_MAPPED_SUBRESOURCE m;
    if (bad(dc->Map(s, 0, D3D11_MAP_READ, 0, &m), "map readback"))
        return false;
    for (int y = 0; y < h; y++) {
        int sy = std::clamp((int)((y0 + y + 0.5f) * g_sy), sy0, sy1 - 1) - sy0;
        const u32 *row = (const u32 *)((const u8 *)m.pData + (size_t)sy * m.RowPitch);
        for (int x = 0; x < w; x++)
            out[(size_t)y * w + x] = row[std::clamp((int)((x0 + x + 0.5f) * g_sx), sx0, sx1 - 1) - sx0];
    }
    dc->Unmap(s, 0);
    return true;
}

// ------------------------------------------------------------------ present
static void resizeBack(HWND h) {
    RECT rc;
    GetClientRect(h, &rc);
    int w = std::max<int>(rc.right, 8), hh = std::max<int>(rc.bottom, 8);
    if (backRtv && w == backW && hh == backH)
        return;
    dc->OMSetRenderTargets(0, nullptr, nullptr);
    rel(backRtv);
    dc->Flush();
    if (bad(swap->ResizeBuffers(0, w, hh, DXGI_FORMAT_UNKNOWN, 0), "ResizeBuffers"))
        return;
    ID3D11Texture2D *t = nullptr;
    if (!bad(swap->GetBuffer(0, IID_PPV_ARGS(&t)), "GetBuffer")) {
        bad(dev->CreateRenderTargetView(t, nullptr, &backRtv), "back rtv");
        rel(t);
    }
    backW = w;
    backH = hh;
}
static void shot(Rt &r, int w, int h) {
    D3D11_TEXTURE2D_DESC d;
    r.t->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags = 0;
    ID3D11Texture2D *s = nullptr;
    if (bad(dev->CreateTexture2D(&d, nullptr, &s), "staging"))
        return;
    dc->CopyResource(s, r.t);
    D3D11_MAPPED_SUBRESOURCE m;
    if (!bad(dc->Map(s, 0, D3D11_MAP_READ, 0, &m), "map staging")) {
        std::vector<u32> px((size_t)w * h);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                u32 c = ((u32 *)((u8 *)m.pData + y * m.RowPitch))[x];
                px[(size_t)y * w + x] = ((c & 255) << 16) | (c & 0xff00) | ((c >> 16) & 255);
            }
        dc->Unmap(s, 0);
        window_save_shot(px.data(), w, h);
    }
    rel(s);
}
void hw_present(u32 fbp, u32 fbw, u32 psm, int dbx, int dby, int w, int h) {
    flush();
    HWND hwnd = (HWND)window_handle();
    const bool want = window_want_shot();
    resizeBack(hwnd);
    auto it = g_rt.find(fbp);
    ID3D11ShaderResourceView *tmp = nullptr, *v;
    float u, vv, uw, vh;
    if (it != g_rt.end() && it->second.valid) {
        Rt &r = it->second;
        if (r.stale)
            loadFromMemory(r);
        v = r.srv;
        u = (float)dbx / (r.bw * 64);
        vv = dby / 512.0f;
        uw = (float)w / (r.bw * 64);
        vh = h / 512.0f;
        if (want)
            shot(r, std::min(sxi(w), r.w), std::min(syi(h), r.h));
    } else { // not drawn by us: straight from memory
        std::vector<u32> px((size_t)w * h);
        gs_decode_frame(psm, fbp, fbw, dbx, dby, w, h, px.data());
        v = tmp = tempTex(px.data(), w, h);
        u = vv = 0;
        uw = vh = 1;
        if (want) {
            for (auto &c : px)
                c = ((c & 255) << 16) | (c & 0xff00) | ((c >> 16) & 255);
            window_save_shot(px.data(), w, h);
        }
    }
    if (backRtv && v) {
        float black[4] = {0, 0, 0, 1};
        dc->ClearRenderTargetView(backRtv, black);
        // 4:3 as on a TV; 16:9 while the game draws a widened 3D view (menus and movies stay 4:3)
        extern int g_vblankCount;
        bool wide_view_now(); // game2.cpp
        const bool wide = g_wideNow = g_dm.wide && wide_view_now();
        const int an = wide ? 16 : 4, ad = wide ? 9 : 3;
        int pw = std::min(backW, backH * an / ad), ph = std::min(backH, backW * ad / an);
        blit(v, backRtv, (float)((backW - pw) / 2), (float)((backH - ph) / 2), (float)pw, (float)ph, u, vv, uw, vh,
             g_psb);
        ID3D11RenderTargetView *no = nullptr;
        dc->OMSetRenderTargets(1, &no, nullptr);
    }
    rel(tmp);
    HRESULT hr = swap->Present(0, 0);
    if (FAILED(hr)) {
        static int n = 0;
        if (n++ < 5)
            rt_log("[d3d] Present: %08x (removed: %08x)\n", (unsigned)hr, (unsigned)dev->GetDeviceRemovedReason());
    }
    g_frame++;
    g_hudPhase = g_hudBox = false;
    g_hudLast.side = -2;
    trimTextures();
    if (g_frame % 600 == 0) {
        u64 k, u;
        texpack_stats(k, u);
        unsigned long long tk = k, tu = u;
        rt_log("[d3d] %llu draws, %llu triangles per present; %zu textures (%llu MB), %llu made, %llu known %llu not\n",
               (unsigned long long)g_draws / 600, (unsigned long long)g_tris / 600, g_tex.size(),
               (unsigned long long)g_texBytes >> 20, (unsigned long long)g_texMade, tk, tu);
        g_draws = g_tris = 0;
    }

    DisplayMode dm = window_display();
    if (dm.gen != g_dm.gen) // settings changed: start over with new targets (the next frame fills them)
        setMode(dm);
}

// ------------------------------------------------------------------ start
bool gpu_init() {
    HWND hwnd = (HWND)window_handle();
    IDXGIFactory2 *fac = nullptr;
    IDXGIFactory6 *f6 = nullptr;
    IDXGIAdapter1 *ad = nullptr;
    if (bad(CreateDXGIFactory1(IID_PPV_ARGS(&fac)), "CreateDXGIFactory1"))
        return false;
    if (SUCCEEDED(fac->QueryInterface(IID_PPV_ARGS(&f6)))) {
        f6->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&ad));
        rel(f6);
    }
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    if (bad(D3D11CreateDevice(ad, ad ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &fl, 1,
                              D3D11_SDK_VERSION, &dev, nullptr, &dc),
            "D3D11CreateDevice"))
        return false;
    texpack_init(dev);
    if (ad) {
        DXGI_ADAPTER_DESC1 ds;
        ad->GetDesc1(&ds);
        rt_log("[d3d] Direct3D 11 on %ls\n", ds.Description);
        rel(ad);
    }
    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 3;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.Scaling = DXGI_SCALING_STRETCH;
    if (bad(fac->CreateSwapChainForHwnd(dev, hwnd, &sd, nullptr, nullptr, &swap), "CreateSwapChainForHwnd"))
        return false;
    fac->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
    rel(fac);

    ID3DBlob *vs = compile("vs", "vs_5_0"), *ps = compile("ps", "ps_5_0"), *vsb = compile("vsb", "vs_5_0"),
             *psb = compile("psb", "ps_5_0"), *psc = compile("psc", "ps_5_0");
    if (!vs || !ps || !vsb || !psb || !psc)
        return false;
    dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_vs);
    dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_vsb);
    dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &g_ps);
    dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_psb);
    dev->CreatePixelShader(psc->GetBufferPointer(), psc->GetBufferSize(), nullptr, &g_psc);
    D3D11_INPUT_ELEMENT_DESC il[] = {{"P", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                     {"Z", 0, DXGI_FORMAT_R32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                     {"C", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                     {"T", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                     {"F", 0, DXGI_FORMAT_R32_FLOAT, 0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    if (bad(dev->CreateInputLayout(il, 5, vs->GetBufferPointer(), vs->GetBufferSize(), &g_il), "input layout"))
        return false;
    D3D11_BUFFER_DESC bd = {};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = VB_VERTS * sizeof(HwVtx);
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    if (bad(dev->CreateBuffer(&bd, nullptr, &g_vb), "vb"))
        return false;
    bd.ByteWidth = sizeof(CB);
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (bad(dev->CreateBuffer(&bd, nullptr, &g_cb), "cb"))
        return false;
    bd.ByteWidth = 32;
    if (bad(dev->CreateBuffer(&bd, nullptr, &g_cbb), "cbb"))
        return false;
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = FALSE;
    rd.ScissorEnable = TRUE;
    dev->CreateRasterizerState(&rd, &g_rs);
    rd.ScissorEnable = FALSE;
    dev->CreateRasterizerState(&rd, &g_rsNoSc);
    for (int a = 0; a < 2; a++)
        for (int b = 0; b < 2; b++)
            for (int mp = 0; mp < 2; mp++) {
                D3D11_SAMPLER_DESC s = {};
                s.Filter = mp ? D3D11_FILTER_ANISOTROPIC : D3D11_FILTER_MIN_MAG_MIP_LINEAR;
                s.MaxAnisotropy = 16;
                s.AddressU = a ? D3D11_TEXTURE_ADDRESS_CLAMP : D3D11_TEXTURE_ADDRESS_WRAP;
                s.AddressV = b ? D3D11_TEXTURE_ADDRESS_CLAMP : D3D11_TEXTURE_ADDRESS_WRAP;
                s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
                s.ComparisonFunc = D3D11_COMPARISON_NEVER;
                s.MaxLOD = mp ? D3D11_FLOAT32_MAX : 0;
                bad(dev->CreateSamplerState(&s, &g_smp[a][b][mp]), "sampler");
            }
    setMode(window_display());
    g_verts.reserve(400000);
    return true;
}
