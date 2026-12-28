/* lantest: checks home-network play without the game or a screen.
 *   lantest host        on one computer
 *   lantest join        on the other (within a minute)
 * Uses the dplayx.dll beside it through the same calls the game makes. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <stdio.h>
#include <string.h>
typedef struct { void **v; } OBJ;
typedef struct { DWORD size, flags; GUID inst, app; DWORD max, cur; char *name, *pw; DWORD r[2], u[4]; } SESS;
typedef struct { DWORD size, flags; char *s, *l; } NAME;
static const GUID CL = {0xD1EB6D20,0x8923,0x11d0,{0x9D,0x97,0,0xA0,0xC9,0x0A,0x43,0xCB}};
static const GUID DP3 = {0x133EFE41,0x32DC,0x11D0,{0x9C,0xFB,0,0xA0,0xC9,0x0A,0x43,0xCB}};
static OBJ *dp; static GUID pick; static int found, players, kinds; static char gname[64], pname[2][64];
#define CALL(o, n, t) ((HRESULT (WINAPI *) t)(o)->v[n])
/* COM objects: first member is the function table */
static BOOL CALLBACK kind(GUID *g, char *n, DWORD a, DWORD b, void *c) { kinds++; return TRUE; }
static BOOL CALLBACK onsess(const SESS *d, DWORD *t, DWORD f, void *c)
{ if (f & 1) return FALSE; if (!found) { pick = d->inst; strncpy(gname, d->name, 63); found = 1; } return TRUE; }
static BOOL CALLBACK onplayer(DWORD id, DWORD ty, const NAME *n, DWORD f, void *c)
{ if (players < 2) strncpy(pname[players], n->s, 63); players++; return TRUE; }
static int count(void) { players = 0; CALL(dp, 12, (OBJ *, void *, void *, void *, DWORD))(dp, NULL, onplayer, NULL, 0); return players; }
static int sessplayers(void)
{ DWORD z = 0; BYTE b[512]; CALL(dp, 22, (OBJ *, void *, DWORD *))(dp, NULL, &z); if (z > sizeof b || CALL(dp, 22, (OBJ *, void *, DWORD *))(dp, b, &z)) return -1; return ((SESS *)b)->cur; }
static int fail(const char *s) { printf("FAIL: %s\n", s); fflush(stdout); return 1; }

int main(int c, char **v)
{
    int host = c > 1 && !strcmp(v[1], "host"), i, got = 0, sent = 0, bad = 0, N = 200; HMODULE m; DWORD id = 0, t0;
    HRESULT (WINAPI *en)(void *, void *); SESS s; NAME nm = { sizeof nm, 0, NULL, NULL }; HRESULT r; char path[MAX_PATH], *e;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (c < 2) { puts("usage: lantest host | lantest join"); return 2; }
    GetModuleFileNameA(NULL, path, sizeof path); e = strrchr(path, '\\'); strcpy(e + 1, "dplayx.dll");
    CoInitialize(NULL);
    if (!(m = LoadLibraryA(path)) || !(en = (void *)GetProcAddress(m, (char *)2))) return fail("dplayx.dll beside this program does not load");
    en(kind, NULL); if (kinds != 3) return fail("connection kinds");
    if (CoCreateInstance(&CL, NULL, CLSCTX_INPROC_SERVER, &DP3, (void **)&dp)) return fail("create");
    if (CALL(dp, 38, (OBJ *, void *, DWORD))(dp, "LAN", 0)) return fail("no network");
    memset(&s, 0, sizeof s); s.size = sizeof s; t0 = GetTickCount();
    if (host) {
        s.name = "Test game"; s.max = 2; s.flags = 0x44; if (CALL(dp, 24, (OBJ *, SESS *, DWORD))(dp, &s, 2)) return fail("host");
        puts("waiting for the other computer...");
    } else {
        puts("looking for a game...");
        while (!found) { if (GetTickCount() - t0 > 60000) return fail("no game found in a minute"); CALL(dp, 13, (OBJ *, SESS *, DWORD, void *, void *, DWORD))(dp, &s, 0, onsess, NULL, 0x91); Sleep(20); }
        printf("found \"%s\" after %lu ms\n", gname, (unsigned long)(GetTickCount() - t0));
        s.inst = pick; r = CALL(dp, 24, (OBJ *, SESS *, DWORD))(dp, &s, 1); if (r) return fail("join");
    }
    nm.s = host ? "Host" : "Guest"; if (CALL(dp, 6, (OBJ *, DWORD *, NAME *, HANDLE, void *, DWORD, DWORD))(dp, &id, &nm, NULL, NULL, 0, 0)) return fail("player");
    while (count() != 2) { if (GetTickCount() - t0 > 90000) return fail("the other player never came"); Sleep(20); }
    printf("players: %s, %s\n", pname[0], pname[1]);
    if (strcmp(pname[0], "Host") || strcmp(pname[1], "Guest") || sessplayers() != 2) return fail("player list");
    t0 = GetTickCount();
    while ((got < N || sent < N) && GetTickCount() - t0 < 40000) {
        BYTE b[0x2000]; DWORD f, t, z = sizeof b;
        if (sent < N && sent <= got + 20) {       /* the game's three kinds of message */
            memset(b, 'a', 0x81); b[0] = (BYTE)(sent % 3); b[1] = (BYTE)(1 + sent % 100); b[2] = 7; b[0x80] = 0;
            if (!CALL(dp, 26, (OBJ *, DWORD, DWORD, DWORD, void *, DWORD))(dp, id, 0, 1, b, sent % 3 == 1 ? 0x81 : 3 - (sent % 3 == 2))) sent++;
        }
        while (z = sizeof b, !CALL(dp, 25, (OBJ *, DWORD *, DWORD *, DWORD, void *, DWORD *))(dp, &f, &t, 1, b, &z)) {
            if (b[0] != got % 3 || b[1] != 1 + got % 100 || f == id) bad++;
            got++;
        }
        Sleep(5);
    }
    printf("messages: sent %d, received %d, wrong %d, %lu ms\n", sent, got, bad, (unsigned long)(GetTickCount() - t0));
    if (got != N || bad) return fail("messages");
    if (host) { for (i = 0; i < 800 && sessplayers() == 2; i++) Sleep(20); if (sessplayers() != 1) return fail("did not notice the other player leaving"); }
    else Sleep(500);
    CALL(dp, 9, (OBJ *, DWORD))(dp, id); CALL(dp, 4, (OBJ *))(dp); ((ULONG (WINAPI *)(OBJ *))dp->v[2])(dp);
    puts("PASS"); return 0;
}
