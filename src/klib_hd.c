/* KLIB_OpenGL_PlugIn.dll: a high-definition renderer for LEGO Chess (1998).
 *
 * The game draws through plug-in DLLs and looks for four of them; the one named
 * "OpenGL" never shipped. This DLL takes that free place. It gets the same
 * ready-projected 640x480 triangles as the original DirectX plug-in and draws
 * them with Direct3D 9 at the size of the monitor, with antialiasing, mipmaps
 * and a 24-bit depth buffer. The display mode is not changed. Before it reports
 * itself to the game it tries everything out on a hidden window; if that fails,
 * or without this file, or with LEGOCHESS_HD=0, the game uses its own DirectX
 * plug-in as before. wide.c (linked in) widens the game's view, in memory only.
 *
 * Environment: LEGOCHESS_HD=0           off
 *              LEGOCHESS_HD_AA=n        antialiasing samples (0, 2, 4, 8; default: chosen by speed)
 *              LEGOCHESS_HD_WINDOW=WxH  a window that can be resized
 *              LEGOCHESS_HD_LOG=file    where to write the log (default hd.log)
 *              LEGOCHESS_HD_FPS=1       log frames per second and where the time goes
 *              LEGOCHESS_NOWIDE=1       4:3 picture with side bars
 *              LEGOCHESS_NOCLICKFIX=1   the game's own handling of quick clicks
 * On Windows with display scaling, start the game with __COMPAT_LAYER=HighDpiAware.
 * MIT licence, see LICENSE. */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define CINTERFACE
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shaders.h"
#include "hdfiles.h"         /* the player's own sharper pictures and films, if made */

#define MAXTEX 1024
#define FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1)
#define REL(p) do { if (p) { IUnknown_Release((IUnknown *)(p)); (p) = NULL; } } while (0)

/* ---- the game's structures ---------------------------------------------- */
typedef struct { int pal, bpp; struct { int bits; DWORD mask; int shift; } a, r, g, b; } Format; /* 0x38 */
typedef struct {
    WORD w, h, fmt, pad;
    Format f;               /* 08 */
    int pitch; BYTE *bits;  /* 40 */
    void *palette;          /* 48 */
    int slot;               /* 4c: index in the texture table */
    DWORD key;              /* 50: see-through pixel value */
    int loaded, invram;     /* 54 */
} Tex;
typedef struct { char name[64]; int flags, prio; } Device;                 /* 0x48 */
typedef struct { char name[64]; int flags, depths, device, driver; } Rend; /* 0x50 */
typedef struct { char name[20]; int w, h, bpp; } Mode;                     /* 0x20 */
typedef struct {
    Tex **tex; void **(*drivers)[45]; BYTE *wnd; int driver;
    struct { int n, sel; Device d[8]; } *dev;
    struct { int n; Mode m[48]; } *modes;
    struct { int n; Format f[16]; } *fmts;
    BYTE *settings;
    struct { int n, sel; Rend r[16]; } *rend;
    void *f9, *f10;
    void (*viewrect)(void *view, int *rect);
    void *f12;
    struct Fan *(*clip)(struct Fan *);
    void *f14;
} Host;
typedef struct { float x, y, rhw; int clip; float u, v; DWORD c; } GVert;  /* 0x1c */
typedef struct Fan { int n; GVert *v; } Fan;

/* ---- ours ----------------------------------------------------------------- */
typedef struct { float x, y, z, rhw; DWORD c; float u, v; } Vert;
typedef struct {
    int used, w, h; Format f; int pitch; BYTE *raw; DWORD pal[256];
    IDirect3DTexture9 *t[2]; int dirty[2];      /* [1]: key colour made see-through */
} Slot;

static Host H;
static HMODULE d3dlib;
static IDirect3D9 *(WINAPI *create9)(UINT);
static IDirect3D9 *d3d;
static IDirect3DDevice9 *dev;
static IDirect3DSurface9 *rt, *zb;
static IDirect3DTexture9 *film; static int filmw, filmh;
static IDirect3DPixelShader9 *ps_mod, *ps_decal, *ps_cutmod, *ps_cutdecal, *ps_alpha, *ps_cutalpha;
static D3DPRESENT_PARAMETERS pp;
static HWND wnd; static WNDPROC oldproc;
int wide_active(void); void wide_install(void); extern float wide_max;   /* wide.c */
int click_active(void); void click_install(void);                                  /* click.c */
static int windowed, wx0, wy0, resized, rebuild, fails;   /* wx0, wy0: the monitor's corner */
static int ww, wh, px, py, pw, ph, aniso;       /* window, and the picture in it */
static int GW = 640, GH = 480;                    /* the size the game thinks the screen has */
static float sx, sy;
static Slot slots[MAXTEX];
static struct { DWORD key; int on; } keys[MAXTEX];  /* outlives a new upload */
static Vert vb[3 * 2048]; static int nv;
static int mode, handle = -1, bound = -1, filter = 1, persp = 1, zfunc = 3, inscene, wrapmode, lost;
static struct { int mode, handle, bound, filter, flat; } cur;   /* what the triangles in vb[] want */
static int warp_x = -1, warp_y;
static FILE *lg; static int trace; static unsigned frames, tris, batches;

static void say(const char *f, ...) {
    va_list a; if (!lg) return;
    va_start(a, f); vfprintf(lg, f, a); va_end(a); fputc('\n', lg); fflush(lg);
}
static double now(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return c.QuadPart * 1000. / f.QuadPart; }
static double t_sub, t_gpu, t_show, t_last; static int fps;   /* milliseconds, for LEGOCHESS_HD_FPS */
static HWND game_window(void) { return *(HWND *)(H.wnd + 0x10); }

/* ---- textures ------------------------------------------------------------- */
static int widen(DWORD v, int bits) {
    if (bits <= 0) return 255;
    v &= (1u << bits) - 1;
    return bits >= 8 ? (int)(v >> (bits - 8)) : (int)(v * 255 / ((1u << bits) - 1));
}
static int no_extras;
static BYTE hard[MAXTEX];     /* opacity is only clear or solid, so the edge is a staircase */
static void to_argb(Slot *s, int keyed, DWORD key, DWORD *out) {
    int x, y, n = s->w * s->h, bpp = s->f.bpp / 8;
    for (y = 0; y < s->h; y++) {
        const BYTE *p = s->raw + y * s->pitch;
        for (x = 0; x < s->w; x++, p += bpp) {
            DWORD v = bpp == 1 ? *p : bpp == 2 ? *(WORD *)p : bpp == 3 ? p[0] | p[1] << 8 | p[2] << 16 : *(DWORD *)p, c;
            if (s->f.pal) c = 0xff000000 | s->pal[v & 255];
            else c = (DWORD)widen((v & s->f.a.mask) >> s->f.a.shift, s->f.a.bits) << 24
                   | widen((v & s->f.r.mask) >> s->f.r.shift, s->f.r.bits) << 16
                   | widen((v & s->f.g.mask) >> s->f.g.shift, s->f.g.bits) << 8
                   | widen((v & s->f.b.mask) >> s->f.b.shift, s->f.b.bits);
            if (keyed && v == key) c = 0;
            out[y * s->w + x] = c;
        }
    }
    /* Smooth filtering mixes a clear pixel's colour into its neighbours, so
     * clear pixels take the colour of the picture next to them. */
    if (keyed || s->f.a.bits) {
        int soft = 0, some = 0;
        for (x = 0; x < n; x++) {
            int a = out[x] >> 24;
            if (a < 24) out[x] = 0;
            if (a < 232) { some++; if (a >= 24) soft++; }
        }
        hard[s - slots] = soft * 8 < some;
        DWORD *tmp = malloc(n * 4); int pass;
        for (pass = 0; tmp && pass < 2; pass++) {
            memcpy(tmp, out, n * 4);
            for (y = 0; y < s->h; y++) for (x = 0; x < s->w; x++) {
                int r = 0, g = 0, b = 0, k = 0, i, j;
                if (tmp[y * s->w + x]) continue;
                for (j = -1; j <= 1; j++) for (i = -1; i <= 1; i++) {
                    int X = x + i, Y = y + j; DWORD c;
                    if (X < 0 || Y < 0 || X >= s->w || Y >= s->h || !(c = tmp[Y * s->w + X])) continue;
                    r += c >> 16 & 255; g += c >> 8 & 255; b += c & 255; k++;
                }
                if (k) out[y * s->w + x] = (r / k) << 16 | (g / k) << 8 | (b / k);
            }
        }
        free(tmp);
    }
}
static void halve(DWORD *p, int w, int h) { /* in place, colour weighted by opacity */
    int x, y, W = w > 1 ? w / 2 : 1, HH = h > 1 ? h / 2 : 1;
    for (y = 0; y < HH; y++) for (x = 0; x < W; x++) {
        int i, a = 0, r = 0, g = 0, b = 0, r0 = 0, g0 = 0, b0 = 0;
        for (i = 0; i < 4; i++) {
            int X = x * 2 + (i & 1), Y = y * 2 + (i >> 1); DWORD c; int A;
            if (X >= w) X = w - 1;
            if (Y >= h) Y = h - 1;
            c = p[Y * w + X]; A = c >> 24; a += A;
            r += (c >> 16 & 255) * A; g += (c >> 8 & 255) * A; b += (c & 255) * A;
            r0 += c >> 16 & 255; g0 += c >> 8 & 255; b0 += c & 255;
        }
        if (a) { r /= a; g /= a; b /= a; } else { r = r0 / 4; g = g0 / 4; b = b0 / 4; }
        p[y * W + x] = (DWORD)(a / 4) << 24 | r << 16 | g << 8 | b;
    }
}
/* A sharper picture for this one, if the player has made them. It comes with all its smaller sizes. */
static unsigned hdused, hdframes, filmframes;
static int hd_texture(Slot *s, int keyed, DWORD key) {
    const uint32_t m[4] = { s->f.a.mask, s->f.r.mask, s->f.g.mask, s->f.b.mask }; HdPic p; D3DLOCKED_RECT r;
    IDirect3DTexture9 *t; const BYTE *q; int l, x, y, w, h, B = s->f.bpp / 8, ok = 1;
    if (s->f.pal || !hd_picture(s->w, s->h, s->pitch, s->raw, s->f.bpp, m, &p)) return 0;
    if (keyed && !p.dxt5)       /* must not hide a see-through colour the picture does not know about */
        for (y = 0; y < s->h && ok; y++) for (x = 0, q = s->raw + y * s->pitch; x < s->w && ok; x++, q += B)
            ok = (B == 2 ? *(WORD *)q : B == 3 ? (DWORD)(q[0] | q[1] << 8 | q[2] << 16) : *(DWORD *)q) != key;
    if (!ok || FAILED(IDirect3DDevice9_CreateTexture(dev, p.w, p.h, p.levels, 0, p.dxt5 ? D3DFMT_DXT5 : D3DFMT_DXT1, D3DPOOL_MANAGED, &t, NULL))) { hd_done(&p); return 0; }
    for (l = 0, q = p.data, w = p.w, h = p.h; l < p.levels; l++, w = max(w / 2, 1), h = max(h / 2, 1)) {
        int line = (w + 3) / 4 * (p.dxt5 ? 16 : 8);
        if (SUCCEEDED(IDirect3DTexture9_LockRect(t, l, &r, NULL, 0))) {
            for (y = 0; y < (h + 3) / 4; y++) memcpy((BYTE *)r.pBits + y * r.Pitch, q + y * line, line);
            IDirect3DTexture9_UnlockRect(t, l);
        }
        q += line * ((h + 3) / 4);
    }
    hd_done(&p); REL(s->t[keyed]); s->t[keyed] = t; s->dirty[keyed] = 0; hdused++;
    return 1;
}
static IDirect3DTexture9 *slot_texture(int i, int keyed) {
    Slot *s; DWORD *p; int l, y, w, h; D3DSURFACE_DESC sd;
    if (i < 0 || i >= MAXTEX || !slots[i].used || !dev) return NULL;
    s = &slots[i]; keyed = keyed && keys[i].on;
    if (s->t[keyed] && !s->dirty[keyed]) return s->t[keyed];
    if (hd_texture(s, keyed, keys[i].key)) return s->t[keyed];
    if (s->t[keyed] && SUCCEEDED(IDirect3DTexture9_GetLevelDesc(s->t[keyed], 0, &sd)) && sd.Format != D3DFMT_A8R8G8B8) REL(s->t[keyed]);
    if (!s->t[keyed] && FAILED(IDirect3DDevice9_CreateTexture(dev, s->w, s->h, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &s->t[keyed], NULL))) {
        say("texture %dx%d failed", s->w, s->h); return s->t[keyed] = NULL;
    }
    if (!(p = malloc(s->w * s->h * 4))) return NULL;
    to_argb(s, keyed, keys[i].key, p);
    for (l = 0, w = s->w, h = s->h; l < (int)IDirect3DTexture9_GetLevelCount(s->t[keyed]); l++) {
        D3DLOCKED_RECT r;
        if (SUCCEEDED(IDirect3DTexture9_LockRect(s->t[keyed], l, &r, NULL, 0))) {
            for (y = 0; y < h; y++) memcpy((BYTE *)r.pBits + y * r.Pitch, p + y * w, w * 4);
            IDirect3DTexture9_UnlockRect(s->t[keyed], l);
        }
        halve(p, w, h); w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1;
    }
    free(p); s->dirty[keyed] = 0;
    return s->t[keyed];
}
static void slot_free(int i) {
    REL(slots[i].t[0]); REL(slots[i].t[1]); free(slots[i].raw); memset(&slots[i], 0, sizeof slots[i]);
}

/* ---- state and drawing ---------------------------------------------------- */
#define RS(s, v) IDirect3DDevice9_SetRenderState(dev, s, v)
#define TS(s, v) IDirect3DDevice9_SetTextureStageState(dev, 0, s, v)
#define SS(s, v) IDirect3DDevice9_SetSamplerState(dev, 0, s, v)
static void combine(DWORD cop, DWORD aop) { TS(D3DTSS_COLOROP, cop); TS(D3DTSS_ALPHAOP, aop); }

/* Mode bits: 1 = shaded colour, 2 = see-through colour, 4 = no texture,
 * 8 = shaded with texture, 16 = blended. */
static void apply_state(void) {
    int mode = cur.mode, handle = cur.handle, bound = cur.bound, filter = cur.filter;
    int keyed = mode & 2 && handle >= 0 && handle < MAXTEX && keys[handle].on;
    int alpha = handle >= 0 && handle < MAXTEX && slots[handle].f.a.bits, blend = !!(mode & 16);
    IDirect3DTexture9 *t = slot_texture(handle, keyed);
    IDirect3DPixelShader9 *ps = NULL; D3DSURFACE_DESC sd;
    if (!t) combine(D3DTOP_SELECTARG2, D3DTOP_SELECTARG2);
    else if (mode & 4 || !(mode & 24)) { combine(D3DTOP_SELECTARG1, D3DTOP_SELECTARG1); ps = ps_decal; }
    else if ((mode & 24) == 24) {
        if (bound >= 0) { combine(D3DTOP_MODULATE, D3DTOP_MODULATE); ps = ps_mod; }
        else combine(D3DTOP_BLENDTEXTUREALPHA, D3DTOP_SELECTARG2);
    } else {
        /* The old "modulate": opacity from the texture if it has any. */
        combine(D3DTOP_MODULATE, alpha ? D3DTOP_SELECTARG1 : D3DTOP_MODULATE);
        ps = alpha ? ps_alpha : ps_mod;
    }
    /* A sharper picture (compressed format) has soft edges already. */
    int ready = t && SUCCEEDED(IDirect3DTexture9_GetLevelDesc(t, 0, &sd)) && sd.Format != D3DFMT_A8R8G8B8;
    if (ps == ps_alpha && ps && !ready && hard[handle]) ps = ps_cutalpha;
    if (ps && keyed && !ready) ps = ps == ps_mod ? ps_cutmod : ps == ps_decal ? ps_cutdecal : ps_cutalpha;
    /* Only flat pictures are sharpened: parts of 3D figures share one texture, and the wide
     * filter would mix in the neighbouring part along every edge. */
    if (!filter || !cur.flat) ps = NULL;
    IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)t);
    if (ps) {
        float c[4] = { 1, 1, 0, 0 };    /* the real size, which may differ from the slot's */
        if (t) { c[0] = (float)sd.Width; c[1] = (float)sd.Height; }
        c[2] = 1 / c[0]; c[3] = 1 / c[1];
        IDirect3DDevice9_SetPixelShaderConstantF(dev, 0, c, 1);
    }
    IDirect3DDevice9_SetPixelShader(dev, ps);
    RS(D3DRS_ALPHABLENDENABLE, blend || keyed);
    RS(D3DRS_ALPHATESTENABLE, keyed); RS(D3DRS_ALPHAREF, blend ? 1 : 96);
    SS(D3DSAMP_ADDRESSU, wrapmode & 1 ? D3DTADDRESS_WRAP : D3DTADDRESS_CLAMP);
    SS(D3DSAMP_ADDRESSV, wrapmode & 2 ? D3DTADDRESS_WRAP : D3DTADDRESS_CLAMP);
    SS(D3DSAMP_MAGFILTER, filter ? D3DTEXF_LINEAR : D3DTEXF_POINT);
    SS(D3DSAMP_MINFILTER, filter ? (aniso > 1 ? D3DTEXF_ANISOTROPIC : D3DTEXF_LINEAR) : D3DTEXF_POINT);
    SS(D3DSAMP_MIPFILTER, filter ? D3DTEXF_LINEAR : D3DTEXF_NONE);
}
static void begin(void) { if (dev && !inscene) inscene = SUCCEEDED(IDirect3DDevice9_BeginScene(dev)); }
static void flush(void) {
    if (nv && dev) {
        if (trace && frames % 300 == 299 && frames > 1500) say(" draw tex %d bound %d mode %d z %d wrap %d n %d: %.1f %.1f %.4f uv %.3f %.3f c %08lx", cur.handle, cur.bound, cur.mode, zfunc, wrapmode, nv / 3, vb[0].x, vb[0].y, vb[0].rhw, vb[0].u, vb[0].v, vb[0].c);
        int own = !inscene; double t = fps ? now() : 0; begin(); apply_state();
        IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, nv / 3, vb, sizeof *vb);
        tris += nv / 3; batches++; if (fps) t_sub += now() - t;
        if (own && inscene) { IDirect3DDevice9_EndScene(dev); inscene = 0; }
    }
    nv = 0;
}
static void vert(Vert *d, float x, float y, float rhw, float u, float v, DWORD c) {
    d->x = x * sx - .5f; d->y = y * sy - .5f; d->z = 1 - rhw; d->rhw = persp ? rhw : 1;
    d->u = u; d->v = v; d->c = c;
}
static void put_fan(const Vert *f, int n) {
    int i, w = 0, flat = n == 4;
    for (i = 1; i < n; i++) if (f[i].rhw != f[0].rhw) flat = 0;
    /* Edges of a whole picture must not mix with its other side when enlarged;
     * only a texture that really repeats is allowed to wrap round. */
    for (i = 0; i < n; i++) {
        if (f[i].u < -.001f || f[i].u > 1.001f) w |= 1;
        if (f[i].v < -.001f || f[i].v > 1.001f) w |= 2;
    }
    if (nv && (w != wrapmode || cur.mode != mode || cur.handle != handle || cur.bound != bound || cur.filter != filter || cur.flat != flat || nv + 3 * n > (int)(sizeof vb / sizeof *vb))) flush();
    wrapmode = w; cur.mode = mode; cur.handle = handle; cur.bound = bound; cur.filter = filter; cur.flat = flat;
    for (i = 2; i < n; i++) { vb[nv++] = f[0]; vb[nv++] = f[i - 1]; vb[nv++] = f[i]; }
}

/* ---- window: covers the desktop, and shows the game 640x480 mouse places --- */
static void clip_mouse(void) {
    RECT r = { wx0 + px, wy0 + py, wx0 + px + pw, wy0 + py + ph };
    if (windowed || GetForegroundWindow() != wnd) ClipCursor(NULL); else ClipCursor(&r);
}
/* Where the picture goes. The game's own size (GW x GH) is fixed once it has started. */
static void place_picture(void) {
    float shape = (float)GW / GH;
    if (ww > wh * shape) { ph = wh; pw = (int)(wh * shape + .5f); } else { pw = ww; ph = (int)(ww / shape + .5f); }
    if (pw > ww || ww - pw < 3) pw = ww;
    if (ph > wh || wh - ph < 3) ph = wh;
    px = (ww - pw) / 2; py = (wh - ph) / 2; sx = (float)pw / GW; sy = (float)ph / GH;
}
static void find_monitor(void) {
    MONITORINFO m; m.cbSize = sizeof m;
    if (!GetMonitorInfoA(MonitorFromWindow(wnd, MONITOR_DEFAULTTOPRIMARY), &m)) {
        wx0 = wy0 = 0; ww = GetSystemMetrics(SM_CXSCREEN); wh = GetSystemMetrics(SM_CYSCREEN); return;
    }
    wx0 = m.rcMonitor.left; wy0 = m.rcMonitor.top;
    ww = m.rcMonitor.right - wx0; wh = m.rcMonitor.bottom - wy0;
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM l) {
    switch (m) {
    case WM_WINDOWPOSCHANGING: {
        WINDOWPOS *p = (WINDOWPOS *)l;
        if (!windowed && !IsIconic(w) && !(p->flags & SWP_NOSIZE && p->flags & SWP_NOMOVE) && p->x > -30000) {
            p->x = wx0; p->y = wy0; p->cx = ww; p->cy = wh; p->flags &= ~(SWP_NOSIZE | SWP_NOMOVE);
        }
        if (windowed) { if (trace) say("window to %d,%d %dx%d flags %x", p->x, p->y, p->cx, p->cy, p->flags); break; }
        return 0;
    }
    case WM_STYLECHANGING: /* the game sets the style of a bare window after opening */
        if (windowed && (int)a == GWL_STYLE) {
            STYLESTRUCT *t = (STYLESTRUCT *)l;
            t->styleNew = WS_OVERLAPPEDWINDOW | (t->styleNew & (WS_VISIBLE | WS_MINIMIZE | WS_MAXIMIZE)); return 0;
        }
        break;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *i = (MINMAXINFO *)l;
        if (windowed) { i->ptMinTrackSize.x = 480; i->ptMinTrackSize.y = 360; return 0; }
        i->ptMaxSize.x = i->ptMaxTrackSize.x = ww; i->ptMaxSize.y = i->ptMaxTrackSize.y = wh; return 0;
    }
    case WM_SIZE:
        if (windowed && a != SIZE_MINIMIZED && LOWORD(l) && HIWORD(l) && (LOWORD(l) != ww || HIWORD(l) != wh)) resized = 1;
        break;
    case WM_DISPLAYCHANGE: resized = 1; break;
    case WM_MOUSEMOVE: {
        int x = (short)LOWORD(l), y = (short)HIWORD(l), k, key = 0;
        /* The arrow keys move the pointer to a place given in the game's own pixels. */
        if (sx != 1 || sy != 1 || px || py || wx0 || wy0)
            for (k = VK_LEFT; k <= VK_DOWN; k++) key |= GetAsyncKeyState(k) & 0x8000;
        if (key && !(x == warp_x && y == warp_y)) {
            POINT p = { x, y }, q; ClientToScreen(w, &p);
            q.x = warp_x = px + (int)(p.x * sx); q.y = warp_y = py + (int)(p.y * sy);
            x = p.x; y = p.y; ClientToScreen(w, &q); SetCursorPos(q.x, q.y);
        } else {
            x = (int)((x - px) / sx); y = (int)((y - py) / sy);
        }
        x = x < 0 ? 0 : x >= GW ? GW - 1 : x; y = y < 0 ? 0 : y >= GH ? GH - 1 : y;
        l = MAKELPARAM(x, y); break;
    }
    case WM_ACTIVATEAPP: if (a) clip_mouse(); else ClipCursor(NULL); break;
    case WM_ERASEBKGND: return 1;
    }
    return CallWindowProcA(oldproc, w, m, a, l);
}

/* ---- how much antialiasing ------------------------------------------------- *
 * Start with 8 samples (4 on Intel graphics, none on a software renderer) and
 * go down one step when 3D scenes stay below 30 pictures a second because of
 * the graphics card. When they crawl, the processor draws them (no graphics
 * driver; Wine does not tell): then also without the sharpening, which is far
 * too much for it. That lasts until the game ends, as the PC may just be busy.
 * The number of samples is kept for this card and size. */
static struct { DWORD vendor, card, w, h; int samples; } aa; static int aa_auto, simple;
static const char aakey[] = "Software\\LEGO Chess", aaname[] = "HD Samples";
static void aa_choose(const D3DADAPTER_IDENTIFIER9 *id, int soft) {
    const char *e = getenv("LEGOCHESS_HD_AA"); HKEY k; DWORD n = sizeof aa, t; struct { DWORD v, c, w, h; int s; } old;
    aa_auto = 0;
    if (e && *e) { aa.samples = atoi(e); return; }
    if (aa.vendor == id->VendorId && aa.card == id->DeviceId && aa.w == (DWORD)ww && aa.h == (DWORD)wh) { aa_auto = 1; return; }
    aa.vendor = id->VendorId; aa.card = id->DeviceId; aa.w = ww; aa.h = wh;
    aa.samples = soft ? 0 : id->VendorId == 0x8086 ? 4 : 8;
    if (!RegOpenKeyExA(HKEY_CURRENT_USER, aakey, 0, KEY_READ, &k)) {
        if (!RegQueryValueExA(k, aaname, 0, &t, (BYTE *)&old, &n) && n == sizeof old && !memcmp(&old, &aa, 16) && old.s >= 0 && old.s <= 8) aa.samples = old.s;
        RegCloseKey(k);
    }
    simple = soft;
    aa_auto = 1;
}
static void aa_watch(double shown, double frame) { /* milliseconds in f_flip, and from picture to picture */
    static double sum, sumf; static int n, slow, crawl; static double wait; HKEY k;
    if (!aa_auto || simple || lost || resized) return;
    if (GetForegroundWindow() != wnd) { n = crawl = 0; sum = sumf = 0; return; }     /* hidden windows are slowed down */
    if (shown < 100) crawl = 0, wait = 0;
    else if (++crawl, (wait += shown) > 2000 && crawl >= 3) {
        simple = lost = 1; say("far too slow, now without antialiasing and sharpening"); return;
    }
    if (aa.samples < 2) return;
    if (frame > 500) { n = 0; sum = sumf = 0; return; }              /* loading */
    sum += shown; sumf += frame;
    if (++n < 60) return;
    slow = sumf / n > 33.3 && sum / n > 20 ? slow + 1 : 0;
    n = 0; sum = sumf = 0;
    if (slow < 3) return;
    aa.samples = aa.samples > 2 ? aa.samples / 2 : 0;
    slow = 0; lost = 1;                                              /* recover() makes new surfaces */
    say("too slow, now %d samples", aa.samples);
    if (!RegCreateKeyExA(HKEY_CURRENT_USER, aakey, 0, 0, 0, KEY_WRITE, 0, &k, 0)) {
        RegSetValueExA(k, aaname, 0, REG_BINARY, (const BYTE *)&aa, sizeof aa); RegCloseKey(k);
    }
}

/* ---- device ---------------------------------------------------------------- */
static void free_targets(void) {
    if (dev) { IDirect3DDevice9_SetTexture(dev, 0, NULL); IDirect3DDevice9_SetDepthStencilSurface(dev, NULL); }
    REL(rt); REL(zb); REL(film); filmw = 0;
}
static int make_targets(void) {
    static const D3DFORMAT zf[] = { D3DFMT_D24X8, D3DFMT_D24S8, D3DFMT_D16 };
    int n = simple ? 0 : aa.samples, i; IDirect3DSurface9 *bb;
    for (;; n = n > 1 ? n / 2 : 0) {
        D3DMULTISAMPLE_TYPE t = n > 1 ? (D3DMULTISAMPLE_TYPE)n : D3DMULTISAMPLE_NONE;
        if (t && FAILED(IDirect3D9_CheckDeviceMultiSampleType(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, TRUE, t, NULL))) continue;
        if (SUCCEEDED(IDirect3DDevice9_CreateRenderTarget(dev, pw, ph, D3DFMT_X8R8G8B8, t, 0, FALSE, &rt, NULL))) {
            for (i = 0; i < 3 && !zb; i++) {
                if (FAILED(IDirect3D9_CheckDeviceFormat(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE, zf[i]))) continue;
                IDirect3DDevice9_CreateDepthStencilSurface(dev, pw, ph, zf[i], t, 0, TRUE, &zb, NULL);
            }
            if (zb) break;
        }
        REL(rt);
        if (!t) return 0;
    }
    say("picture %dx%d at %d,%d in %dx%d, %d samples", pw, ph, px, py, ww, wh, n);
    if (SUCCEEDED(IDirect3DDevice9_GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) {
        IDirect3DDevice9_ColorFill(dev, bb, NULL, 0); REL(bb);
    }
    IDirect3DDevice9_SetRenderTarget(dev, 0, rt); IDirect3DDevice9_SetDepthStencilSurface(dev, zb);
    IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0, 1, 0);
    IDirect3DDevice9_SetFVF(dev, FVF);
    RS(D3DRS_LIGHTING, FALSE); RS(D3DRS_CULLMODE, D3DCULL_NONE); RS(D3DRS_ZENABLE, TRUE);
    RS(D3DRS_ZFUNC, zfunc + 1); RS(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA); RS(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    RS(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL); RS(D3DRS_SPECULARENABLE, FALSE); RS(D3DRS_MULTISAMPLEANTIALIAS, TRUE);
    SS(D3DSAMP_MAXANISOTROPY, aniso);
    TS(D3DTSS_COLORARG1, D3DTA_TEXTURE); TS(D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    TS(D3DTSS_ALPHAARG1, D3DTA_TEXTURE); TS(D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    return 1;
}
static void drop_device(void) {
    int i;
    nv = inscene = 0; free_targets(); REL(ps_mod); REL(ps_decal); REL(ps_cutmod); REL(ps_cutdecal); REL(ps_alpha); REL(ps_cutalpha);
    for (i = 0; i < MAXTEX; i++) { REL(slots[i].t[0]); REL(slots[i].t[1]); }
    REL(dev);
}
static void close_device(void) {
    drop_device();
    if (oldproc && wnd) {
        if ((WNDPROC)GetWindowLongA(wnd, GWL_WNDPROC) == proc) SetWindowLongA(wnd, GWL_WNDPROC, (LONG)oldproc);
        oldproc = NULL; ClipCursor(NULL);
    }
}
static UINT adapter(void) { /* the graphics card of the game's monitor */
    HMONITOR m = MonitorFromWindow(wnd, MONITOR_DEFAULTTOPRIMARY); UINT i, n = IDirect3D9_GetAdapterCount(d3d);
    for (i = 0; i < n; i++) if (IDirect3D9_GetAdapterMonitor(d3d, i) == m) return i;
    return 0;
}
static const char *make_device(void) { /* returns NULL or what went wrong */
    static char err[80]; D3DCAPS9 caps; D3DADAPTER_IDENTIFIER9 id; HRESULT h; UINT ad;
    if (!d3d && !(d3d = create9(D3D_SDK_VERSION))) return "Direct3D 9 does not start";
    ad = adapter();
    memset(&pp, 0, sizeof pp);
    pp.BackBufferWidth = ww; pp.BackBufferHeight = wh; pp.BackBufferFormat = D3DFMT_X8R8G8B8; pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_COPY; pp.hDeviceWindow = wnd; pp.Windowed = TRUE;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    h = IDirect3D9_CreateDevice(d3d, ad, D3DDEVTYPE_HAL, wnd, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &dev);
    if (FAILED(h)) h = IDirect3D9_CreateDevice(d3d, ad, D3DDEVTYPE_HAL, wnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &dev);
    if (FAILED(h)) { dev = NULL; sprintf(err, "no Direct3D device (%08lx)", h); return err; }
    IDirect3DDevice9_GetDeviceCaps(dev, &caps);
    if (SUCCEEDED(IDirect3D9_GetAdapterIdentifier(d3d, ad, 0, &id))) {
        int soft = id.VendorId == 0x1414 || strstr(id.Description, "llvmpipe") || strstr(id.Description, "Basic Render");
        say("graphics card: %s, driver %s, %s", id.Description, id.Driver, soft ? "software" : "hardware");
        if (soft) { no_extras = 1; hd_close(); }    /* large pictures are too much for a software renderer */
        if (ww > 320) aa_choose(&id, soft); else aa.samples = 4;    /* 320: only the start-up test */
    }
    aniso = !simple && caps.TextureFilterCaps & D3DPTFILTERCAPS_MINFANISOTROPIC ? min(caps.MaxAnisotropy, 8) : 1;
    if (!simple && caps.PixelShaderVersion >= D3DPS_VERSION(2, 0) && !getenv("LEGOCHESS_HD_PLAIN")) {
        IDirect3DDevice9_CreatePixelShader(dev, (const DWORD *)g_mod, &ps_mod);
        IDirect3DDevice9_CreatePixelShader(dev, (const DWORD *)g_decal, &ps_decal);
        IDirect3DDevice9_CreatePixelShader(dev, (const DWORD *)g_cutmod, &ps_cutmod);
        IDirect3DDevice9_CreatePixelShader(dev, (const DWORD *)g_cutdecal, &ps_cutdecal);
        IDirect3DDevice9_CreatePixelShader(dev, (const DWORD *)g_alpha, &ps_alpha);
        IDirect3DDevice9_CreatePixelShader(dev, (const DWORD *)g_cutalpha, &ps_cutalpha);
        if (!ps_mod || !ps_decal || !ps_cutmod || !ps_cutdecal || !ps_alpha || !ps_cutalpha) { REL(ps_mod); REL(ps_decal); REL(ps_cutmod); REL(ps_cutdecal); REL(ps_alpha); REL(ps_cutalpha); }
    }
    if (!make_targets()) return "no drawing surface";
    lost = fails = 0;
    return NULL;
}
/* After the screen was taken away or changed size (monitor, remote desktop, lock screen). */
static int recover(void) {
    const char *why;
    if (resized && !IsIconic(wnd)) {
        if (windowed) { RECT c; GetClientRect(wnd, &c); if (c.right > 0 && c.bottom > 0) { ww = c.right; wh = c.bottom; } }
        else { find_monitor(); SetWindowPos(wnd, NULL, wx0, wy0, ww, wh, SWP_NOZORDER | SWP_NOACTIVATE); }
        place_picture(); pp.BackBufferWidth = ww; pp.BackBufferHeight = wh; resized = 0; lost = 1;
    }
    if (!lost && !rebuild) return 1;
    if (dev && !rebuild && IDirect3DDevice9_TestCooperativeLevel(dev) == D3DERR_DEVICELOST && ++fails < 100) { Sleep(20); return 0; }
    /* Always start again from nothing, never Reset(): under Wine a Reset left the screen black.
     * The game's pictures are kept in slots[].raw. */
    drop_device(); REL(d3d);
    if ((why = make_device())) {
        drop_device(); rebuild = 1;
        if (++fails % 50 == 1) say("still no device: %s", why);
        Sleep(100); return 0;
    }
    say("device made again"); rebuild = 0;
    return 1;
}

/* ---- the plug-in's functions, named by their place in the game's table ----- */
static void __cdecl f_close(void) { close_device(); }
static void __cdecl f_shutdown(void) {
    int i; say("shutdown after %u frames; sharper: %u pictures, %u of %u film pictures", frames, hdused, hdframes, filmframes); hd_close(); close_device();
    for (i = 0; i < MAXTEX; i++) slot_free(i);
    REL(d3d); if (d3dlib) FreeLibrary(d3dlib);
    d3dlib = NULL; if (lg) fclose(lg); lg = NULL;
}
static int __cdecl f_open(int w, int h, int bpp, int usez) {
    Format *f = H.fmts->f; const char *e, *why; float shape;
    static const Format fm[] = {
        /* The game writes pictures with opacity (portraits, buttons) as 4 bits per colour in any case. */
        { 0, 16, { 4, 0xf000, 12 }, { 4, 0xf00, 8 }, { 4, 0xf0, 4 }, { 4, 0xf, 0 } },
        { 0, 16, { 0, 0, 0 }, { 5, 0xf800, 11 }, { 6, 0x7e0, 5 }, { 5, 0x1f, 0 } },
        { 0, 16, { 1, 0x8000, 15 }, { 5, 0x7c00, 10 }, { 5, 0x3e0, 5 }, { 5, 0x1f, 0 } },
        { 1, 8 },
        /* The game writes 24-bit pictures as red, green, blue. */
        { 0, 24, { 0, 0, 0 }, { 8, 0xff, 0 }, { 8, 0xff00, 8 }, { 8, 0xff0000, 16 } },
        { 0, 32, { 8, 0xff000000, 24 }, { 8, 0xff0000, 16 }, { 8, 0xff00, 8 }, { 8, 0xff, 0 } } };
    close_device();
    say("game asks for %dx%dx%d", w, h, bpp); (void)usez;
    wnd = game_window(); windowed = 0;
    find_monitor();
    if ((e = getenv("LEGOCHESS_HD_WINDOW")) && *e) {
        int a = 1280, b = 720; sscanf(e, "%dx%d", &a, &b);
        windowed = 1; ww = a < 480 ? 480 : a; wh = b < 360 ? 360 : b;
    }
    /* The game rounds every corner to whole pixels, so it is told the real size:
     * it reads the size back from its settings and lays out all it draws for it. */
    shape = (float)ww / wh;
    if (!wide_active() || shape < 4 / 3.f) shape = 4 / 3.f; else if (shape > wide_max) shape = wide_max;
    if (ww > wh * shape) { GH = wh; GW = (int)(wh * shape + .5f); } else { GW = ww; GH = (int)(ww / shape + .5f); }
    ((int *)(H.settings + 0x54))[0] = GW; ((int *)(H.settings + 0x54))[1] = GH;
    place_picture();
    oldproc = (WNDPROC)SetWindowLongA(wnd, GWL_WNDPROC, (LONG)proc);
    if (windowed) {
        RECT c = { 0, 0, ww, wh };
        AdjustWindowRect(&c, WS_OVERLAPPEDWINDOW, FALSE);
        /* hidden first: Wine hands a window to the window manager only when it is shown */
        ShowWindow(wnd, SW_HIDE);
        SetWindowLongA(wnd, GWL_EXSTYLE, GetWindowLongA(wnd, GWL_EXSTYLE) & ~WS_EX_TOPMOST);
        SetWindowLongA(wnd, GWL_STYLE, WS_OVERLAPPEDWINDOW);
        SetWindowPos(wnd, HWND_NOTOPMOST, wx0 + 40, wy0 + 40, c.right - c.left, c.bottom - c.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        SetForegroundWindow(wnd);
        GetClientRect(wnd, &c); ww = c.right; wh = c.bottom; place_picture();
    } else {
        SetWindowLongA(wnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(wnd, NULL, wx0, wy0, ww, wh, SWP_NOZORDER | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    }
    say("%s %dx%d at %d,%d; the game draws %dx%d, %s", windowed ? "window" : "monitor", ww, wh, wx0, wy0, GW, GH, wide_active() ? "wide view" : "4:3 view");
    resized = rebuild = 0;
    if ((why = make_device())) {
        say("cannot open: %s", why); close_device();
        MessageBoxA(NULL, "LEGO Chess could not start its high-definition picture.\nPlease start the game with LEGOCHESS_HD=0.", "LEGO Chess", MB_ICONERROR);
        ExitProcess(1);
    }
    H.fmts->n = sizeof fm / sizeof *fm; memcpy(f, fm, sizeof fm);
    handle = bound = -1; mode = 0;
    return 1;
}
static int __cdecl f_upload(Tex *t, int i) {
    Slot *s;
    if (t->invram || i < 0 || i >= MAXTEX) return 0;
    if (nv && cur.handle == i) flush();
    s = &slots[i];
    if (!s->used || s->w != t->w || s->h != t->h) {
        DWORD pal[256]; memcpy(pal, s->pal, sizeof pal); slot_free(i); memcpy(s->pal, pal, sizeof pal);
        if (!(s->raw = malloc(t->pitch * t->h))) return 0;
    } else if (s->pitch != t->pitch) {
        free(s->raw); if (!(s->raw = malloc(t->pitch * t->h))) { slot_free(i); return 0; }
    }
    s->used = 1; s->w = t->w; s->h = t->h; s->f = t->f; s->pitch = t->pitch;
    if (t->palette) memcpy(s->pal, t->palette, sizeof s->pal);
    memcpy(s->raw, t->bits, t->pitch * t->h); s->dirty[0] = s->dirty[1] = 1;
    t->invram = 1;
    if (trace) say("upload %d %dx%d bpp %d a%d key %d pal %p", i, t->w, t->h, t->f.bpp, t->f.a.bits, keys[i].on, t->palette);
    return 1;
}
static int __cdecl f_unload(Tex *t) { if (!t->loaded) return 0; flush(); return 1; }
static int __cdecl f_destroy(Tex *t) {
    flush();
    if (t->slot >= 0 && t->slot < MAXTEX) { slot_free(t->slot); keys[t->slot].on = 0; }
    free(t->palette); t->palette = NULL;
    return 1;
}
static void clear(const int *r, const BYTE *rgb, DWORD what) {
    D3DRECT d; if (!dev) return; flush();
    if (r) {
        d.x1 = (LONG)(r[0] * sx + .5f); d.y1 = (LONG)(r[1] * sy + .5f);
        d.x2 = (LONG)(r[2] * sx + .5f); d.y2 = (LONG)(r[3] * sy + .5f);
        if (r[2] >= GW - 1) d.x2 = pw;
        if (r[3] >= GH - 1) d.y2 = ph;
    }
    IDirect3DDevice9_Clear(dev, r ? 1 : 0, r ? &d : NULL, what, rgb ? D3DCOLOR_XRGB(rgb[0], rgb[1], rgb[2]) : 0, 1, 0);
}
static void __cdecl f_clearview(void *view, BYTE *rgb) { int r[4]; H.viewrect(view, r); clear(r, rgb, D3DCLEAR_TARGET); }
static void __cdecl f_clear(BYTE *rgb) { clear(NULL, rgb, D3DCLEAR_TARGET); }
static void __cdecl f_clearz(int *r) { clear(r, NULL, D3DCLEAR_ZBUFFER); }
static void __cdecl f_flip(void) {
    IDirect3DSurface9 *bb; RECT d; HRESULT r; static int test = -1;
    if (test < 0) test = getenv("LEGOCHESS_HD_TESTLOSS") ? atoi(getenv("LEGOCHESS_HD_TESTLOSS")) : 0;
    double t0 = now(); static double tend; static unsigned tr0; int scene;
    flush(); scene = tris - tr0 > 500;
    if (inscene) { IDirect3DDevice9_EndScene(dev); inscene = 0; }
    if (test && frames % test == test - 1) { rebuild = 1; frames++; say("test: device thrown away"); }
    if ((lost || resized || rebuild) && !recover()) return;
    if (!dev) return;
    if (fps) { /* wait for the card, to see its share */
        IDirect3DQuery9 *q; double t = now();
        if (SUCCEEDED(IDirect3DDevice9_CreateQuery(dev, D3DQUERYTYPE_EVENT, &q))) {
            IDirect3DQuery9_Issue(q, D3DISSUE_END);
            while (IDirect3DQuery9_GetData(q, NULL, 0, D3DGETDATA_FLUSH) == S_FALSE) SwitchToThread();
            REL(q);
        }
        t_gpu += now() - t; t = now(); t_show -= t;
    }
    d.left = px; d.top = py; d.right = px + pw; d.bottom = py + ph;
    if (SUCCEEDED(IDirect3DDevice9_GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) {
        IDirect3DDevice9_StretchRect(dev, rt, NULL, bb, &d, D3DTEXF_NONE); REL(bb);
    }
    /* LEGOCHESS_HD_FPS=10 shows only every tenth picture, to measure drawing without showing */
    r = fps > 1 && frames % fps ? D3D_OK : IDirect3DDevice9_Present(dev, NULL, NULL, NULL, NULL);
    if (FAILED(r)) lost = 1;
    if (fps) t_show += now();
    if (++frames % 100 == 0 && fps) {
        double t = now(), all = (t - t_last) / 100;
        say("frame %u: %.1f per second; %.1f ms a frame = game %.1f + our calls %.1f + graphics card %.1f + showing %.1f; %u triangles in %u batches", frames,
            1000 / all, all, all - (t_sub + t_gpu + t_show) / 100, t_sub / 100, t_gpu / 100, t_show / 100, tris / 100, batches / 100);
        t_last = t; t_sub = t_gpu = t_show = 0; tris = batches = 0;
    }
    { double t = now(); if (scene) aa_watch(t - t0, t - tend); tend = t; tr0 = tris; }
}
static int __cdecl f_palette(Tex *t, DWORD *p) {
    int i; if (t->f.bpp != 8) return 0;
    flush();
    if (!t->palette && !(t->palette = malloc(1024))) return 0;
    for (i = 0; i < 256; i++) ((DWORD *)t->palette)[i] = p[i] & 0xffffff;
    if (t->slot >= 0 && t->slot < MAXTEX) {
        memcpy(slots[t->slot].pal, t->palette, 1024); slots[t->slot].dirty[0] = slots[t->slot].dirty[1] = 1;
    }
    return 1;
}
static int __cdecl f_state(int what, int on) {
    if (what & 4) persp = !!on;
    if (what & 0x200) filter = !!on;
    return 1;
}
static int __cdecl f_setkey(Tex *t, DWORD key) {
    t->key = key;
    if (t->slot >= 0 && t->slot < MAXTEX) {
        if (nv && cur.handle == t->slot) flush();
        keys[t->slot].key = key; keys[t->slot].on = 1; slots[t->slot].dirty[1] = 1;
    }
    return 1;
}
static DWORD __cdecl f_pixel(Tex *t, const BYTE *c) {
    const Format *f = &t->f; int i;
    if (!f->r.bits) {
        const DWORD *p = t->palette; DWORD want = c[0] << 16 | c[1] << 8 | c[2];
        for (i = 0; p && i < 256; i++) if (p[i] == want) return i;
        return 256;
    }
    return c[0] >> (8 - f->r.bits) << f->r.shift | c[1] >> (8 - f->g.bits) << f->g.shift | c[2] >> (8 - f->b.bits) << f->b.shift;
}
static int __cdecl f_create(Tex *t) {
    if (t->slot < 0 || t->slot >= MAXTEX) return 0;
    slot_free(t->slot); keys[t->slot].on = 0; return 1;
}
/* No flush here: put_fan() sees whether anything really changed. */
static void __cdecl f_mode(int m) { mode = m; handle = m & 4 ? -1 : bound; }
static void __cdecl f_bind(int i) { bound = handle = i; }
static int __cdecl f_begin(void) { nv = 0; begin(); return 1; }
static int __cdecl f_end(void) { flush(); if (inscene) { IDirect3DDevice9_EndScene(dev); inscene = 0; } return 0; }

#define FAN 64
static void fan(Fan *p, DWORD or) {
    Vert f[FAN]; int i, n = p->n < FAN ? p->n : FAN;
    for (i = 0; i < n; i++) vert(&f[i], p->v[i].x, p->v[i].y, p->v[i].rhw, p->v[i].u, p->v[i].v, p->v[i].c | or);
    put_fan(f, n);
}
static void __cdecl f_fan(Fan *p) { fan(p, 0); }
static void __cdecl f_fanwhite(Fan *p) { fan(p, 0xffffff); }
typedef struct { GVert *v; DWORD c; } VC;
static void __cdecl f_tri(struct { float *uv; VC v[3]; } *p) {
    Vert f[3]; int i;
    for (i = 0; i < 3; i++) vert(&f[i], p->v[i].v->x, p->v[i].v->y, p->v[i].v->rhw, p->uv[2 * i], p->uv[2 * i + 1], p->v[i].c);
    put_fan(f, 3);
}
static void __cdecl f_poly(struct { int n; float *uv; VC v[1]; } *p) {
    Vert f[FAN]; int i, n = p->n < FAN ? p->n : FAN;
    for (i = 0; i < n; i++) vert(&f[i], p->v[i].v->x, p->v[i].v->y, p->v[i].v->rhw, p->uv[2 * i], p->uv[2 * i + 1], p->v[i].c);
    put_fan(f, n);
}
static void __cdecl f_triflat(struct { float *uv; DWORD c; GVert *v[3]; } *p) {
    Vert f[3]; int i;
    for (i = 0; i < 3; i++) vert(&f[i], p->v[i]->x, p->v[i]->y, p->v[i]->rhw, p->uv[2 * i], p->uv[2 * i + 1], p->c);
    put_fan(f, 3);
}
typedef struct { float x, y, rhw; int clip; DWORD c; } MVert;
static void __cdecl f_mesh(struct { int type, x, n; int *idx; MVert *v; } *p) {
    int i, k;
    for (i = 0; i < p->n; i++) {
        const MVert *v[3]; int all = 15, any = 0;
        for (k = 0; k < 3; k++) { v[k] = &p->v[p->idx[3 * i + k]]; all &= v[k]->clip; any |= ~v[k]->clip & 15; }
        if (p->type == 0 || !any) {
            Vert f[3];
            for (k = 0; k < 3; k++) vert(&f[k], v[k]->x, v[k]->y, v[k]->rhw, 0, 0, v[k]->c);
            put_fan(f, 3);
        } else {
            GVert g[4]; Fan q = { 3, g }, *c; memset(g, 0, sizeof g);
            for (k = 0; k < 3; k++) { memcpy(&g[k], v[k], 16); g[k].c = v[k]->c; }
            if ((c = H.clip(&q)) && c->n) fan(c, 0);
        }
        (void)all;
    }
}
static int __cdecl f_modes(void) {
    int n = H.modes->n; if (n >= 48) return 0;
    strcpy(H.modes->m[n].name, "640x480x16"); H.modes->m[n].w = GW; H.modes->m[n].h = GH; H.modes->m[n].bpp = 16; H.modes->n++;
    return 1;
}
static int __cdecl f_select(int i) { H.dev->sel = i; return 1; }
static void __cdecl f_text(int x, int y, const char *s, COLORREF c) { (void)x; (void)y; (void)s; (void)c; }
static int __cdecl f_zfunc(int z) {
    if (z >= 0 && z < 8 && z != zfunc) { flush(); zfunc = z; if (dev) RS(D3DRS_ZFUNC, zfunc + 1); }
    if (dev) clip_mouse();      /* the game has just fenced the mouse in at 640x480 */
    return 1;
}
static int __cdecl f_getzfunc(void) { return zfunc; }
static int __cdecl f_nolock(void *p) { (void)p; return 0; }
static int __cdecl f_zero(void) { return 0; }

/* One film picture, stretched over a part of the screen. */
static int __cdecl f_film(BYTE *movie, BITMAPINFOHEADER *b, int *r) {
    int w = b->biWidth, h = abs(b->biHeight), pitch = (w * b->biBitCount + 31) / 32 * 4, x, y;
    DWORD *pal = (DWORD *)((BYTE *)b + b->biSize), mr = 0x7c00, mg = 0x3e0; BYTE *bits;
    int n = b->biClrUsed ? b->biClrUsed : b->biBitCount <= 8 ? 1 << b->biBitCount : 0;
    D3DLOCKED_RECT k; Vert v[4]; const uint32_t *sharp; int sw, sh; (void)movie;
    if (!dev || lost) return 1;
    filmframes++; if ((sharp = hd_film(b, &sw, &sh))) { w = sw; h = sh; hdframes++; }
    if (b->biCompression == BI_BITFIELDS) { mr = pal[0]; mg = pal[1]; if (b->biSize == 40) n += 3; }
    else if (b->biCompression != BI_RGB) { say("film picture in format %08lx", b->biCompression); return 1; }
    bits = (BYTE *)(pal + n);
    if (!film || filmw != w || filmh != h) {
        REL(film);
        if (FAILED(IDirect3DDevice9_CreateTexture(dev, w, h, 1, D3DUSAGE_DYNAMIC, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &film, NULL))) { film = NULL; return 1; }
        filmw = w; filmh = h; say("film %dx%d, %d bits, to %d,%d-%d,%d", w, h, b->biBitCount, r[0], r[1], r[2], r[3]);
    }
    if (FAILED(IDirect3DTexture9_LockRect(film, 0, &k, NULL, D3DLOCK_DISCARD))) return 1;
    if (sharp) for (y = 0; y < h; y++) memcpy((BYTE *)k.pBits + y * k.Pitch, sharp + y * w, w * 4);
    else for (y = 0; y < h; y++) {
        const BYTE *s = bits + pitch * (b->biHeight > 0 ? h - 1 - y : y); DWORD *d = (DWORD *)((BYTE *)k.pBits + y * k.Pitch);
        for (x = 0; x < w; x++) switch (b->biBitCount) {
        case 8: d[x] = pal[s[x]]; break;
        case 16: { DWORD c = ((const WORD *)s)[x];
            d[x] = mr == 0xf800 ? widen(c >> 11, 5) << 16 | widen(c >> 5, 6) << 8 | widen(c, 5)
                                : widen(c >> 10, 5) << 16 | widen(c >> 5, 5) << 8 | widen(c, 5); (void)mg; break; }
        case 24: d[x] = s[3 * x] | s[3 * x + 1] << 8 | s[3 * x + 2] << 16; break;
        case 32: d[x] = ((const DWORD *)s)[x]; break;
        }
    }
    IDirect3DTexture9_UnlockRect(film, 0);
    flush();
    for (x = 0; x < 4; x++) {
        /* The game puts films in a small box in the middle; here they fill the screen in their own shape. */
        int R = x == 1 || x == 2, B = x >= 2; float fw = r[2] - r[0], fh = r[3] - r[1], k = min(GW / fw, GH / fh);
        vert(&v[x], GW / 2.f + (R ? k : -k) * fw / 2, GH / 2.f + (B ? k : -k) * fh / 2, 1, R, B, ~0u); v[x].z = 0;
    }
    begin();
    wrapmode = 0; cur.mode = 0; cur.handle = cur.bound = -1; cur.filter = cur.flat = 1; apply_state();
    combine(D3DTOP_SELECTARG1, D3DTOP_SELECTARG2);
    IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)film);
    if (ps_decal) {
        float c[4] = { (float)w, (float)h, 1.f / w, 1.f / h };
        IDirect3DDevice9_SetPixelShaderConstantF(dev, 0, c, 1); IDirect3DDevice9_SetPixelShader(dev, ps_decal);
    }
    RS(D3DRS_ZENABLE, FALSE);
    IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLEFAN, 2, v, sizeof *v);
    RS(D3DRS_ZENABLE, TRUE);
    IDirect3DDevice9_EndScene(dev); inscene = 0;
    return 1;
}

/* The game's film player waits for the time of the next frame. It counts the milliseconds since the computer was
 * started in a signed 32-bit number, so after 24.8 days its clock stands still and the first film hangs for ever.
 * 0x4824cc says which clock it uses: 0 = not chosen yet, 1 = GetTickCount, 2 = the counter with the fault. Choosing 1,
 * which the player has for old computers, avoids that; it only looks at differences, so the clock may also wrap. */
static int film_clock(void) {
    static const BYTE ask[9] = { 0xa1, 0xcc, 0x24, 0x48, 0x00, 0x85, 0xc0, 0x75, 0x35 };  /* mov eax,[4824cc]; test eax,eax; jne */
    static const BYTE tick[6] = { 0xff, 0x15, 0x40, 0x41, 0x47, 0x00 };                   /* call [GetTickCount] */
    if (memcmp((void *)0x4483c3, ask, 9) || memcmp((void *)0x448423, tick, 6)) return 0;
    *(volatile int *)0x4824cc = 1;
    return 1;
}
/* The game plays some films, the very first among them, without reading its messages: a key or a click then makes
 * Windows call it "not responding" and offer to close it. 0x40bde0 plays every film and hands its own second argument
 * on, which says whether to read messages and let the space bar skip the film. It now always says yes. */
static int film_keys(void) {
    static const BYTE was[15] = { 0x8b, 0x84, 0x24, 0x9c, 0, 0, 0, 0x8b, 0x15, 0x48, 0xe7, 0x51, 0, 0x83, 0xc4 };   /* mov eax,[esp+9c]; ... */
    static const BYTE yes[7] = { 0xb8, 1, 0, 0, 0, 0x90, 0x90 };                                                   /* mov eax,1 */
    static const BYTE reads[6] = { 0x8b, 0x44, 0x24, 0x5c, 0x85, 0xc0 };          /* where the film player looks at it */
    void *at = (void *)0x40bed9; DWORD p;
    if (memcmp(at, was, 15) || memcmp((void *)0x4482fa, reads, 6) || !VirtualProtect(at, 7, PAGE_EXECUTE_READWRITE, &p)) return 0;
    memcpy(at, yes, 7); VirtualProtect(at, 7, p, &p); FlushInstructionCache(GetCurrentProcess(), at, 7);
    return 1;
}
/* wide.c compares every byte it expects before it changes anything in the running game. */
static void change_game(void) {
    DWORD *call = (DWORD *)0x454d0f, before = 0; int game = 0, clock, keys;
    const BYTE *b = (const BYTE *)GetModuleHandleA(NULL);
    if (b == (const BYTE *)0x400000) game = ((const IMAGE_NT_HEADERS *)(b + ((const IMAGE_DOS_HEADER *)b)->e_lfanew))->OptionalHeader.SizeOfImage >= 0xd0000;
    if (!game) return;                              /* hdmode.exe looks in too */
    before = *call; clock = film_clock(); keys = film_keys(); wide_install(); click_install();
    say("crash repair: %s; wide view: %s; quick clicks: %s; film clock: %s; keys in films: %s", *call != before ? "on" : before == 0x466870 - 0x454d13 ? "failed" : "not this version of the game, nothing changed",
        wide_active() ? "on" : getenv("LEGOCHESS_NOWIDE") ? "switched off" : "not possible, nothing changed",
        click_active() ? "on" : getenv("LEGOCHESS_NOCLICKFIX") ? "switched off" : "not possible, nothing changed",
        clock ? "on" : "not possible, nothing changed", keys ? "on" : "not possible, nothing changed");
}
static const char *try_out(void) { /* the real thing on a hidden window, so that a failure is seen in time */
    const char *why; IDirect3DSurface9 *bb = NULL;
    wnd = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 320, 240, NULL, NULL, NULL, NULL);
    if (!wnd) return "no window";
    if (getenv("LEGOCHESS_HD_TESTFAIL")) { DestroyWindow(wnd); wnd = NULL; return "test of a failure"; }
    ww = pw = 320; wh = ph = 240; px = py = 0; GW = 640; GH = 480; sx = sy = .5f;
    why = make_device();
    if (!why) {
        begin();
        if (!inscene || FAILED(IDirect3DDevice9_GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) why = "drawing does not work";
        if (inscene) { IDirect3DDevice9_EndScene(dev); inscene = 0; }
        if (!why && FAILED(IDirect3DDevice9_StretchRect(dev, rt, NULL, bb, NULL, D3DTEXF_NONE))) why = "copying the picture does not work";
        REL(bb);
    }
    drop_device(); DestroyWindow(wnd); wnd = NULL;
    return why;
}
int __cdecl KLIB_OpenGL_HookDll(const Host *h) {
    const char *e = getenv("LEGOCHESS_HD_LOG"), *why = NULL; void **t; int me, i; Device *d; Rend *r;
    lg = fopen(e && *e ? e : "hd.log", "w");
    trace = getenv("LEGOCHESS_HD_TRACE") != NULL; fps = getenv("LEGOCHESS_HD_FPS") ? atoi(getenv("LEGOCHESS_HD_FPS")) : 0;
    if ((e = getenv("LEGOCHESS_HD")) && *e == '0') { why = "switched off with LEGOCHESS_HD=0"; goto no; }
    if (!(d3dlib = LoadLibraryA("d3d9.dll")) || !(create9 = (void *)GetProcAddress(d3dlib, "Direct3DCreate9"))) { why = "no Direct3D 9"; goto no; }
    H = *h; me = H.driver;
    if (H.dev->n >= 8 || H.rend->n >= 16) { why = "the game's lists are full"; goto no; }
    if ((why = try_out())) goto no;
    { HDC dc = GetDC(NULL); int real = GetDeviceCaps(dc, 118 /* DESKTOPHORZRES */), seen = GetDeviceCaps(dc, HORZRES); ReleaseDC(NULL, dc);
      if (real != seen) say("display scaling is on: Windows enlarges %d to %d. Start with __COMPAT_LAYER=HighDpiAware for a sharp picture", seen, real); }
    t = (void **)H.drivers[0] + 45 * me;
    t[0] = f_shutdown; t[1] = f_open; t[2] = f_close; t[3] = f_upload; t[4] = f_unload; t[5] = f_destroy;
    t[6] = f_clearview; t[7] = f_clear; t[8] = f_flip; t[9] = f_palette; t[10] = f_state; t[11] = f_clearz;
    t[12] = f_setkey; t[13] = t[15] = f_pixel; t[14] = f_create; t[16] = f_mode; t[17] = NULL; t[18] = f_bind;
    t[19] = f_begin; t[20] = f_end;
    for (i = 21; i <= 28; i++) t[i] = f_fan;
    t[25] = t[26] = f_fanwhite; t[29] = f_tri; t[30] = f_poly; t[31] = f_triflat; t[32] = f_modes; t[33] = f_select;
    t[34] = f_text; t[35] = f_film; t[36] = f_zfunc; t[37] = f_getzfunc; t[38] = t[39] = f_nolock; t[40] = NULL;
    t[42] = f_zero; t[43] = f_mesh;
    d = &H.dev->d[H.dev->n]; memset(d, 0, sizeof *d);
    strcpy(d->name, "LEGO Chess HD"); d->flags = 2 | 4;  /* films in 24 bits */
    d->prio = 100;                                        /* above the original's 30 */
    r = &H.rend->r[H.rend->n]; memset(r, 0, sizeof *r);
    strcpy(r->name, "HD (Direct3D 9)"); r->flags = 0x2fe; r->depths = 2; r->device = H.dev->n; r->driver = me;
    H.dev->n++; H.rend->n++;
    if (!no_extras) hd_open(NULL);
    change_game();                                        /* last: from here on this DLL must stay loaded */
    say("ready");
    return 1;
no: say("not used: %s. The game takes its own DirectX plug-in.", why);
    REL(d3d); if (d3dlib) FreeLibrary(d3dlib);
    d3dlib = NULL;
    /* The repair of the game's own memory bug (see wide.c) is wanted with the original plug-in
     * too, so this DLL stays loaded although the game is about to let go of it. */
    { HMODULE m; if (GetModuleHandleExA(1 /* PIN */ | 4 /* FROM_ADDRESS */, (const char *)proc, &m)) change_game(); }
    if (lg) fclose(lg);
    lg = NULL; return 0;
}
