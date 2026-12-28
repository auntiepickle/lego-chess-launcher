/* click.c - no left click gets lost in LEGO Chess V2.05. Changed in memory only.
 * Compile it into any DLL the game loads at start. If an expected byte differs, nothing is changed.
 *
 * What the game does: it asks "is the button down now?" once or more per picture and never sees a press
 * that begins and ends between two questions. In the hall and in matches 0x40eb90 then measures the time
 * from the last "up" to the next "up": under 125 ms it ignores the press, from 125 to 550 ms it is a click,
 * after that a hold (turning the view). In a match it does so twice per picture, first for clicks, then for
 * holds; when the button comes up between the two, the second one swallows the click.
 *
 * What this does: it notes every press from the window messages, with its place, and shows them to the
 * game one after the other: down for at least one whole picture, then up for at least one. A press under
 * 550 ms gives one click, at the place where it began. Longer presses stay holds. While the game shows an
 * animation it still ignores clicks; that is its own rule and is left alone. The right button is not touched. */
#include <windows.h>
#include <stdint.h>

#define I32(a) (*(volatile int32_t *)(uintptr_t)(a))
#define TIGHT 20                    /* so many questions in a row from one place: a loop that waits for the button */
#define STALE 1000                  /* ms; a press the game did not ask about for so long is forgotten, as before */
#define LONGEST 550                 /* ms, the game's own limit between click and hold */

typedef struct { int x, y; DWORD down, up; int released; } Press;
typedef struct { short x, y, z, dx, dy, dz, buttons; } Mouse;       /* what 0x453810 fills in */

static Press q[32], cur;            /* waiting presses, and the one the game sees now */
static unsigned qr, qw;
enum { IDLE, DOWN, UP };
static int state;
static int swallow, working, fix = 1, installed;
__attribute__((used)) int pictures; /* counted where the game shows a finished picture */
static int since, asked, row, judged;   /* picture in which the state began; in which was asked last; questions in a row from one place; click check run */
static uintptr_t last;              /* the place that asked last */
static DWORD shown_at, shown_gap;   /* when a new picture was noticed last, and how long the one before took */
static DWORD judge_at, judge_gap;   /* the same for the click check */
static HHOOK hook;

int click_active(void) { return installed && fix; }

#ifdef CLICK_LOG
void click_log(const char *f, ...);
void log_poll(unsigned from, int real, int shown, int x, int y);
#define LOG(...) click_log(__VA_ARGS__)
#else
#define LOG(...) ((void)0)
#endif

static int (__cdecl *o_poll)(Mouse *);
static int (__cdecl *o_pump)(void) = (void *)0x4520a0;
static DWORD (__cdecl *o_time)(void) = (void *)0x40ca50;

static LRESULT CALLBACK on_message(int code, WPARAM removed, LPARAM lp)
{
    const MSG *m = (const MSG *)lp; unsigned i;
    if (code == HC_ACTION && removed == PM_REMOVE) {
        int swap = GetSystemMetrics(SM_SWAPBUTTON);     /* the game means the button on the left */
        UINT dn = swap ? WM_RBUTTONDOWN : WM_LBUTTONDOWN, db = swap ? WM_RBUTTONDBLCLK : WM_LBUTTONDBLCLK;
        if (m->message == dn || m->message == db) {
            working = 1; swallow = 0;
            SendMessageA(m->hwnd, WM_MOUSEMOVE, m->wParam, m->lParam);      /* the game's own way to a place */
            LOG("PRESS %u at %d,%d\n", m->time, (int)I32(0x4828bc), (int)I32(0x4828b8));
            if (qw - qr < 32) { Press p = { I32(0x4828bc), I32(0x4828b8), m->time, 0, 0 }; q[qw++ % 32] = p; }
        } else if (m->message == (swap ? WM_RBUTTONUP : WM_LBUTTONUP)) {
            LOG("RELEASE %u\n", m->time);
            if (swallow) swallow = 0;
            else if (state == DOWN && !cur.released) { cur.released = 1; cur.up = m->time; }
            else for (i = qr; i != qw; i++) if (!q[i % 32].released) { q[i % 32].released = 1; q[i % 32].up = m->time; break; }
        }
    }
    return CallNextHookEx(hook, code, removed, lp);
}

static int is_short(void) { return cur.released && cur.up - cur.down <= LONGEST; }

static void enter(int s) { state = s; since = pictures; row = judged = 0; }

/* May the state shown to the game change? Only between two pictures, so that every place that asks during one
 * picture (menus ask once for each button) gets the same answer. Where the click check is in use (hall, match) it
 * must have run as well. Without pictures (a loop that waits for the button, a film) many questions or time do. */
static void step(uintptr_t from)
{
    DWORD now = GetTickCount(); int fresh = pictures != asked, stuck, over;
    row = from == last ? row + 1 : 0; last = from; asked = pictures;
    if (fresh) { shown_gap = min(now - shown_at, 1500u); shown_at = now; }
    stuck = row >= TIGHT || now - shown_at > 3 * shown_gap + 250;
    if (!fresh && !stuck) return;
    over = stuck || (pictures != since && (judged || now - judge_at > 2 * judge_gap + 100));
    if (state == DOWN && !cur.released && over && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
        cur.released = 1; cur.up = now; swallow = 1;                        /* its message has not come (yet) */
    }
    if (state == DOWN && cur.released && over) enter(UP);
    else if (state == UP && over) enter(IDLE);
    while (qr != qw && state == IDLE && q[qr % 32].released && now - q[qr % 32].down > STALE) { LOG("DROPPED %u\n", q[qr % 32].down); qr++; }
    if (state == IDLE && qr != qw) { cur = q[qr++ % 32]; enter(DOWN); }
}

/* With the original graphics a wide screen has bars at the sides; the game's window would leave them white. */
static void black_bars(void)
{
    static int done; HWND w; char c[16] = "";
    if (done || !(w = GetActiveWindow())) return;
    done = 1;
    GetClassNameA(w, c, sizeof c);
    if (!strcmp(c, "#32770")) return;       /* a Windows dialog, not the game */
    SetClassLongA(w, GCL_HBRBACKGROUND, (LONG)GetStockObject(BLACK_BRUSH));
    InvalidateRect(w, NULL, TRUE);
}

static int __cdecl h_pump(void)
{
    black_bars();
    if (!hook) hook = SetWindowsHookExA(WH_GETMESSAGE, on_message, NULL, GetCurrentThreadId());
    return o_pump();
}

static int __cdecl h_poll(Mouse *m)
{
    uintptr_t from = (uintptr_t)__builtin_return_address(0) - 5;
    int r = o_poll(m), real = m->buttons & 1;
    if (fix && working) {
        step(from);
        m->buttons = (m->buttons & ~1) | (state == DOWN);
        /* a click counts where it began; a press that goes on follows the hand */
        if ((state == DOWN && (cur.released || pictures == since)) || (state == UP && is_short())) { m->x = cur.x; m->y = cur.y; }
    }
    (void)real;
#ifdef CLICK_LOG
    log_poll((unsigned)from, real, m->buttons & 1, m->x, m->y);
#endif
    return r;
}

/* Called inside 0x40eb90 where it takes the time for the left button. kind: 1 = click wanted, 2 = hold wanted.
 * It then compares with the time at 0x680294; 0x481a18 says that it has seen this press. */
static DWORD __cdecl __attribute__((used)) judge(int kind)
{
    DWORD now = o_time(), t = GetTickCount(); int down = *(volatile unsigned char *)0x52523c & 1;
    if (!fix || !working) return now;
    if (kind == 1) { judged = 1; judge_gap = min(t - judge_at, 1500u); judge_at = t; }
    if (down && state == DOWN) I32(0x680294) = now - (cur.released ? min(cur.up - cur.down, 200u) : t - cur.down);
    else if (!down && I32(0x481a18)) {
        if (state != UP || !is_short()) I32(0x481a18) = 0;  /* was a hold, or was used elsewhere: no late click */
        else if (kind == 1) I32(0x680294) = now - 200;      /* one click; the game clears its mark itself */
        else return I32(0x680294);                          /* hold check: leave the click for the next picture */
    }
    return now;
}
/* The game shows a finished picture through its plug-in: count, then do what the replaced code did. */
__attribute__((naked)) static void h_show(void)
{
    __asm__("incl _pictures\n\tmovl 0x482764, %eax\n\tjmp *0x20(%eax)");
}
__attribute__((naked)) static void h_time(void)
{
    __asm__("pushl %esi\n\tcall _judge\n\taddl $4, %esp\n\tret");
}

static int poke(uint32_t at, const void *v, unsigned n)
{
    DWORD p;
    if (!VirtualProtect((void *)(uintptr_t)at, n, PAGE_EXECUTE_READWRITE, &p)) return 0;
    memcpy((void *)(uintptr_t)at, v, n);
    VirtualProtect((void *)(uintptr_t)at, n, p, &p);
    FlushInstructionCache(GetCurrentProcess(), (void *)(uintptr_t)at, n);
    return 1;
}
static void aim(uint32_t at, const void *to)        /* new target for a 5-byte call or jump */
{
    int32_t d = (int32_t)((uintptr_t)to - at - 5); poke(at + 1, &d, 4);
}

#ifdef CLICK_LOG
#include "clicklog.h"
#endif

/* Every changed address:
 * 0x453810  start of the function that reads the mouse, first 5 bytes: jump to h_poll
 * 0x453990  jump to the message pump: h_pump, which once installs the message hook
 * 0x449800  start of the function that shows a finished picture, first 5 bytes: jump to h_show
 * 0x40ec73  call that takes the time for the left button inside 0x40eb90: h_time */
#ifdef CLICK_NO_CONSTRUCTOR
void click_install(void)
#else
__attribute__((constructor)) static void click_install(void)
#endif
{
    static const unsigned char poll[5] = { 0xa1, 0x6c, 0x27, 0x48, 0x00 }, pump[5] = { 0xe9, 0x0b, 0xe7, 0xff, 0xff },
        show[8] = { 0xa1, 0x64, 0x27, 0x48, 0x00, 0xff, 0x60, 0x20 },
        time[11] = { 0xe8, 0xd8, 0xdd, 0xff, 0xff, 0x8b, 0x15, 0x94, 0x02, 0x68, 0x00 }, limit[4] = { 0xfa, 0, 0, 0 };
    const unsigned char *b = (void *)GetModuleHandleA(NULL); unsigned char *t, jmp[5] = { 0xe9 }; int32_t d;
    if (installed || (uintptr_t)b != 0x400000) return;
    if (((const IMAGE_NT_HEADERS *)(b + ((const IMAGE_DOS_HEADER *)b)->e_lfanew))->OptionalHeader.SizeOfImage < 0xd0000) return;
    if (memcmp((void *)0x453810, poll, 5) || memcmp((void *)0x453990, pump, 5) || memcmp((void *)0x40ec73, time, 11)
        || memcmp((void *)0x47733c, limit, 4) || memcmp((void *)0x449800, show, 8)) return;
    if (GetEnvironmentVariableA("LEGOCHESS_NOCLICKFIX", NULL, 0)) {
        fix = 0;
#ifndef CLICK_LOG
        return;
#endif
    }
    if (!(t = VirtualAlloc(NULL, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE))) return;
    memcpy(t, poll, 5); t[5] = 0xe9; d = (int32_t)(0x453815 - (uintptr_t)(t + 10)); memcpy(t + 6, &d, 4);
    o_poll = (void *)t;
    d = (int32_t)((uintptr_t)h_poll - 0x453815); memcpy(jmp + 1, &d, 4);
    poke(0x453810, jmp, 5);
    d = (int32_t)((uintptr_t)h_show - 0x449805); memcpy(jmp + 1, &d, 4);
    poke(0x449800, jmp, 5);
    aim(0x453990, h_pump); aim(0x40ec73, h_time);
#ifdef CLICK_LOG
    log_install();
#endif
    installed = 1;
}
