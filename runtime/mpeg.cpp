// Movies (intro, menu backgrounds): the sceMpeg calls that use the IPU, on top of FFmpeg's MPEG-2 decoder (LGPL DLLs).
// Adapted from the Roadkill port. The rest of libmpeg (sceMpegCreate, callbacks, the PSS demultiplexer) is game code and runs
// recompiled; ATV's player (PSXMediaControl) sends the video stream to the IPU by toIPU DMA (ipu.cpp hands it over here
// unless a texture decode is in progress) and asks for one 640x448 RGB32 picture a frame with sceMpegGetPicture.
// libmpeg state (sceMpeg+0x40): [0] end flag, +0x14 / +0x18 the no-data callback and its argument.
// ATV_NOMOVIE=1 skips every movie.
#include "rt.h"
#include "hle_names.h"
#include <algorithm>
#include <chrono>
#include <deque>
#include <vector>
extern "C" {
#include <libavcodec/avcodec.h>
}

#define HLE(name) void H_##name(R5900 *c)
#define A(n) arg(c, n)

static std::vector<u8> g_es; // video elementary stream sent to the "IPU", not parsed yet
static std::deque<AVFrame *> g_pics; // decoded pictures in display order
static AVCodecContext *g_dec;
static AVCodecParserContext *g_par;
static AVPacket *g_pkt;
static bool g_ended;
static u32 g_scan = ~0u;
static u32 g_count;

static void codecOpen() {
    if (g_dec)
        return;
    const AVCodec *cd = avcodec_find_decoder(AV_CODEC_ID_MPEG2VIDEO);
    g_dec = avcodec_alloc_context3(cd);
    g_dec->thread_count = 1;
    if (avcodec_open2(g_dec, cd, nullptr) < 0) {
        rt_log("[mpeg] decoder did not open\n");
        g_dec = nullptr;
    }
    g_pkt = av_packet_alloc();
}
void ipu_movie_mode();
static void mpegReset() {
    codecOpen();
    ipu_movie_mode();
    for (AVFrame *f : g_pics)
        av_frame_free(&f);
    g_pics.clear();
    g_es.clear();
    g_ended = false;
    g_scan = ~0u;
    g_count = 0;
    if (g_dec)
        avcodec_flush_buffers(g_dec);
    if (g_par)
        av_parser_close(g_par);
    g_par = av_parser_init(AV_CODEC_ID_MPEG2VIDEO);
}
static void receive() {
    for (;;) {
        AVFrame *f = av_frame_alloc();
        if (avcodec_receive_frame(g_dec, f) < 0) {
            av_frame_free(&f);
            return;
        }
        g_pics.push_back(f);
    }
}
static void feed(const u8 *p, int n) { // n = 0: end of input
    u8 *out;
    int outn;
    do {
        int used = av_parser_parse2(g_par, g_dec, &out, &outn, p, n, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
        if (outn) {
            g_pkt->data = out;
            g_pkt->size = outn;
            avcodec_send_packet(g_dec, g_pkt);
            receive();
        }
        p += used;
        n -= used;
    } while (n > 0);
}
static void pump() { // parse what has arrived, up to the sequence end code (00 00 01 b7)
    std::vector<u8> d;
    d.swap(g_es);
    size_t n = 0;
    bool end = false;
    while (n < d.size() && !end) {
        g_scan = (g_scan << 8) | d[n++];
        end = g_scan == 0x1b7;
    }
    d.resize(n + AV_INPUT_BUFFER_PADDING_SIZE);
    if (n)
        feed(d.data(), (int)n);
    if (end) {
        feed(d.data() + n, 0);
        avcodec_send_packet(g_dec, nullptr);
        receive();
        g_ended = true;
    }
}
void mpeg_es_append(const u8 *p, size_t n) { // from ipu.cpp (toIPU DMA)
    g_es.insert(g_es.end(), p, p + n);
}

// guest callback in the middle of an HLE call (not an interrupt)
static u32 callback(R5900 *c, u32 fn, u32 a0, u32 a1, u32 a2) {
    R5900 saved = *c;
    c->r[4].sd[0] = (s32)a0;
    c->r[5].sd[0] = (s32)a1;
    c->r[6].sd[0] = (s32)a2;
    c->r[31].d[0] = 0;
    rt_call_indirect(c, fn, 0);
    u32 r = c->r[2].w[0];
    *c = saved;
    return r;
}

// picture -> RGB32 in 16x16 macroblocks, column by column (as ATV's PSXMpegVideoOutputBuffer blits them), with the IPU's
// integer colour conversion
static void convert(const AVFrame *f, u32 dst, u32 maxMb) {
    static std::vector<u32> buf;
    u32 mbw = f->width / 16, mbh = f->height / 16, n = std::min(mbw * mbh, maxMb);
    buf.resize(n * 256);
    auto cl = [](int v) {
        return (u32)(v < 0 ? 0 : v > 255 ? 255 : v);
    };
    for (u32 m = 0; m < n; m++) {
        u32 mx = m / mbh * 16, my = m % mbh * 16;
        u32 *o = &buf[m * 256];
        for (u32 y = my; y < my + 16; y++)
            for (u32 x = mx; x < mx + 16; x++) {
                int Y = std::max(0, f->data[0][y * f->linesize[0] + x] - 16), l = (Y * 0x95) >> 6;
                int cb = f->data[1][y / 2 * f->linesize[1] + x / 2] - 128,
                    cr = f->data[2][y / 2 * f->linesize[2] + x / 2] - 128;
                int r = (cr * 0xcc) >> 6, g = -((cr * 0x68) >> 6) - ((cb * 0x32) >> 6), b = (cb * 0x102) >> 6;
                *o++ = cl((l + r + 1) >> 1) | cl((l + g + 1) >> 1) << 8 | cl((l + b + 1) >> 1) << 16 | 0x80000000u;
            }
    }
    dst &= 0x1ffffff;
    if (dst + n * 1024 <= RAM_SIZE)
        memcpy(g_ram + dst, buf.data(), n * 1024);
}

HLE(sceMpegInit) {
    mpegReset();
    ret(c, 0);
}
HLE(sceMpegReset) { // (mp): as libmpeg, plus the decoder
    u32 mp = A(0), sys = rd32(mp + 0x40);
    wr32(sys, 0);
    wr32(sys + 4, 0);
    wr32(sys + 8, 0);
    wr32(mp + 8, 0);
    wr32(sys + 0x80, ~0u);
    wr32(sys + 0xac, 0);
    mpegReset();
}
HLE(sceMpegAddBs) { // (mp, buf, size)
    for (u32 k = 0; k < A(2); k++)
        g_es.push_back(rd8(A(1) + k));
    ret(c, 0);
}
HLE(sceMpegIsEnd) { // (mp)
    static const bool skip = getenv("ATV_NOMOVIE") != nullptr;
    ret(c, skip ? 1 : rd32(rd32(A(0) + 0x40)));
}
HLE(sceMpegGetPicture) { // (mp, rgb32 out, macroblocks)
    u32 mp = A(0), dst = A(1), mbs = A(2), sys = rd32(mp + 0x40);
    ret(c, 0);
    if (!g_dec || !g_par)
        mpegReset();
    if (!g_dec || !g_par) {
        wr32(sys, 1);
        return;
    }
    int dry = 0;
    while (g_pics.empty() && !g_ended) {
        if (g_es.empty()) {
            u32 fn = rd32(sys + 0x14); // sceMpegCbNodata: the game sends more (or, at the end, filler)
            ipu_movie_mode();
            // a call may bring no whole block yet: ask again, as the IPU would keep waiting
            bool got = false;
            while (fn && dry < 64 && !got) {
                dry++;
                got = callback(c, fn, mp, 0, rd32(sys + 0x18)) && !g_es.empty();
            }
            if (!got) {
                // no more data (the game sends filler at the end): the pictures still in the decoder come out
                rt_log("[mpeg] stream ran dry after %u pictures; flushing\n", g_count);
                if (u32 cd = rd32(sys + 0x18)) { // PSXMediaControl, for the log
                    u32 mc = rd32(cd + 4), vd = rd32(mc + 0x48);
                    rt_log("[mpeg]   player: stopped %d aborted %d to read %d to demux %d ended %d state %d input %d\n",
                           rd32(mc + 0x7c), rd32(mc + 0x80), rd32(mc + 0xbc), rd32(mc + 0xc0), rd32(mc + 0xd0),
                           rd32(vd + 0x10), rd32(rd32(vd + 8) + 0x38));
                }
                g_es.clear();
                u8 pad[AV_INPUT_BUFFER_PADDING_SIZE] = {};
                feed(pad, 0);
                avcodec_send_packet(g_dec, nullptr);
                receive();
                g_ended = true;
                break;
            }
        }
        pump();
    }
    static int dbgN = 0;
    if (getenv("ATV_MPEGDEBUG") && dbgN++ < 60)
        rt_log("[mpeg] GetPicture: %d callbacks, %zu pictures ready, %zu bytes left, ended %d\n", dry, g_pics.size(),
               g_es.size(), g_ended);
    if (!g_pics.empty()) {
        AVFrame *f = g_pics.front();
        g_pics.pop_front();
        if (g_count == 0)
            rt_log("[mpeg] first picture: %dx%d\n", f->width, f->height);
        wr32(mp, f->width);
        wr32(mp + 4, f->height);
        wr32(mp + 8, g_count++);
        convert(f, dst, mbs);
        av_frame_free(&f);
    }
    // The player starts timer 1 (HBLANKs) before this call and reads ahead until it shows 425 (27 of a frame's 33 ms). A
    // picture costs the IPU about half of that and us 1 ms: the wait then ends so late that frames were missed, and the
    // movie's sound, which lies behind the picture data in the file, came too late.
    void timer_advance(int n, u32 ticks);
    timer_advance(1, 200);
    if (g_ended && g_pics.empty()) {
        wr32(sys, 1);
        rt_log("[mpeg] sequence end after %u pictures\n", g_count);
    }
}

// libmpeg's error callback in ATV's player: logged, then as the game does (it aborts the movie on one message only)
HLE(MpegError__19PSXMpegVideoDecoderFP7sceMpegP18sceMpegCbDataErrorPv) { // (mp, cbdata, PSXMediaControl*)
    std::string msg = guest_str(rd32(A(1) + 4), 200);
    static int n = 0;
    if (n++ < 20)
        rt_log("[mpeg] libmpeg error: %s\n", msg.c_str());
    if (msg == "Invalid macroblock_type code: 0") { // the string at 0x2ec470
        c->r[4].sd[0] = (s32)A(2);
        rt_call_indirect(c, 0x1e2a20, c->pc); // AbortMovie
    }
    ret(c, 1);
}