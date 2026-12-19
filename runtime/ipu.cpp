// IPU (image processing unit) for ATV Offroad Fury's compressed textures (PSXTextureMapManager::IPUDecompress):
//   toIPU DMA (the texture's bitstream) -> BCLR, FDEC (a one-byte header: IDP, DTD, AS, IVF, QST, MP1), FDEC 8 ->
//   IDEC (intra macroblocks to RGB16 with dithering, or RGB32) -> fromIPU DMA (16x16 pixels per macroblock, in decode order).
// IDEC's input is an MPEG macroblock layer. It is decoded by FFmpeg's MPEG-1/2 decoder (LGPL, linked as DLLs): the bits are
// wrapped in a sequence / picture header carrying the IPU's settings and one slice that runs through every macroblock, 64 to
// a row. The colour conversion, dithering and alpha thresholds are done here, as the IPU does them.
// The decode waits for the fromIPU transfer, whose size says how many macroblocks the game expects.
// Also: SETIQ (quantiser matrices), SETVQ, SETTH, the input FIFO register. BDEC/VDEC/CSC/PACK (used by movies, which go
// through the sceMpeg replacement instead) are logged and ignored.
#include "rt.h"
#include <algorithm>
#include <cmath>
#include <vector>
extern "C" {
#include <libavcodec/avcodec.h>
}

extern int g_vblankCount;
static std::vector<u8> g_in; // input FIFO: everything sent since the last BCLR
static u64 g_bit; // bits consumed
static bool g_texture; // a texture decode is in progress (BCLR .. fromIPU)
static u32 g_cmdResult, g_ctrl;
static u8 g_iq[64], g_niq[64]; // quantiser matrices, in zigzag order (as SETIQ receives them)
static bool g_iqSet;
static u32 g_th0, g_th1;
static u32 g_fifoWords[4];
static int g_fifoN;
static struct {
    bool pending = false;
    u32 cmd = 0;
    u64 bit = 0;
} g_idec; // an IDEC waiting for its output to be read
static std::vector<u8> g_out; // decoded output not yet read by fromIPU
static size_t g_outPos;

static u32 peekBits(u64 at, int n) {
    u32 v = 0;
    for (int k = 0; k < n; k++) {
        u64 b = at + k;
        u32 bit = (b >> 3) < g_in.size() ? (g_in[b >> 3] >> (7 - (b & 7))) & 1 : 0;
        v = (v << 1) | bit;
    }
    return v;
}

// --------------------------------------------------------------- bit writer for the synthetic MPEG stream
struct BitW {
    std::vector<u8> d;
    u32 acc = 0;
    int n = 0;
    void put(u32 v, int bits) {
        for (int k = bits - 1; k >= 0; k--) {
            acc = (acc << 1) | ((v >> k) & 1);
            if (++n == 8) {
                d.push_back((u8)acc);
                acc = 0;
                n = 0;
            }
        }
    }
    void align() {
        while (n)
            put(0, 1);
    }
    void start(u8 code) {
        align();
        put(0x000001, 24);
        put(code, 8);
    }
};

static AVCodecContext *g_dec[2]; // MPEG-2, MPEG-1
static AVFrame *g_frame;
static AVPacket *g_pkt;
static bool codecs() {
    if (g_frame)
        return g_dec[0] != nullptr;
    g_frame = av_frame_alloc();
    g_pkt = av_packet_alloc();
    const AVCodecID ids[2] = {AV_CODEC_ID_MPEG2VIDEO, AV_CODEC_ID_MPEG1VIDEO};
    for (int k = 0; k < 2; k++) {
        const AVCodec *cd = avcodec_find_decoder(ids[k]);
        g_dec[k] = cd ? avcodec_alloc_context3(cd) : nullptr;
        if (!g_dec[k]) {
            rt_log("[ipu] FFmpeg has no decoder %d\n", k);
            continue;
        }
        g_dec[k]->thread_count = 1;
        g_dec[k]->flags |= AV_CODEC_FLAG_LOW_DELAY;
        if (avcodec_open2(g_dec[k], cd, nullptr) < 0) {
            rt_log("[ipu] FFmpeg decoder %d did not open\n", k);
            avcodec_free_context(&g_dec[k]);
        }
    }
    return g_dec[0] != nullptr; // the MPEG-2 decoder is enough (this FFmpeg build has no separate MPEG-1 one)
}

// decode nMb macroblocks of the pending IDEC into g_out
static void runIdec(u32 nMb, bool rgb16) {
    g_idec.pending = false;
    const u32 cmd = g_idec.cmd;
    const int idp = (g_ctrl >> 16) & 3, as = (g_ctrl >> 20) & 1, ivf = (g_ctrl >> 21) & 1, qst = (g_ctrl >> 22) & 1,
              mp1 = (g_ctrl >> 23) & 1;
    const int qsc = (cmd >> 16) & 31, dtd = (cmd >> 24) & 1, dte = (cmd >> 26) & 1;
    const u32 per = 64; // macroblocks per row of the synthetic picture
    const u32 mbw = std::min(nMb, per), mbh = (nMb + per - 1) / per;
    const u32 w = mbw * 16, h = mbh * 16;
    BitW s;
    s.start(0xb3); // sequence header
    s.put(w, 12);
    s.put(h, 12);
    s.put(1, 4); // square pixels
    s.put(3, 4); // 25 fps
    s.put(0x3ffff, 18);
    s.put(1, 1);
    s.put(112, 10); // vbv buffer
    s.put(0, 1);
    s.put(1, 1); // load_intra_quantiser_matrix
    for (int k = 0; k < 64; k++)
        s.put(g_iqSet ? g_iq[k] : 0, 8);
    s.put(0, 1); // no non-intra matrix
    if (!mp1) {
        s.start(0xb5); // sequence extension
        s.put(1, 4);
        s.put(0x48, 8);
        s.put(dtd ? 0 : 1, 1); // progressive_sequence
        s.put(1, 2); // 4:2:0
        s.put(0, 2);
        s.put(0, 2);
        s.put(0, 12);
        s.put(1, 1);
        s.put(0, 8);
        s.put(1, 1); // low_delay
        s.put(0, 2);
        s.put(0, 5);
    }
    s.start(0x00); // picture header: I picture
    s.put(0, 10);
    s.put(1, 3);
    s.put(0xffff, 16);
    s.put(0, 1);
    if (!mp1) {
        s.start(0xb5); // picture coding extension
        s.put(8, 4);
        s.put(0xffff, 16); // f_codes
        s.put(idp, 2);
        s.put(3, 2); // frame picture
        s.put(0, 1); // top_field_first
        s.put(dtd ? 0 : 1, 1); // frame_pred_frame_dct: 0 = dct_type in each macroblock
        s.put(0, 1);
        s.put(qst, 1);
        s.put(ivf, 1);
        s.put(as, 1);
        s.put(0, 1);
        s.put(1, 1); // chroma_420_type
        s.put(dtd ? 0 : 1, 1); // progressive_frame
        s.put(0, 1);
    }
    s.start(0x01); // the slice: every macroblock, row after row
    s.put(qsc, 5);
    s.put(0, 1); // extra_bit_slice
    s.put(1,
          1); // macroblock_address_increment 1: IDEC data starts at the first macroblock's type (it reads an increment
    // only between macroblocks)
    // The picture ends with the .ipu format's end marker, 00 00 01 b0 on a byte boundary. The transfer goes on to the end of
    // its last block with whatever memory holds there; shifted into this stream that can look like a start code, for which
    // FFmpeg rejects the whole picture.
    size_t end = g_in.size();
    for (size_t k = (size_t)(g_idec.bit + 7) / 8; k + 4 <= g_in.size(); k++)
        if (!g_in[k] && !g_in[k + 1] && g_in[k + 2] == 1 && g_in[k + 3] == 0xb0) {
            end = k;
            break;
        }
    const u64 total = (u64)end * 8;
    for (u64 b = g_idec.bit; b < total;) { // the IDEC bits, shifted into place
        int n = (int)std::min<u64>(24, total - b);
        s.put(peekBits(b, n), n);
        b += n;
    }
    s.put(0, 32); // stuffing, so the decoder runs out of macroblocks, not bits
    s.start(0xb7); // sequence end
    s.put(0, 32);

    const size_t outBytes = (size_t)nMb * (rgb16 ? 512 : 1024);
    g_out.assign(outBytes, 0);
    g_outPos = 0;
    if (!codecs())
        return;
    AVCodecContext *dec = g_dec[mp1] ? g_dec[mp1] : g_dec[0];
    if (mp1 && !g_dec[1]) {
        static int n = 0;
        if (n++ < 3)
            rt_log("[ipu] MPEG-1 texture: decoded as MPEG-2 (no MPEG-1 decoder)\n");
    }
    avcodec_flush_buffers(dec);
    s.d.resize(s.d.size() + AV_INPUT_BUFFER_PADDING_SIZE, 0);
    g_pkt->data = s.d.data();
    g_pkt->size = (int)(s.d.size() - AV_INPUT_BUFFER_PADDING_SIZE);
    bool got = false;
    if (avcodec_send_packet(dec, g_pkt) >= 0) {
        got = avcodec_receive_frame(dec, g_frame) >= 0;
        if (!got) {
            avcodec_send_packet(dec, nullptr);
            got = avcodec_receive_frame(dec, g_frame) >= 0;
        }
    }
    if (!got || g_frame->width < (int)w || g_frame->height < (int)h) {
        static int n = 0;
        if (n++ < 10)
            rt_log("[ipu] IDEC of %u macroblocks: FFmpeg gave no picture\n", nMb);
        return;
    }
    // colour conversion (ITU-R BT.601, video range), as the IPU's CSC; RGB16 with the IPU's 4x4 dither
    static const int dither[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};
    for (u32 i = 0; i < nMb; i++) {
        const int x0 = (i % per) * 16, y0 = (i / per) * 16;
        u8 *o = g_out.data() + (size_t)i * (rgb16 ? 512 : 1024);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) {
                const int Y = g_frame->data[0][(y0 + y) * g_frame->linesize[0] + x0 + x];
                const int Cb = g_frame->data[1][((y0 + y) >> 1) * g_frame->linesize[1] + ((x0 + x) >> 1)] - 128;
                const int Cr = g_frame->data[2][((y0 + y) >> 1) * g_frame->linesize[2] + ((x0 + x) >> 1)] - 128;
                const float yy = 1.164f * (Y - 16);
                float r = yy + 1.596f * Cr, g = yy - 0.391f * Cb - 0.813f * Cr, b = yy + 2.018f * Cb;
                int R = std::clamp((int)lrintf(r), 0, 255), G = std::clamp((int)lrintf(g), 0, 255),
                    B = std::clamp((int)lrintf(b), 0, 255);
                if (rgb16) {
                    const int d = dte ? dither[y & 3][x & 3] : 0;
                    int r5 = std::clamp(R + d, 0, 255) >> 3, g5 = std::clamp(G + d, 0, 255) >> 3,
                        b5 = std::clamp(B + d, 0, 255) >> 3;
                    u16 px = 0; // all below TH0: transparent black
                    // the A bit only marks pixels between the thresholds (alpha 0x40); all others have 0, so that black is
                    // 0x0000, which TEXA.AEM makes transparent (ATV Offroad Fury 2's glass, fences, far terrain)
                    if (!((u32)R < g_th0 && (u32)G < g_th0 && (u32)B < g_th0))
                        px = (u16)(r5 | (g5 << 5) | (b5 << 10) |
                                   ((u32)R < g_th1 && (u32)G < g_th1 && (u32)B < g_th1 ? 0x8000 : 0));
                    memcpy(o + (y * 16 + x) * 2, &px, 2);
                } else {
                    u32 a = ((u32)R < g_th0 && (u32)G < g_th0 && (u32)B < g_th0)   ? 0
                            : ((u32)R < g_th1 && (u32)G < g_th1 && (u32)B < g_th1) ? 0x40
                                                                                   : 0x80;
                    u32 px = a ? (R | (G << 8) | (B << 16) | (a << 24)) : 0;
                    memcpy(o + (y * 16 + x) * 4, &px, 4);
                }
            }
    }
    static const bool all = getenv("ATV_IPULOG") != nullptr; // development: every decode, with what went in
    if (all) {
        u32 sum = 0, iq = 0;
        for (u8 x : g_in)
            sum = sum * 31 + x;
        for (u8 x : g_iq)
            iq = iq * 31 + x;
        rt_log("[ipu] v%d: %u mb, ctrl %08x cmd %08x, in %zu bytes from bit %llu (end %zu), sum %08x, first %08x %08x, "
               "iq %d %08x\n",
               g_vblankCount, nMb, g_ctrl, cmd, g_in.size(), (unsigned long long)g_idec.bit, end, sum, peekBits(0, 32),
               peekBits(32, 32), g_iqSet, iq);
    }
    static int n = 0;
    if (n++ < 5)
        rt_log("[ipu] IDEC: %u macroblocks (%s, %s, IDP %d DTD %d IVF %d QST %d AS %d qsc %d, TH %u/%u)\n", nMb,
               rgb16 ? "RGB16" : "RGB32", mp1 ? "MPEG-1" : "MPEG-2", idp, dtd, ivf, qst, as, qsc, g_th0, g_th1);
}

// one picture of an "ipum" texture outside the game's own decoding (g1convert.cpp): data starts at its one-byte header
bool ipu_picture(const u8 *data, size_t size, int w, int h, std::vector<u8> &rgba) {
    static const u8 standard[64] = {8,  16, 16, 19, 16, 19, 22, 22, 22, 22, 22, 22, 26, 24, 26, 27,
                                    27, 27, 26, 26, 26, 26, 27, 27, 27, 29, 29, 29, 34, 34, 34, 29,
                                    29, 29, 27, 27, 29, 29, 32, 32, 34, 34, 37, 38, 37, 35, 35, 34,
                                    35, 38, 38, 40, 40, 40, 48, 48, 46, 46, 56, 56, 58, 69, 69, 83};
    if (!size || w < 16 || h < 16)
        return false;
    auto in = g_in, out = g_out;
    auto idec = g_idec;
    const u32 ctrl = g_ctrl, th0 = g_th0, th1 = g_th1;
    const size_t outPos = g_outPos;
    const bool iqSet = g_iqSet;
    u8 iq[64];
    memcpy(iq, g_iq, 64);
    memcpy(g_iq, standard, 64);
    g_iqSet = true;
    g_in.assign(data, data + size);
    g_ctrl = (data[0] & 0xfbu) << 16;
    g_idec = {true, (data[0] >> 2 & 1u) << 24 | 0x14010000, 8};
    g_th0 = g_th1 = 0;
    const u32 across = w / 16, n = across * (h / 16);
    runIdec(n, false);
    rgba.assign((size_t)w * h * 4, 0);
    for (u32 i = 0; i < n && g_out.size() == (size_t)n * 1024; i++)
        for (int y = 0; y < 16; y++)
            memcpy(&rgba[((i / across * 16 + y) * (size_t)w + i % across * 16) * 4], &g_out[i * 1024 + y * 64], 64);
    for (size_t k = 3; k < rgba.size(); k += 4)
        rgba[k] = 255;
    g_in = in, g_out = out, g_idec = idec, g_ctrl = ctrl, g_th0 = th0, g_th1 = th1, g_outPos = outPos, g_iqSet = iqSet;
    memcpy(g_iq, iq, 64);
    return true;
}

// --------------------------------------------------------------- registers
void ipu_write(u32 a, u32 v) {
    switch (a & 0xffff) {
        case 0x2000: { // IPU_CMD
            const u32 code = v >> 28, fb = v & 0x3f;
            switch (code) {
                case 0: // BCLR: a texture decode starts
                    g_texture = true;
                    g_in.clear();
                    g_bit = v & 0x7f;
                    g_idec.pending = false;
                    break;
                case 1: // IDEC: decoded when the output is read
                    g_bit += fb;
                    g_idec = {true, v, g_bit};
                    break;
                case 4: // FDEC
                    g_bit += fb;
                    g_cmdResult = peekBits(g_bit, 32);
                    break;
                case 5: { // SETIQ
                    g_bit += fb;
                    u8 *m = (v & 0x08000000) ? g_niq : g_iq;
                    for (int k = 0; k < 64; k++)
                        m[k] = (u8)peekBits(g_bit + k * 8, 8);
                    g_bit += 512;
                    if (!(v & 0x08000000))
                        g_iqSet = true;
                    break;
                }
                case 6: // SETVQ
                    g_bit += fb + 256;
                    break;
                case 9: // SETTH
                    g_th0 = v & 0x1ff;
                    g_th1 = (v >> 16) & 0x1ff;
                    break;
                default: {
                    static int n = 0;
                    if (n++ < 10)
                        rt_log("[ipu] command %x (%08x) not supported\n", code, v);
                }
            }
            return;
        }
        case 0x2010: // IPU_CTRL
            if (v & 0x40000000) { // RST
                g_in.clear();
                g_bit = 0;
                g_idec.pending = false;
                g_out.clear();
                g_outPos = 0;
            }
            g_ctrl = v & 0x00ff0000;
            return;
        case 0x7010:
        case 0x7014:
        case 0x7018:
        case 0x701c: // IN_FIFO: a quadword, four words at a time
            g_fifoWords[(a >> 2) & 3] = v;
            if (++g_fifoN == 4) {
                g_fifoN = 0;
                const u8 *b = (const u8 *)g_fifoWords;
                g_in.insert(g_in.end(), b, b + 16);
            }
            return;
    }
}
u32 ipu_read(u32 a) {
    switch (a & 0xffff) {
        case 0x2000:
            return g_cmdResult; // IPU_CMD: never busy
        case 0x2010:
            return g_ctrl; // IPU_CTRL
        case 0x2020:
            return (u32)(g_bit & 0x7f) | (u32)(std::min<size_t>(8, g_in.size() / 16) << 8); // IPU_BP
        case 0x2030:
            return peekBits(g_bit, 32); // IPU_TOP
    }
    return 0;
}

// --------------------------------------------------------------- DMA
// toIPU data goes to the texture decoder while a texture is being decoded (BCLR ... fromIPU, PSXTextureMapManager::
// IPUDecompress), otherwise to the movie player (mpeg.cpp). madr / tadr come back as the DMAC leaves them: ATV's movie input
// buffer works out from MADR how many of its 2 KB blocks were taken.
void mpeg_es_append(const u8 *p, size_t n);
void ipu_movie_mode() { // mpeg.cpp: the movie player is feeding the IPU (sceIpuInit's BCLR has no texture behind it)
    g_texture = false;
}
void ipu_dma_to(u32 chcr, u32 &madr, u32 qwc, u32 &tadr) { // ch 4: into the input FIFO
    static std::vector<u8> tmp;
    struct Dbg {
        u32 c, m0, t0, q;
        u32 &m, &t;
        ~Dbg() {
            static int n = 0;
            if (n++ < 40 && getenv("ATV_IPUDEBUG"))
                rt_log("[ipu] toIPU chcr %08x madr %08x->%08x tadr %08x->%08x qwc %x texture %d\n", c, m0, m, t0, t, q,
                       g_texture);
        }
    } dbg{chcr, madr, tadr, qwc, madr, tadr};
    auto add = [](u32 addr, u32 n) {
        tmp.resize((size_t)n * 16);
        for (u32 k = 0; k < n * 16; k++)
            tmp[k] = rd8((addr & 0x7ffffff0u) + k);
        if (g_texture)
            g_in.insert(g_in.end(), tmp.begin(), tmp.end());
        else
            mpeg_es_append(tmp.data(), tmp.size());
    };
    if (((chcr >> 2) & 3) != 1) {
        add(madr, qwc);
        madr += qwc * 16;
        return;
    }
    if (qwc) {
        add(madr, qwc);
        madr += qwc * 16;
    }
    for (int guard = 0; guard < 4096; guard++) {
        u64 tag = rd64(tadr & 0x7ffffff0u);
        u32 n = tag & 0xffff, id = (tag >> 28) & 7, addr = (u32)(tag >> 32) & 0x7ffffff0u;
        switch (id) {
            case 0:
                add(addr, n);
                madr = addr + n * 16;
                tadr += 16;
                return; // refe
            case 1:
                add(tadr + 16, n);
                madr = tadr + 16 + n * 16;
                tadr = madr;
                break; // cnt
            case 2:
                add(tadr + 16, n);
                madr = tadr + 16 + n * 16;
                tadr = addr;
                break; // next
            case 3:
            case 4:
                add(addr, n);
                madr = addr + n * 16;
                tadr += 16;
                break; // ref, refs
            case 7:
                add(tadr + 16, n);
                madr = tadr + 16 + n * 16;
                return; // end
            default:
                rt_log("[ipu] toIPU tag id %u not handled\n", id);
                return;
        }
    }
}
void ipu_dma_from(u32 madr, u32 qwc) { // ch 3: decoded output

    if (g_idec.pending) {
        bool rgb16 = (g_idec.cmd >> 27) & 1;
        runIdec(qwc / (rgb16 ? 32 : 64), rgb16);
    }
    g_texture = false;
    for (u32 k = 0; k < qwc * 16; k++)
        wr8((madr & 0x7fffffffu) + k, g_outPos < g_out.size() ? g_out[g_outPos++] : 0);
}
