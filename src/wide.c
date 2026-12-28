/* wide.c - real widescreen for LEGO Chess V2.05, changed in memory only.
 * Compile it into any DLL the game loads before it sets its screen mode. Nothing on disk changes.
 * If any expected byte differs, nothing at all is changed.
 *
 * The exe keeps "fake 640x480" numbers for flat parts and one pair of reference
 * numbers (640, 480) for all 3D cameras. On a screen wider than 4:3:
 *  - the 3D reference width grows, so the view shows more left and right;
 *  - flat parts keep 4:3 proportions and are moved to the middle;
 *  - flat parts that span the whole 640 (fades, full pictures) fill the screen;
 *  - the mouse is moved back by the same amount for flat parts, not for 3D picks. */
#include <windows.h>
#include <stdint.h>

typedef struct { float x, y, z; uint32_t clip; float u, v; uint32_t rgba; } Vtx;     /* 28 bytes */
typedef struct { uint32_t a; int n; Vtx *v; short tex; unsigned short flags; } Item;

#define I32(a) (*(volatile int32_t *)(uintptr_t)(a))
#define F32(a) (*(volatile float *)(uintptr_t)(a))

static int off, w43 = 640;          /* bar width; width of the 4:3 middle, in pixels */
static float grow = 1.0f;           /* screen width / w43 */
static int stretch;                 /* inside the page-wipe code */
static int installed;

float wide_max = 2.4f;              /* widest view (width / height) with scenery; the renderer keeps to it */
int wide_active(void) { return installed; }

static int (__cdecl *o_mode)(int, int)            = (void *)0x409b70;
static int (__cdecl *o_queue)(int, Item *, float) = (void *)0x450ac0;
static int (__cdecl *o_pick)(int, int, void *)    = (void *)0x456740;
static int (__cdecl *o_rect)(int, int *)          = (void *)0x44fbf0;
static void (__cdecl *o_mouse)(int, int)          = (void *)0x453960;
static void (__cdecl *o_setcur)(int, int)         = (void *)0x453940;
static void (__cdecl *o_wipe)(int, int)           = (void *)0x411f10;

static int __cdecl h_mode(int a, int b)
{
    int r = o_mode(a, b), w = I32(0x4771b0), h = I32(0x4771b4);
    off = 0; grow = 1.0f; w43 = w;
    if (r && h >= 480 && w * 3 > h * 4 + 8) {
        w43 = (h * 4 + 1) / 3;
        off = (w - w43) / 2;
        grow = (float)w / w43;
        F32(0x4771b8) = F32(0x4771bc);              /* same scale both ways */
        I32(0x47d0ec) = (w * 480 + h / 2) / h;      /* 3D: 640 -> 853 on 16:9 */
    }
    return r;
}

static int __cdecl h_queue(int cam, Item *it, float z)
{
    if (off && it && it->v && it->n > 0 && it->n <= 64) {
        float lo = 1e9f, hi = -1e9f; int i;
        for (i = 0; i < it->n; i++) { if (it->v[i].x < lo) lo = it->v[i].x; if (it->v[i].x > hi) hi = it->v[i].x; }
        if (stretch || (lo <= 1.0f && hi >= w43 - 2.0f)) for (i = 0; i < it->n; i++) it->v[i].x *= grow;
        else for (i = 0; i < it->n; i++) it->v[i].x += off;
    }
    return o_queue(cam, it, z);
}

static int __cdecl h_pick(int x, int y, void *cam) { return o_pick(x + off, y, cam); }
static void __cdecl h_mouse(int x, int y) { o_mouse(x - off, y); }
static void __cdecl h_setcur(int x, int y) { o_setcur(x + off, y); }
static void __cdecl h_wipe(int a, int b) { stretch = 1; o_wipe(a, b); stretch = 0; }
static int __cdecl h_rect(int cam, int *r)
{
    int t[4] = { r[0] + off, r[1], r[2] + off, r[3] };
    return o_rect(cam, t);
}

/* The game's own bug, at any screen size: a new scene's 0x28-byte root node is not cleared, but its
 * field +0x14 is freed when the scene closes. Leftover bytes there crash the game. Clear the node. */
static void *__cdecl h_node(unsigned n)
{
    void *p = ((void *(__cdecl *)(unsigned))0x466870)(n);
    if (p) memset(p, 0, n);
    return p;
}

/* Every changed address. All are changed in memory only. "at" is a 5-byte call; only its target changes. */
static const struct { uint32_t at, old; void *to; } calls[] = {
    { 0x409ed4, 0x409b70, h_mode },     /* screen size becomes known: work out bars, scale and 3D width */
    { 0x4120e8, 0x450ac0, h_queue },    /* draw: edge of the page wipe */
    { 0x42a5b4, 0x450ac0, h_queue },    /* draw: coloured rectangle, first camera choice */
    { 0x42a5d7, 0x450ac0, h_queue },    /* draw: coloured rectangle, second camera choice */
    { 0x42a5ff, 0x450ac0, h_queue },    /* draw: coloured rectangle, third camera choice */
    { 0x42a826, 0x450ac0, h_queue },    /* draw: textured rectangle */
    { 0x42acec, 0x450ac0, h_queue },    /* draw: button, text or picture, first camera choice */
    { 0x42ad14, 0x450ac0, h_queue },    /* draw: button, text or picture, second camera choice */
    { 0x42ad32, 0x450ac0, h_queue },    /* draw: button, text or picture, third camera choice */
    { 0x42e90d, 0x450ac0, h_queue },    /* draw: pie shape (clock) */
    /* 0x42b163 stays: it draws points the 3D camera has already placed */
    { 0x40ee96, 0x456740, h_pick },     /* 3D object under the mouse, match */
    { 0x40efc0, 0x456740, h_pick },     /* 3D object under the mouse, match, other branch */
    { 0x413bf9, 0x456740, h_pick },     /* 3D object under the mouse, room scene */
    { 0x417bdd, 0x456740, h_pick },     /* 3D object under the mouse, room scene */
    { 0x40a0a5, 0x44fbf0, h_rect },     /* area of the small second 3D view: move to the middle */
    { 0x45237c, 0x453960, h_mouse },    /* WM_MOUSEMOVE: take the bar off the stored x */
    { 0x40d977, 0x453940, h_setcur },   /* keyboard moves the Windows cursor: add the bar again */
    { 0x411ec3, 0x411f10, h_wipe },     /* page wipe, one direction: fill the whole screen */
    { 0x411ed6, 0x411f10, h_wipe },     /* page wipe, other direction */
};
/* Other changed addresses:
 * 0x40ec11  operand of "idiv [screen width]" (mouse x to 640 units): now the width of the 4:3 middle
 * 0x454d0f  target of the malloc call at 0x454d0e: h_node clears the scene root node (the game's own bug)
 * 0x47d0ec  number 640, the reference width of all 3D cameras: 480 * width / height, set by h_mode
 * 0x4771b8  float, sideways scale of flat parts: made equal to the vertical one, set by h_mode */
static const unsigned char idiv_w[6] = { 0xf7, 0x3d, 0xb0, 0x71, 0x47, 0x00 };   /* idiv [4771b0] at 40ec0f: mouse x */

static int put(uint32_t at, uint32_t v)
{
    DWORD p;
    if (!VirtualProtect((void *)(uintptr_t)at, 4, PAGE_EXECUTE_READWRITE, &p)) return 0;
    *(volatile uint32_t *)(uintptr_t)at = v;
    VirtualProtect((void *)(uintptr_t)at, 4, p, &p);
    FlushInstructionCache(GetCurrentProcess(), (void *)(uintptr_t)at, 4);
    return 1;
}

/* Runs by itself when the DLL loads. With WIDE_NO_CONSTRUCTOR the DLL calls it, before the screen mode is set. */
#ifdef WIDE_NO_CONSTRUCTOR
void wide_install(void)
#else
__attribute__((constructor)) static void wide_install(void)
#endif
{
    unsigned i; const unsigned char *b = (void *)GetModuleHandleA(NULL);
    const IMAGE_NT_HEADERS *nt;
    if ((uintptr_t)b != 0x400000) return;
    nt = (const void *)(b + ((const IMAGE_DOS_HEADER *)b)->e_lfanew);
    if (nt->OptionalHeader.SizeOfImage < 0xd0000) return;          /* some other program */
    b = (const void *)0x454d0c;                                    /* push 28h; call malloc */
    if (b[0] == 0x6a && b[1] == 0x28 && b[2] == 0xe8 && *(const uint32_t *)(b + 3) == 0x466870 - 0x454d13)
        put(0x454d0f, (uint32_t)(uintptr_t)h_node - 0x454d13);
    for (i = 0; i < sizeof calls / sizeof *calls; i++) {
        const unsigned char *c = (void *)(uintptr_t)calls[i].at;
        if (*c != 0xe8 || *(const uint32_t *)(c + 1) != calls[i].old - calls[i].at - 5) return;
    }
    for (i = 0; i < 6; i++) if (((const unsigned char *)0x40ec0f)[i] != idiv_w[i]) return;
    if (I32(0x47d0ec) != 640 || I32(0x47d0f0) != 480) return;
    if (GetEnvironmentVariableA("LEGOCHESS_NOWIDE", NULL, 0)) return;
    for (i = 0; i < sizeof calls / sizeof *calls; i++)
        put(calls[i].at + 1, (uint32_t)(uintptr_t)calls[i].to - calls[i].at - 5);
    put(0x40ec11, (uint32_t)(uintptr_t)&w43);
    installed = 1;
}
