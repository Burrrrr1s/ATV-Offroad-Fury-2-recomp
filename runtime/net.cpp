// LAN and Online play: the port's own connection under the game's i.LINK play.
// The game's i.LINK mode is a bus: every PlayStation 2 broadcasts datagrams of up to 250 bytes (an 8-byte header {length,
// nodes} and the game's packet) to port 0x1234 through Sony's ILSOCK library, and a thread of the game reads what arrives
// into a ring of 16 packets (0x4abae0), or hands each one to a function while a race runs (0x4acaf8). The lobby, the choice of
// riders and the race itself are the game's own and work on those datagrams alone.
// No PlayStation 2 network is used here: the ILSOCK calls are replaced, and the datagrams travel over UDP between the PCs of
// a session. One PC hosts (it has the port open) and passes on what each of the others sends, so the others only need to
// reach the host: that is enough for a home network, and for the internet with one forwarded port.
//   LAN: Host / Online: Host   the same thing: UDP port 28372 (ATV_NETPORT) is opened
//   LAN: Join                  asks the home network who hosts (a broadcast each second) and joins the first that answers
//   Online: Join               joins the address the player typed (window.cpp), "name-or-number[:port]"
// The connection has a thread of its own (netThread): it receives, passes on and says "still here" also while the game is
// busy loading a track. The runtime runs the game on one thread, so the work of the game's reading thread is done on that
// one (pump), whenever the game asks the bus's state or reads the ring.
// Test runs: ATV_NETROLE=host | join:<address> | join: (menus.cpp), ATV_NETLOG=1 (a line per kind of datagram),
// ATV_NETLAG=<ms> and ATV_NETLOSS=<percent> (what arrives is held back, or dropped, as on a far or bad line).
#include "rt.h"
#include "hle_names.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <deque>
#include <initializer_list>
#include <string>
#include <vector>

#define HLE(name) void H_##name(R5900 *c)
#define WRAP(name) void W_##name(R5900 *c)
u32 gcall(R5900 *c, u32 fn, std::initializer_list<u32> a); // game2.cpp
void window_note(const char *text); // window.cpp
extern int g_vblankCount;

enum {
    NET_PORT = 28372,
    PACKET_MAX = 0x102,
    RING = 16,
    OTHERS = 3
}; // four players: the game's list has three more places
enum {
    RING_AT = 0x4abae0,
    RING_WRITE = 0x4acae0,
    RING_COUNT = 0x4acaf0,
    RING_HANDLER = 0x4acaf8,
    BUS_STATE = 0x4a1c40
};
// DATA: a datagram of the game. HELLO: "I am in your session" (each second; the host takes the sender in). WELCOME: the
// host's answer. BYE: leaving. SEEK: "who hosts?", sent to every network of the PC, so one PC may ask from several addresses:
// it is answered and nothing more.
enum : u8 { MSG_DATA = 1, MSG_HELLO, MSG_BYE, MSG_WELCOME, MSG_SEEK };
static const char MAGIC[4] = {'A', 'T', '2', 'N'};

struct Peer {
    sockaddr_in at;
    u64 seen;
};
struct Arrived {
    u64 due; // not before (ATV_NETLAG)
    std::vector<u8> data;
};
static std::mutex g_mx; // all of the below, between the game's thread and the connection's
static std::thread *g_thread; // not an object of its own: the program may end with a session open
static std::atomic<bool> g_run{false};
static SOCKET g_sock = INVALID_SOCKET;
static bool g_host;
static bool g_search, g_hostKnown; // joined: looking on the home network; the host has been found
static sockaddr_in g_hostAt; // joined: where the host is
static u64 g_hostSeen, g_helloAt;
static std::vector<sockaddr_in> g_askAt; // LAN: Join: where the question "who hosts?" goes
static std::vector<Peer> g_peers; // hosting: who has joined
static std::deque<Arrived> g_in; // datagrams for the game, oldest first
static std::string g_role; // "host" or "join:<address>", as the menus say
static u8 g_eui[8];
static u32 g_nIn, g_nOut, g_most;
static int g_lag, g_loss;

static u64 nowMs() {
    using namespace std::chrono;
    return (u64)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
// ATV_NETLOG: a line for each datagram whose kind differs from the one before it in that direction
static void trace(const char *dir, const u8 *p, int n) {
    static const bool on = getenv("ATV_NETLOG") != nullptr;
    static int last[2] = {-1, -1}, same[2];
    if (!on || n < 16)
        return;
    const int k = dir[0] == 'i', kind = (n << 8) | p[12];
    if (kind == last[k]) {
        same[k]++;
        return;
    }
    rt_log("[net] v%d %s %d bytes, kind %02x flags %02x %02x from %02x%02x%02x%02x (after %d alike)\n", g_vblankCount,
           dir, n - 8, p[12], p[13], p[14], p[16], p[17], p[18], p[19], same[k]);
    last[k] = kind, same[k] = 0;
}
int net_port() {
    const char *e = getenv("ATV_NETPORT");
    const int port = e ? atoi(e) : 0;
    return port > 0 && port < 65536 ? port : NET_PORT;
}
static bool same(const sockaddr_in &a, const sockaddr_in &b) {
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}
static std::string name(const sockaddr_in &a) {
    char b[32] = "?";
    inet_ntop(AF_INET, (void *)&a.sin_addr, b, sizeof b);
    return b;
}
static void sendTo(const sockaddr_in &to, u8 kind, const u8 *data, int n) {
    u8 b[5 + PACKET_MAX];
    memcpy(b, MAGIC, 4);
    b[4] = kind;
    if (n > 0)
        memcpy(b + 5, data, n);
    sendto(g_sock, (const char *)b, 5 + n, 0, (const sockaddr *)&to, sizeof to);
}
static void netClose() {
    if (g_sock == INVALID_SOCKET)
        return;
    g_run = false;
    if (g_thread) {
        g_thread->join();
        delete g_thread;
        g_thread = nullptr;
    }
    if (g_host)
        for (const Peer &p : g_peers)
            sendTo(p.at, MSG_BYE, nullptr, 0);
    else if (g_hostKnown)
        sendTo(g_hostAt, MSG_BYE, nullptr, 0);
    closesocket(g_sock);
    g_sock = INVALID_SOCKET;
    g_peers.clear();
    g_in.clear();
    rt_log("[net] closed: %u datagrams in, %u out, at most %u waiting\n", g_nIn, g_nOut, g_most);
}
// every network this PC is on, as the address that reaches all of it
static void askEverywhere(int port) {
    g_askAt.clear();
    auto add = [&](u32 netOrder) {
        sockaddr_in a = {};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = netOrder;
        a.sin_port = htons((u16)port);
        for (const sockaddr_in &b : g_askAt)
            if (same(a, b))
                return;
        g_askAt.push_back(a);
    };
    add(htonl(INADDR_BROADCAST));
    add(htonl(INADDR_LOOPBACK)); // a host on this PC
    ULONG size = 32768;
    std::vector<u8> buf(size);
    IP_ADAPTER_ADDRESSES *list = (IP_ADAPTER_ADDRESSES *)buf.data();
    if (GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                             nullptr, list, &size) != NO_ERROR)
        return;
    for (const IP_ADAPTER_ADDRESSES *a = list; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
            continue;
        for (const IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u; u = u->Next) {
            const int bits = u->OnLinkPrefixLength;
            if (u->Address.lpSockaddr->sa_family != AF_INET || bits < 8 || bits > 30)
                continue;
            const u32 ip = ntohl(((const sockaddr_in *)u->Address.lpSockaddr)->sin_addr.s_addr);
            add(htonl(ip | (0xffffffffu >> bits)));
        }
    }
}
static bool netOpenSocket() {
    static bool started = false;
    if (!started) {
        WSADATA w;
        if (WSAStartup(MAKEWORD(2, 2), &w)) {
            rt_log("[net] Windows sockets did not start\n");
            return false;
        }
        started = true;
        // this PC's number on the bus; the game keeps -1 in a free place of its list of players and takes any negative half
        // for one
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        u64 id = ((u64)t.QuadPart ^ ((u64)GetCurrentProcessId() << 40) ^ nowMs()) * 0x9e3779b97f4a7c15ull;
        id ^= id >> 29;
        memcpy(g_eui, &id, 8);
        g_eui[0] |= 1;
        g_eui[3] &= 0x7f;
        g_eui[7] &= 0x7f;
        if (const char *e = getenv("ATV_NETLAG"))
            g_lag = atoi(e);
        if (const char *e = getenv("ATV_NETLOSS"))
            g_loss = atoi(e);
    }
    std::string role = g_role;
    if (role.empty())
        if (const char *e = getenv("ATV_NETROLE"))
            role = e;
    int port = net_port();
    g_host = role.compare(0, 5, "join:") != 0;
    g_search = g_hostKnown = false;
    g_helloAt = g_nIn = g_nOut = g_most = 0;
    g_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_sock == INVALID_SOCKET) {
        rt_log("[net] no socket (%d)\n", WSAGetLastError());
        return false;
    }
    u_long on = 1;
    ioctlsocket(g_sock, FIONBIO, &on);
    BOOL yes = TRUE;
    setsockopt(g_sock, SOL_SOCKET, SO_BROADCAST, (const char *)&yes, sizeof yes);
    DWORD got = 0, no = 0; // Windows: a "port unreachable" answer to one datagram must not fail the next receive
    WSAIoctl(g_sock, _WSAIOW(IOC_VENDOR, 12) /* SIO_UDP_CONNRESET */, &no, sizeof no, nullptr, 0, &got, nullptr,
             nullptr);
    sockaddr_in me = {};
    me.sin_family = AF_INET;
    me.sin_addr.s_addr = htonl(INADDR_ANY);
    me.sin_port = htons(g_host ? (u16)port : 0);
    if (bind(g_sock, (const sockaddr *)&me, sizeof me)) {
        rt_log("[net] port %d is not free (%d)\n", g_host ? port : 0, WSAGetLastError());
        closesocket(g_sock);
        g_sock = INVALID_SOCKET;
        if (g_host)
            window_note(("Nobody can join: UDP port " + std::to_string(port) +
                         " is in use on this PC.\n\nIs another copy of the game hosting?")
                            .c_str());
        return false;
    }
    if (g_host) {
        rt_log("[net] hosting on UDP port %d\n", port);
        return true;
    }
    std::string where = role.substr(5);
    if (where.empty()) {
        g_search = true;
        askEverywhere(port);
        rt_log("[net] looking for a host on the home network (%d ways), UDP port %d\n", (int)g_askAt.size(), port);
        return true;
    }
    const size_t colon = where.rfind(':');
    if (colon != std::string::npos) {
        const int p = atoi(where.c_str() + colon + 1);
        if (p > 0 && p < 65536)
            port = p;
        where.resize(colon);
    }
    addrinfo hint = {}, *found = nullptr;
    hint.ai_family = AF_INET;
    hint.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(where.c_str(), nullptr, &hint, &found) || !found) {
        rt_log("[net] no such address: %s\n", where.c_str());
        closesocket(g_sock);
        g_sock = INVALID_SOCKET;
        window_note(("No such address: " + where + "\n\nThe host was not found by that name or number.").c_str());
        return false;
    }
    g_hostAt = *(const sockaddr_in *)found->ai_addr;
    g_hostAt.sin_port = htons((u16)port);
    freeaddrinfo(found);
    g_hostKnown = true;
    g_hostSeen = nowMs();
    rt_log("[net] joining %s, UDP port %d\n", name(g_hostAt).c_str(), port);
    return true;
}
// what has arrived -> g_in; the host passes the game's datagrams on to everyone else. A PC is taken for gone after 30
// seconds of silence, the time the game itself waits.
enum { SILENCE = 30000, WAITING = 256 };
static void netPoll() {
    if (g_sock == INVALID_SOCKET)
        return;
    const u64 now = nowMs();
    if (!g_host && now - g_helloAt >= 1000) { // so the host knows of this PC, and keeps knowing
        g_helloAt = now;
        if (g_search && g_hostKnown && now - g_hostSeen > SILENCE) {
            g_hostKnown = false;
            rt_log("[net] the host is not heard any more: looking again\n");
        }
        if (g_hostKnown)
            sendTo(g_hostAt, MSG_HELLO, nullptr, 0);
        else
            for (const sockaddr_in &a : g_askAt)
                sendTo(a, MSG_SEEK, nullptr, 0);
    }
    for (;;) {
        u8 b[5 + PACKET_MAX + 16];
        sockaddr_in from = {};
        int fromLen = sizeof from;
        const int n = recvfrom(g_sock, (char *)b, sizeof b, 0, (sockaddr *)&from, &fromLen);
        if (n < 0)
            break;
        if (n < 5 || n > 5 + PACKET_MAX || memcmp(b, MAGIC, 4))
            continue;
        const u8 kind = b[4];
        if (g_host) {
            size_t k = 0;
            while (k < g_peers.size() && !same(g_peers[k].at, from))
                k++;
            if (k == g_peers.size()) { // someone new: by a hello, while there is a place
                if (kind == MSG_SEEK && g_peers.size() < OTHERS)
                    sendTo(from, MSG_WELCOME, nullptr, 0);
                if (kind != MSG_HELLO || g_peers.size() >= OTHERS)
                    continue;
                g_peers.push_back({from, now});
                rt_log("[net] %s has joined: %d joined\n", name(from).c_str(), (int)g_peers.size());
            }
            if (kind == MSG_BYE) {
                g_peers.erase(g_peers.begin() + k);
                rt_log("[net] a PC has left: %d joined\n", (int)g_peers.size());
                continue;
            }
            g_peers[k].seen = now;
            if (kind == MSG_HELLO)
                sendTo(from, MSG_WELCOME, nullptr, 0);
            if (kind == MSG_DATA)
                for (const Peer &p : g_peers)
                    if (!same(p.at, from))
                        sendTo(p.at, MSG_DATA, b + 5, n - 5);
        } else {
            if (!g_hostKnown && g_search && kind == MSG_WELCOME) {
                g_hostAt = from;
                g_hostKnown = true;
                sendTo(g_hostAt, MSG_HELLO, nullptr, 0);
                rt_log("[net] found a host: %s\n", name(from).c_str());
            }
            if (!g_hostKnown || !same(from, g_hostAt))
                continue;
            g_hostSeen = now;
            if (kind == MSG_BYE && g_search) { // the host has closed its session: the next one may be another PC
                g_hostKnown = false;
                rt_log("[net] the host has left: looking again\n");
                continue;
            }
        }
        if (kind != MSG_DATA || n <= 5 + 8 || (g_loss && rand() % 100 < g_loss))
            continue;
        if (g_in.size() >= WAITING) // the game is not reading (loading): the newest are worth the most
            g_in.pop_front();
        g_in.push_back({now + g_lag, std::vector<u8>(b + 5, b + n)});
        g_most = std::max<u32>(g_most, (u32)g_in.size());
    }
    if (g_host)
        for (size_t k = g_peers.size(); k-- > 0;)
            if (now - g_peers[k].seen > SILENCE) { // gone without a word
                g_peers.erase(g_peers.begin() + k);
                rt_log("[net] a PC is not heard any more: %d joined\n", (int)g_peers.size());
            }
}
static void netThread() {
    while (g_run) {
        fd_set r;
        FD_ZERO(&r);
        FD_SET(g_sock, &r);
        timeval wait = {0, 5000};
        select(0, &r, nullptr, nullptr, &wait);
        std::lock_guard<std::mutex> lock(g_mx);
        netPoll();
    }
}
static bool netOpen() {
    netClose();
    if (!netOpenSocket())
        return false;
    g_run = true;
    g_thread = new std::thread(netThread);
    return true;
}
static u32 nodes() { // PCs on the bus, this one included
    return g_host ? (u32)g_peers.size() + 1 : 2;
}
// The game's reading thread (0x304840): each datagram goes into the ring's slot; while a race runs the game's handler
// takes it from there at once, otherwise it is counted and the slot moves on, up to 16 waiting.
static void pump(R5900 *c) {
    if (g_sock == INVALID_SOCKET)
        return;
    const u64 now = nowMs();
    for (;;) {
        const u32 handler = rd32(RING_HANDLER), count = rd32(RING_COUNT), slot = rd32(RING_WRITE) & (RING - 1);
        std::vector<u8> p;
        {
            std::lock_guard<std::mutex> lock(g_mx);
            wr32(BUS_STATE, nodes());
            if (g_in.empty() || g_in.front().due > now || (!handler && count >= RING))
                break;
            p = std::move(g_in.front().data);
            g_in.pop_front();
        }
        u32 bytes;
        memcpy(&bytes, p.data(), 4);
        if (bytes >= 0xfb || p.size() != bytes + 8) // not as ILSOCK sends it
            continue;
        g_nIn++;
        trace("in", p.data(), (int)p.size());
        memcpy(g_ram + RING_AT + slot * 0x100, p.data(), p.size());
        if (handler)
            gcall(c, handler, {});
        else {
            wr32(RING_COUNT, count + 1);
            wr32(RING_WRITE, (slot + 1) & (RING - 1));
        }
    }
}

// The game starts ILSOCK once, the first time network play is chosen, and never stops it (on a PlayStation 2 a reset was
// needed after i.LINK play). So the session opens when a row of the Multiplayer page is chosen, anew each time, and closes
// when that page is back on the screen.
static bool g_started; // IlInit has been called
void net_set_role(const std::string &role) { // menus.cpp: a row was chosen
    g_role = role;
    if (g_started)
        netOpen();
}
void net_leave() { // menus.cpp: the Multiplayer page is shown
    netClose();
}

// ------------------------------------------------------------------ Sony's ILSOCK library, as the game calls it
HLE(IlInit) { // (3, 0x102) -> 0
    g_started = true;
    netOpen();
    wr32(0x4a1bf8, 1); // the library's "started"
    ret(c, 0);
}
HLE(IlExit) {
    g_started = false;
    netClose();
    wr32(0x4a1bf8, 0);
}
HLE(IlBusStatus) { // asks the bus's state, which IlNodes (0x1cc220) reads from BUS_STATE
    pump(c);
    ret(c, 0);
}
static u32 g_socks;
HLE(IlOpen) { // (family 0x3c, datagram, 0) -> socket
    ret(c, ++g_socks);
}
HLE(IlClose) {
    ret(c, 0);
}
HLE(IlBind) { // (socket, address {16, 0x3c, port, node}, 16): one receives on port 0x1234
    ret(c, 0);
}
HLE(IlConnect) { // (socket, address, 16): one sends to everybody's port 0x1234
    ret(c, 0);
}
static void ilSend(R5900 *c) { // (socket, data, bytes) -> bytes + 8
    const u32 data = arg(c, 1), n = arg(c, 2);
    if (n >= 0xfb || data >= RAM_SIZE - 0x100) {
        ret(c, -0x7d7);
        return;
    }
    if (g_sock != INVALID_SOCKET) {
        std::lock_guard<std::mutex> lock(g_mx);
        u8 b[8 + 0xfb];
        const u32 head[2] = {n, nodes()};
        memcpy(b, head, 8);
        memcpy(b + 8, g_ram + data, n);
        trace("out", b, 8 + n);
        g_nOut++;
        if (g_host)
            for (const Peer &p : g_peers)
                sendTo(p.at, MSG_DATA, b, 8 + n);
        else if (g_hostKnown)
            sendTo(g_hostAt, MSG_DATA, b, 8 + n);
    }
    ret(c, n + 8);
}
HLE(IlSend) {
    ilSend(c);
}
HLE(IlSendAsync) {
    ilSend(c);
}
HLE(IlRecv) { // only the reading thread calls it, and that thread's work is in pump
    ret(c, 0);
}
HLE(IlEui) { // (8 bytes out): this PC's number on the bus
    const u32 out = arg(c, 0);
    for (int k = 0; k < 8; k++)
        wr8(out + k, g_eui[k]);
    ret(c, 0);
}
WRAP(NetRingRead) { // (out, 1) -> 1 with the next waiting datagram, 0: none
    pump(c);
    O_NetRingRead(c);
}
