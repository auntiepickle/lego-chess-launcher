/* lanplay: a small dplayx.dll for LEGO Chess (1998), so that two computers on
 * the same home network can play each other, on Linux (Wine) and on Windows.
 *
 * The game talks to Microsoft DirectPlay, which current Windows no longer has
 * switched on and which crashes in Wine. This file implements only the calls
 * the game makes, on one UDP port, and only for the local network:
 *   - games are found by themselves; nobody types an address
 *   - packets are sent with TTL 1, so no router passes them on
 *   - packets from addresses that are not local ones are ignored
 *   - messages are checked for size and form before the game gets them
 *
 * Finding games: a question/answer in the form of an mDNS packet to
 * 224.0.0.251:5353 (which common firewalls let through) and a broadcast.
 * Playing: numbered messages, repeated until confirmed.
 */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <objbase.h>
#include <mmsystem.h>
#include <vfw.h>
#include <stdio.h>
#include <stdarg.h>

#define PORT        26198
#define PORT_TRIES  8
#define MDNS_PORT   5353
#define MDNS_ADDR   0xE00000FBu            /* 224.0.0.251 */
#define MAXGAME     0x81                   /* longest message the game sends */
#define NAMELEN     32
#define PEER_LOST   12000
#define SESSION_OLD 5000

#define DPERR(n)               ((HRESULT)0x88770000 + (n))
#define DPERR_BUFFERTOOSMALL   DPERR(30)
#define DPERR_NOMESSAGES       DPERR(190)
#define DPERR_NOSESSIONS       DPERR(220)
#define DPERR_NOCONNECTION     DPERR(170)
#define DPERR_INVALIDPLAYER    DPERR(150)
#define DPERR_CANTCREATEPLAYER DPERR(60)
#define DPERR_SENDTOOBIG       DPERR(230)

typedef struct { DWORD size, flags; char *shortname, *longname; } DPNAME;
typedef struct {
    DWORD size, flags; GUID instance, application;
    DWORD maxplayers, players; char *name, *password; DWORD reserved[2], user[4];
} DPSESSION;
typedef BOOL (CALLBACK *ENUMDP)(GUID *, char *, DWORD, DWORD, void *);
typedef BOOL (CALLBACK *ENUMSESS)(const DPSESSION *, DWORD *, DWORD, void *);
typedef BOOL (CALLBACK *ENUMPLAYER)(DWORD, DWORD, const DPNAME *, DWORD, void *);
typedef BOOL (CALLBACK *ENUMTYPE)(const GUID *, void *, DWORD);

static const GUID CLSID_DP    = {0xD1EB6D20,0x8923,0x11d0,{0x9D,0x97,0,0xA0,0xC9,0x0A,0x43,0xCB}};
static const GUID IID_DP3A    = {0x133EFE41,0x32DC,0x11D0,{0x9C,0xFB,0,0xA0,0xC9,0x0A,0x43,0xCB}};
static const GUID IID_LOBBY2A = {0x1BB4AF80,0xA303,0x11d0,{0x9C,0x4F,0,0xA0,0xC9,0x05,0x42,0x5E}};
static const GUID SP_TCPIP    = {0x36E95EE0,0x8577,0x11cf,{0x96,0x0C,0,0x80,0xC7,0x53,0x4E,0x82}};
static const GUID SP_IPX      = {0x685BC400,0x9D2C,0x11cf,{0xA9,0xCD,0,0xAA,0,0x68,0x86,0xE3}};
static const GUID SP_MODEM    = {0x44EAA760,0xCB68,0x11cf,{0x9C,0x4E,0,0xA0,0xC9,0x05,0x42,0x5E}};
static const GUID AT_INET     = {0xC4A54DA0,0xE0AF,0x11cf,{0x9C,0x4E,0,0xA0,0xC9,0x05,0x42,0x5E}};
static const GUID AT_PHONE    = {0x78EC89A0,0xE0AF,0x11cf,{0x9C,0x4E,0,0xA0,0xC9,0x05,0x42,0x5E}};

static void lg(const char *fmt, ...)
{
    static char path[MAX_PATH]; static int known; FILE *f; va_list a;
    if (!known) { known = 1; GetEnvironmentVariableA("LEGOCHESS_LANLOG", path, sizeof path); }
    if (!path[0] || !(f = fopen(path, "a"))) return;
    fprintf(f, "%lu ", (unsigned long)GetTickCount());
    va_start(a, fmt); vfprintf(f, fmt, a); va_end(a); fputc('\n', f); fclose(f);
}

/* ---- state, all under `lock` except the thread handle ------------------- */
typedef struct { GUID id; char name[NAMELEN]; struct sockaddr_in at; DWORD seen; int open; } SESSION;
typedef struct { DWORD id; char name[NAMELEN]; } PLAYER;
typedef struct { WORD len; BYTE d[MAXGAME + 5]; } MSG_;
#define QLEN 512
enum { IDLE, HOST, JOINING, CLIENT };

static CRITICAL_SECTION lock;
static HANDLE thread; static volatile LONG quit;
static SOCKET us = INVALID_SOCKET, ms = INVALID_SOCKET;
static GUID me;                       /* this copy of the game */
static int role, searching, refused;
static char sessname[NAMELEN]; static GUID sessid; static DWORD maxplayers = 2;
static SESSION sess[16]; static int nsess;
static PLAYER mine, theirs;
static int haspeer, peerleft, metpeer; static struct sockaddr_in peer; static GUID peerid; static DWORD peerseen;
static MSG_ out[QLEN], in[QLEN];
static DWORD outfirst, outnext, innext, inread;    /* counters; slot = n % QLEN */
static DWORD sent_at, ann_at, ask_at, alive_at, join_at;

static int local(const struct sockaddr_in *a)
{
    DWORD h = ntohl(a->sin_addr.s_addr);
    return (h >> 24) == 10 || (h >> 24) == 127 || (h >> 20) == 0xAC1 || (h >> 16) == 0xC0A8 || (h >> 16) == 0xA9FE;
}

static int due(DWORD *t, DWORD every)
{ DWORD n = GetTickCount(); if (*t && n - *t < every) return 0; *t = n ? n : 1; return 1; }

/* names come from another computer: printable, short, always ended */
static void cleanname(char *d, const BYTE *s, int n)
{
    int i, k = 0;
    for (i = 0; i < n && k < NAMELEN - 1 && s[i]; i++) if (s[i] >= 32 && s[i] != 127) d[k++] = (char)s[i];
    d[k] = 0;
}

/* packet: "LCL1", type, sender's GUID, body */
static int head(BYTE *p, char type) { memcpy(p, "LCL1", 4); p[4] = (BYTE)type; memcpy(p + 5, &me, 16); return 21; }
static void tx(const struct sockaddr_in *to, const BYTE *p, int n)
{ if (us != INVALID_SOCKET) sendto(us, (const char *)p, n, 0, (const struct sockaddr *)to, sizeof *to); }
static void tx1(const struct sockaddr_in *to, char type) { BYTE p[32]; tx(to, p, head(p, type)); }

static int announcement(BYTE *p)
{ int n = head(p, 'A'); p[n++] = (BYTE)!haspeer; memcpy(p + n, sessname, NAMELEN); return n + NAMELEN; }

static const BYTE dnsname[] = "\x0a_legochess\x04_udp\x05local";   /* the final 0 ends the name */

/* to everyone on every local network this computer is on */
static void everyone(const BYTE *p, int n)
{
    BYTE m[512]; int k = 0, i; struct sockaddr_in to; ULONG size = 0; MIB_IPADDRTABLE *t;
    memset(m, 0, 12); m[2] = 0x84; m[7] = 1; k = 12;                 /* mDNS answer with one TXT record */
    memcpy(m + k, dnsname, sizeof dnsname); k += sizeof dnsname;
    m[k++] = 0; m[k++] = 16; m[k++] = 0; m[k++] = 1;
    m[k++] = 0; m[k++] = 0; m[k++] = 0; m[k++] = 5;
    m[k++] = 0; m[k++] = (BYTE)(n + 1); m[k++] = (BYTE)n; memcpy(m + k, p, n); k += n;

    GetIpAddrTable(NULL, &size, FALSE);
    if (!size || !(t = malloc(size + 256))) return;
    size += 256;
    if (!GetIpAddrTable(t, &size, FALSE)) for (i = 0; i < (int)t->dwNumEntries; i++) {
        struct sockaddr_in a = {0}; struct in_addr ifa; struct ip_mreq mr;
        a.sin_addr.s_addr = t->table[i].dwAddr;
        if (!local(&a) || (ntohl(a.sin_addr.s_addr) >> 24) == 127) continue;
        ifa = a.sin_addr;
        if (ms != INVALID_SOCKET) {      /* fails when already joined, which is fine */
            mr.imr_multiaddr.s_addr = htonl(MDNS_ADDR); mr.imr_interface = ifa;
            setsockopt(ms, IPPROTO_IP, IP_ADD_MEMBERSHIP, (char *)&mr, sizeof mr);
        }
        setsockopt(us, IPPROTO_IP, IP_MULTICAST_IF, (char *)&ifa, sizeof ifa);
        memset(&to, 0, sizeof to); to.sin_family = AF_INET;
        to.sin_addr.s_addr = htonl(MDNS_ADDR); to.sin_port = htons(MDNS_PORT);
        tx(&to, m, k);
        to.sin_addr.s_addr = ifa.s_addr | ~t->table[i].dwMask;
        for (int j = 0; j < 2; j++) { to.sin_port = htons((WORD)(PORT + j)); tx(&to, p, n); }
    }
    free(t);
}

static void push(const BYTE *d, int n)      /* a message for the other computer */
{
    MSG_ *m;
    if (!haspeer || outnext - outfirst >= QLEN) return;
    m = &out[outnext++ % QLEN]; memcpy(m->d, d, n); m->len = (WORD)n; sent_at = 0;
}
static void push_player(void)
{ BYTE b[5 + NAMELEN]; b[0] = 'P'; memcpy(b + 1, &mine.id, 4); memcpy(b + 5, mine.name, NAMELEN); if (mine.id) push(b, sizeof b); }

static void flush_out(void)
{
    DWORD i; BYTE p[256]; int n;
    for (i = outfirst; i != outnext && i - outfirst < 32; i++) {
        MSG_ *m = &out[i % QLEN];
        n = head(p, 'D'); memcpy(p + n, &innext, 4); memcpy(p + n + 4, &i, 4); n += 8;
        memcpy(p + n, m->d, m->len); tx(&peer, p, n + m->len);
    }
}
static void ack(void) { BYTE p[32]; int n = head(p, 'K'); memcpy(p + n, &innext, 4); tx(&peer, p, n + 4); }

static void newpeer(const struct sockaddr_in *from, const GUID *id)
{
    peer = *from; peerid = *id; haspeer = 1; peerleft = 0; peerseen = GetTickCount();
    outfirst = outnext = innext = inread = 0; memset(&theirs, 0, sizeof theirs);
}

static void acked(DWORD n) { if (n - outfirst <= outnext - outfirst) outfirst = n; }

static void skip_empty(void) { while (inread != innext && !in[inread % QLEN].len) inread++; }

static void gotmessage(const BYTE *d, int n)
{
    MSG_ *m;
    if (innext - inread >= QLEN) return;              /* full: not confirmed, comes again */
    if (d[0] == 'P' && n == 5 + NAMELEN) {
        memcpy(&theirs.id, d + 1, 4); cleanname(theirs.name, d + 5, NAMELEN);
        if (!theirs.name[0]) strcpy(theirs.name, "Player");
        metpeer = 1; lg("other player: %s", theirs.name); in[innext++ % QLEN].len = 0; return;
    }
    if (d[0] == 'R') { peerleft = 1; in[innext++ % QLEN].len = 0; return; }
    /* from the game itself: 0 = move (3 bytes), 1 = text, 2 = signal (2 bytes) */
    if (d[0] == 'G' && n >= 2 && n - 1 <= MAXGAME &&
        ((d[1] == 0 && n - 1 >= 3) || (d[1] == 1 && n - 1 >= 2) || (d[1] == 2 && n - 1 >= 2))) {
        m = &in[innext % QLEN]; m->len = (WORD)(n - 1); memcpy(m->d, d + 1, n - 1);
        if (d[1] == 1) m->d[m->len - 1] = 0;
    } else {
        in[innext % QLEN].len = 0;                    /* not something the game sends: skip it */
    }
    innext++;
}

static void packet(BYTE *p, int n, const struct sockaddr_in *from)
{
    GUID id; char type; int i; BYTE b[256]; DWORD v;
    if (n < 21 || memcmp(p, "LCL1", 4) || !local(from)) return;
    type = (char)p[4]; memcpy(&id, p + 5, 16);
    if (IsEqualGUID(&id, &me)) return;
    if (type == 'Q') { if (role == HOST && !haspeer) tx(from, b, announcement(b)); return; }
    if (type == 'A' && n == 22 + NAMELEN) {
        if (!searching && role != JOINING) return;
        for (i = 0; i < nsess && !IsEqualGUID(&sess[i].id, &id); i++) ;
        if (i == nsess) { if (nsess == 16) return; nsess++; lg("found a game at %s", inet_ntoa(from->sin_addr)); }
        sess[i].id = id; sess[i].open = p[21]; sess[i].at = *from; sess[i].seen = GetTickCount();
        cleanname(sess[i].name, p + 22, NAMELEN); if (!sess[i].name[0]) strcpy(sess[i].name, "LEGO Chess");
        return;
    }
    if (type == 'J') {
        if (role != HOST) return;
        if (haspeer && !IsEqualGUID(&id, &peerid)) { tx1(from, 'X'); return; }
        if (!haspeer) { if (metpeer) { tx1(from, 'X'); return; } newpeer(from, &id); push_player(); lg("someone joins from %s", inet_ntoa(from->sin_addr)); }
        tx1(from, 'W'); return;
    }
    if (role == JOINING && IsEqualGUID(&id, &sessid)) {
        if (type == 'X') refused = 1;
        if (type == 'W') { newpeer(from, &id); role = CLIENT; lg("joined"); }
        return;
    }
    if (!haspeer || !IsEqualGUID(&id, &peerid) || from->sin_addr.s_addr != peer.sin_addr.s_addr || from->sin_port != peer.sin_port) return;
    peerseen = GetTickCount();
    if (type == 'K' && n == 25) { memcpy(&v, p + 21, 4); acked(v); }
    if (type == 'D' && n > 29 && n - 29 <= (int)sizeof in[0].d) {
        memcpy(&v, p + 21, 4); acked(v); memcpy(&v, p + 25, 4);
        if (v == innext) gotmessage(p + 29, n - 29);
        ack();
    }
    if (type == 'B' && !peerleft) { peerleft = 1; lg("the other player left"); }
}

/* our packet inside an mDNS answer */
static void mdns(BYTE *p, int n, const struct sockaddr_in *from)
{
    int k = 12 + sizeof dnsname + 11;
    if (n > k && !memcmp(p + 12, dnsname, sizeof dnsname) && p[k - 1] == n - k) packet(p + k, n - k, from);
}

static void timers(void)
{
    BYTE b[256];
    if (role == HOST && !haspeer && !metpeer && due(&ann_at, 1000)) everyone(b, announcement(b));
    if (searching && due(&ask_at, 700)) everyone(b, head(b, 'Q'));
    if (role == JOINING && due(&join_at, 250)) {
        int i; for (i = 0; i < nsess; i++) if (IsEqualGUID(&sess[i].id, &sessid)) tx1(&sess[i].at, 'J');
    }
    if (haspeer) {
        if (outfirst != outnext && due(&sent_at, 150)) flush_out();
        if (due(&alive_at, 1000)) ack();
        if (GetTickCount() - peerseen > PEER_LOST && !peerleft) {
            lg("nothing heard from the other computer");
            if (metpeer) peerleft = 1; else haspeer = 0;      /* never really arrived: open again */
        }
    }
}

static DWORD WINAPI net(void *x)
{
    BYTE p[1500]; (void)x;
    while (!quit) {
        fd_set r; struct timeval tv = {0, 20000}; struct sockaddr_in from; int n, len;
        FD_ZERO(&r); FD_SET(us, &r); if (ms != INVALID_SOCKET) FD_SET(ms, &r);
        n = select(0, &r, NULL, NULL, &tv);
        EnterCriticalSection(&lock);
        if (n > 0 && FD_ISSET(us, &r)) {
            len = sizeof from; n = recvfrom(us, (char *)p, sizeof p, 0, (struct sockaddr *)&from, &len);
            if (n > 0) packet(p, n, &from);
        }
        if (n != 0 && ms != INVALID_SOCKET && FD_ISSET(ms, &r)) {
            len = sizeof from; n = recvfrom(ms, (char *)p, sizeof p, 0, (struct sockaddr *)&from, &len);
            if (n > 0) mdns(p, n, &from);
        }
        timers();
        LeaveCriticalSection(&lock);
    }
    return 0;
}

static int net_start(void)
{
    WSADATA w; struct sockaddr_in a; int i, one = 1; u_long yes = 1; DWORD ttl = 1;
    if (thread) return 1;
    if (WSAStartup(MAKEWORD(2, 2), &w)) return 0;
    us = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    memset(&a, 0, sizeof a); a.sin_family = AF_INET;
    for (i = 0; i < PORT_TRIES; i++) { a.sin_port = htons((WORD)(PORT + i)); if (!bind(us, (struct sockaddr *)&a, sizeof a)) break; }
    if (us == INVALID_SOCKET || i == PORT_TRIES) { lg("no network"); closesocket(us); us = INVALID_SOCKET; WSACleanup(); return 0; }
    setsockopt(us, SOL_SOCKET, SO_BROADCAST, (char *)&one, sizeof one);
    setsockopt(us, IPPROTO_IP, IP_TTL, (char *)&ttl, sizeof ttl);
    setsockopt(us, IPPROTO_IP, IP_MULTICAST_TTL, (char *)&ttl, sizeof ttl);
    setsockopt(us, IPPROTO_IP, IP_MULTICAST_LOOP, (char *)&one, sizeof one);
    ioctlsocket(us, FIONBIO, &yes);
    ms = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    setsockopt(ms, SOL_SOCKET, SO_REUSEADDR, (char *)&one, sizeof one);
    a.sin_port = htons(MDNS_PORT);
    if (bind(ms, (struct sockaddr *)&a, sizeof a)) { lg("no mDNS (%d); broadcast only", WSAGetLastError()); closesocket(ms); ms = INVALID_SOCKET; }
    else ioctlsocket(ms, FIONBIO, &yes);
    CoCreateGuid(&me); quit = 0;
    role = searching = haspeer = metpeer = peerleft = nsess = 0; mine.id = 0;
    ann_at = ask_at = 0;
    lg("network ready on port %d", PORT + i);
    thread = CreateThread(NULL, 0, net, NULL, 0, NULL);
    return thread != NULL;
}

static void net_stop(void)
{
    int i;
    if (!thread) return;
    for (i = 0; i < 100; i++) {                /* let the last messages arrive */
        int done; EnterCriticalSection(&lock); done = !haspeer || peerleft || outfirst == outnext; LeaveCriticalSection(&lock);
        if (done) break; Sleep(10);
    }
    EnterCriticalSection(&lock);
    if (haspeer) for (i = 0; i < 3; i++) tx1(&peer, 'B');
    LeaveCriticalSection(&lock);
    quit = 1; WaitForSingleObject(thread, 3000); CloseHandle(thread); thread = NULL;
    closesocket(us); if (ms != INVALID_SOCKET) closesocket(ms);
    us = ms = INVALID_SOCKET; role = searching = haspeer = 0; WSACleanup(); lg("network closed");
}

/* the other player stays "present" until the game has read all their messages */
static int other_here(void) { skip_empty(); return theirs.id && !(peerleft && inread == innext); }

/* ---- the DirectPlay object ---------------------------------------------- */
typedef struct { void **v; LONG ref; } OBJ;
#define M(r) static r STDMETHODCALLTYPE
M(ULONG) addref(OBJ *o) { return InterlockedIncrement(&o->ref); }
M(ULONG) dp_release(OBJ *o) { ULONG n = InterlockedDecrement(&o->ref); if (!n) { net_stop(); free(o); } return n; }
M(ULONG) lb_release(OBJ *o) { ULONG n = InterlockedDecrement(&o->ref); if (!n) free(o); return n; }
M(HRESULT) dp_qi(OBJ *o, const GUID *id, void **p)
{ if (IsEqualGUID(id, &IID_IUnknown) || IsEqualGUID(id, &IID_DP3A)) { addref(o); *p = o; return S_OK; } *p = NULL; return E_NOINTERFACE; }
M(HRESULT) lb_qi(OBJ *o, const GUID *id, void **p)
{ if (IsEqualGUID(id, &IID_IUnknown) || IsEqualGUID(id, &IID_LOBBY2A)) { addref(o); *p = o; return S_OK; } *p = NULL; return E_NOINTERFACE; }

/* the calls the game never makes; each with the right number of arguments */
#define A1 void *a
#define A2 A1, void *b
#define A3 A2, void *c
#define A4 A3, void *d
#define A5 A4, void *e
#define A6 A5, void *f
#define A7 A6, void *g
M(HRESULT) n2(A2) { return E_NOTIMPL; }
M(HRESULT) n3(A3) { return E_NOTIMPL; }
M(HRESULT) n4(A4) { return E_NOTIMPL; }
M(HRESULT) n5(A5) { return E_NOTIMPL; }
M(HRESULT) n6(A6) { return E_NOTIMPL; }
M(HRESULT) n7(A7) { return E_NOTIMPL; }

M(HRESULT) dp_init(OBJ *o, void *address, DWORD flags) { return net_start() ? S_OK : DPERR_NOCONNECTION; }
M(HRESULT) dp_close(OBJ *o) { net_stop(); return S_OK; }

M(HRESULT) dp_enumsessions(OBJ *o, DPSESSION *want, DWORD timeout, ENUMSESS cb, void *ctx, DWORD flags)
{
    SESSION s[16]; int i, n; DWORD zero = 0; DPSESSION d;
    if (!net_start()) return DPERR_NOCONNECTION;
    EnterCriticalSection(&lock); searching = 1; n = 0;
    for (i = 0; i < nsess; i++) if (sess[i].open && GetTickCount() - sess[i].seen < SESSION_OLD) s[n++] = sess[i];
    LeaveCriticalSection(&lock);
    for (i = 0; i < n; i++) {
        memset(&d, 0, sizeof d); d.size = sizeof d; d.instance = s[i].id; if (want) d.application = want->application;
        d.maxplayers = 2; d.players = 1; d.name = s[i].name;
        if (!cb(&d, &zero, 0, ctx)) return S_OK;
    }
    cb(NULL, &zero, 1, ctx);                    /* 1 = DPESC_TIMEDOUT, end of the list */
    return S_OK;
}

M(HRESULT) dp_open(OBJ *o, DPSESSION *d, DWORD flags)
{
    int i, r;
    if (!d || !net_start()) return DPERR_NOCONNECTION;
    EnterCriticalSection(&lock);
    haspeer = metpeer = peerleft = refused = 0; mine.id = theirs.id = 0; searching = 0;
    if (flags & 2) {
        cleanname(sessname, (BYTE *)(d->name ? d->name : ""), 256); if (!sessname[0]) strcpy(sessname, "LEGO Chess");
        sessid = me; role = HOST; ann_at = 0; lg("hosting");
        LeaveCriticalSection(&lock); return S_OK;
    }
    for (i = 0; i < nsess && !IsEqualGUID(&sess[i].id, &d->instance); i++) ;
    if (i == nsess) { LeaveCriticalSection(&lock); return DPERR_NOSESSIONS; }
    strcpy(sessname, sess[i].name); sessid = sess[i].id; role = JOINING; join_at = 0;
    LeaveCriticalSection(&lock);
    for (i = 0; i < 300; i++) {
        Sleep(20); EnterCriticalSection(&lock); r = role == CLIENT ? 1 : refused ? -1 : 0; LeaveCriticalSection(&lock);
        if (r > 0) return S_OK;
        if (r < 0) break;
    }
    role = IDLE; lg("could not join"); return DPERR_NOCONNECTION;
}

M(HRESULT) dp_createplayer(OBJ *o, DWORD *id, DPNAME *nm, HANDLE ev, void *data, DWORD size, DWORD flags)
{
    HRESULT r = DPERR_CANTCREATEPLAYER;
    EnterCriticalSection(&lock);
    if ((role == HOST || role == CLIENT) && !mine.id) {
        mine.id = role == HOST ? 0x1001 : 0x1002;
        cleanname(mine.name, (BYTE *)(nm && nm->shortname ? nm->shortname : "Player"), 256);
        *id = mine.id; push_player(); r = S_OK;
    }
    LeaveCriticalSection(&lock); return r;
}
M(HRESULT) dp_destroyplayer(OBJ *o, DWORD id)
{
    HRESULT r = DPERR_INVALIDPLAYER; BYTE b = 'R';
    EnterCriticalSection(&lock); if (id && id == mine.id) { mine.id = 0; push(&b, 1); r = S_OK; } LeaveCriticalSection(&lock);
    return r;
}
M(HRESULT) dp_enumplayers(OBJ *o, GUID *g, ENUMPLAYER cb, void *ctx, DWORD flags)
{
    PLAYER p[2]; int n = 0, i; DPNAME nm;
    EnterCriticalSection(&lock);
    if (mine.id) p[n++] = mine;
    if (other_here()) { if (n && theirs.id < p[0].id) { p[n++] = p[0]; p[0] = theirs; } else p[n++] = theirs; }
    LeaveCriticalSection(&lock);
    for (i = 0; i < n; i++) { nm.size = sizeof nm; nm.flags = 0; nm.shortname = nm.longname = p[i].name; if (!cb(p[i].id, 1, &nm, 0, ctx)) break; }
    return S_OK;
}
M(HRESULT) dp_getsession(OBJ *o, void *buf, DWORD *size)
{
    DWORD need = sizeof(DPSESSION) + NAMELEN; DPSESSION *d = buf;
    if (!buf || *size < need) { *size = need; return DPERR_BUFFERTOOSMALL; }
    EnterCriticalSection(&lock);
    memset(d, 0, need); d->size = sizeof *d; d->instance = sessid; d->maxplayers = maxplayers;
    d->players = (mine.id != 0) + (other_here() != 0);
    d->name = (char *)(d + 1); strcpy(d->name, sessname);
    LeaveCriticalSection(&lock); return S_OK;
}
M(HRESULT) dp_receive(OBJ *o, DWORD *from, DWORD *to, DWORD flags, void *buf, DWORD *size)
{
    HRESULT r = DPERR_NOMESSAGES; MSG_ *m;
    EnterCriticalSection(&lock);
    skip_empty();
    if (inread != innext) {
        m = &in[inread % QLEN];
        if (!buf || *size < m->len) { *size = m->len; r = DPERR_BUFFERTOOSMALL; }
        else { memcpy(buf, m->d, m->len); *size = m->len; *from = theirs.id; *to = mine.id; m->len = 0; inread++; r = S_OK; }
    }
    LeaveCriticalSection(&lock); return r;
}
M(HRESULT) dp_send(OBJ *o, DWORD from, DWORD to, DWORD flags, void *data, DWORD size)
{
    BYTE b[MAXGAME + 1];
    if (!size || size > MAXGAME) return DPERR_SENDTOOBIG;
    EnterCriticalSection(&lock); b[0] = 'G'; memcpy(b + 1, data, size); push(b, size + 1); LeaveCriticalSection(&lock);
    return S_OK;
}

static void *dp_v[] = {
    dp_qi, addref, dp_release, n3, dp_close, n6, dp_createplayer, n3, n2, dp_destroyplayer, n6, n5,
    dp_enumplayers, dp_enumsessions, n3, n5, n4, n3, n4, n4, n5, n4, dp_getsession, n2, dp_open,
    dp_receive, dp_send, n5, n4, n5, n4, n3,
    n3, n7, n3, n5, n6, n5, dp_init, n5, n5, n4, n3, n3, n3, n5, n3 };

/* ---- the lobby object: only lists the kinds of connection ---------------- */
M(HRESULT) lb_types(OBJ *o, ENUMTYPE cb, const GUID *sp, void *ctx, DWORD flags)
{
    if (IsEqualGUID(sp, &SP_TCPIP)) cb(&AT_INET, ctx, 0);
    if (IsEqualGUID(sp, &SP_MODEM)) cb(&AT_PHONE, ctx, 0);
    return S_OK;
}
M(HRESULT) lb_address(OBJ *o, const void *el, DWORD n, void *addr, DWORD *size)
{ if (!addr || *size < 4) { *size = 4; return DPERR_BUFFERTOOSMALL; } memcpy(addr, "LAN", 4); *size = 4; return S_OK; }
static void *lb_v[] = { lb_qi, addref, lb_release, n4, n7, n5, lb_types, n4, n4, n6, n5, n5, n4, n4, lb_address };

static OBJ *newobj(void **v) { OBJ *o = malloc(sizeof *o); if (o) { o->v = v; o->ref = 1; } return o; }

/* The game asks COM for DirectPlay; this answers without touching the registry. */
M(ULONG) cf_ref(IClassFactory *f) { return 2; }
M(HRESULT) cf_qi(IClassFactory *f, const GUID *id, void **p)
{ if (IsEqualGUID(id, &IID_IUnknown) || IsEqualGUID(id, &IID_IClassFactory)) { *p = f; return S_OK; } *p = NULL; return E_NOINTERFACE; }
M(HRESULT) cf_create(IClassFactory *f, IUnknown *outer, const GUID *id, void **p)
{ OBJ *o; HRESULT r; if (outer) return CLASS_E_NOAGGREGATION; if (!(o = newobj(dp_v))) return E_OUTOFMEMORY; r = dp_qi(o, id, p); dp_release(o); return r; }
M(HRESULT) cf_lock(IClassFactory *f, BOOL b) { return S_OK; }
static IClassFactoryVtbl cf_v = { (void *)cf_qi, (void *)cf_ref, (void *)cf_ref, (void *)cf_create, (void *)cf_lock };
static IClassFactory factory = { &cf_v };

HRESULT WINAPI DirectPlayLobbyCreateA(GUID *g, void **p, void *outer, void *data, DWORD size)
{ return (*p = newobj(lb_v)) ? S_OK : E_OUTOFMEMORY; }

/* All three kinds in the game's menu lead to the same place: the home network. */
HRESULT WINAPI DirectPlayEnumerateA(ENUMDP cb, void *ctx)
{
    static const GUID *sp[] = { &SP_TCPIP, &SP_IPX, &SP_MODEM };
    static DWORD cookie; int i; char name[] = "Home network"; HRESULT r;
    if (!cookie) { r = CoRegisterClassObject(&CLSID_DP, (IUnknown *)&factory, CLSCTX_INPROC_SERVER, REGCLS_MULTIPLEUSE, &cookie); lg("start %08lx", (unsigned long)r); }
    for (i = 0; i < 3; i++) if (!cb((GUID *)sp[i], name, 6, 0, ctx)) break;
    return S_OK;
}

#include "codec.h"
/* Windows only: the intro films need Intel's Indeo 5 codec, which the disc
 * brings along. If play.ps1 put it beside the game, use it for this program
 * alone; nothing is registered on the computer. */
static DWORD WINAPI codec(void *mod)
{
    char p[MAX_PATH], *e; HMODULE m, v; BOOL (WINAPI *install)(DWORD, DWORD, LPARAM, LPSTR, UINT);
    CodecProc proc;
    GetModuleFileNameA(mod, p, sizeof p - 16); if (!(e = strrchr(p, '\\'))) return 0;
    strcpy(e + 1, "ir50_32.dll");
    if (GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES) return 0;
    if ((m = LoadLibraryA(p)) && (proc = codec_ready(m)) &&
        (v = LoadLibraryA("msvfw32.dll")) && (install = (void *)GetProcAddress(v, "ICInstall")))
        lg("film codec: %d", install(ICTYPE_VIDEO, mmioFOURCC('I','V','5','0'), (LPARAM)proc, NULL, ICINSTALL_FUNCTION));
    else lg("film codec does not load: %lu", (unsigned long)GetLastError());
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, void *x)
{
    HANDLE t; (void)x;
    if (why == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h); InitializeCriticalSection(&lock);
        /* The game loads this DLL before it makes a window, the last moment to tell Windows not to enlarge its picture. */
        SetProcessDPIAware();
        if ((t = CreateThread(NULL, 0, codec, h, 0, NULL))) CloseHandle(t);   /* runs once loading is done */
    }
    return TRUE;
}
