/* hdmode.c - picks LEGO Chess's screen mode before the game starts.

     hdmode.exe        largest 4:3 mode this screen offers (a mode the player chose in /video is kept)
     hdmode.exe off    forget all choices, and how fast this graphics card was

   Put it in the game's folder. Build: zig cc -target x86-windows-gnu -O2 -s -o hdmode.exe hdmode.c -ladvapi32 -luser32

   The game reads four values from HKCU\Software\LEGO Chess at each start. If one is missing, or a saved driver or
   renderer name is unknown, it opens 640x480x16. It does not check that the screen has the saved mode, and a mode the
   screen lacks ends in a black screen. So this program asks the game's own DirectX plug-in for the names and modes:
   they are then the ones the game will see, on Wine and on Windows. If that fails, it removes the saved values.

   Our own renderer (KLIB_OpenGL_PlugIn.dll) needs no saved values: without them the game takes the plug-in with the
   highest priority, which is ours. So if that renderer says it can start, this program only removes what it saved
   itself; if it cannot, the original plug-in gets the mode above. A choice the player made in /video always stays. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define KEY "Software\\LEGO Chess"
#define MAXW 2048               /* widest surface older Direct3D versions accept */
enum { DRIVERS, DEVICES, SETTINGS, MODE, OURS, NVAL };
static const char *const names[NVAL] = { "Video Drivers", "Video Devices", "Video Settings", "Video Mode", "HD Auto" };
static const DWORD sizes[NVAL] = { 0x248, 0x508, 0xc, 0x20, 0xc };
typedef struct { BYTE data[0x508]; DWORD size, type; int there; } Value;
static Value old[NVAL];
static HKEY key;

/* The lists the game hands to a plug-in: a count, the current choice, then the entries. */
typedef struct { char name[0x40]; DWORD flags, priority; } Device;
typedef struct { char name[0x40]; DWORD flags, depths; int device, plugin; } Renderer;
typedef struct { char name[20]; int w, h, bpp; } Mode;
static struct { int n, cur; Device e[16]; } devices;
static struct { int n, cur; Renderer e[32]; } renderers;
static struct { int n; Mode e[64]; int spare[8]; } modes;
static DWORD textures[1024], table[8 * 45], window_info[64], formats[1024], settings[256];
static int __cdecl nothing(void) { return 0; }

static int hook_plugin(const char *dll, const char *entry) {
    void *host[15];
    int i;
    HMODULE m = LoadLibraryA(dll);
    int (__cdecl *hook)(void **) = m ? (void *)GetProcAddress(m, entry) : 0;
    if (!hook) return 0;
    for (i = 0; i < 15; i++) host[i] = (void *)nothing;
    host[0] = textures; host[1] = table; host[2] = window_info; host[3] = 0; host[4] = &devices;
    host[5] = &modes; host[6] = formats; host[7] = settings; host[8] = &renderers;
    devices.n = renderers.n = modes.n = 0;
    return hook(host) && devices.n > 0;
}

static int ask_plugin(void) {
    if (!hook_plugin("KLIB_DirectX_PlugIn.dll", "KLIB_DirectX_HookDll")) return 0;
    if (!((int (__cdecl *)(int))table[0x84 / 4])(0)) return 0;
    modes.n = 0;
    ((void (__cdecl *)(void))table[0x80 / 4])();
    return modes.n > 0;
}

static int offered(int w, int h, int bpp) {
    int i;
    for (i = 0; i < modes.n; i++) if (modes.e[i].w == w && modes.e[i].h == h && modes.e[i].bpp == bpp) return 1;
    return 0;
}

/* A choice for another plug-in (software): the plug-in list above does not apply, so ask Windows. */
static int screen_has(int w, int h, int bpp) {
    DEVMODEA d; int i;
    memset(&d, 0, sizeof d); d.dmSize = sizeof d;
    for (i = 0; EnumDisplaySettingsA(0, i, &d); i++)
        if ((int)d.dmPelsWidth == w && (int)d.dmPelsHeight == h && (int)d.dmBitsPerPel == bpp) return 1;
    return 0;
}

static void read_old(void) {
    int i;
    for (i = 0; i < NVAL; i++) {
        old[i].size = sizeof old[i].data;
        old[i].there = RegQueryValueExA(key, names[i], 0, &old[i].type, old[i].data, &old[i].size) == ERROR_SUCCESS;
    }
}
static int put(int i, const void *p) { return RegSetValueExA(key, names[i], 0, REG_BINARY, p, sizes[i]) == ERROR_SUCCESS; }
static int drop(int i) { LONG r = RegDeleteValueA(key, names[i]); return r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND; }
static int give_up(void) {
    int i;
    for (i = 0; i < NVAL; i++)
        if (old[i].there) RegSetValueExA(key, names[i], 0, old[i].type, old[i].data, old[i].size); else drop(i);
    printf("Screen mode: could not be saved, nothing changed\n");
    return 1;
}
static int standard(const char *why) {
    int i, ok = 1;
    for (i = NVAL - 1; i >= 0; i--) ok &= drop(i);
    if (!ok) return give_up();
    printf("Screen mode: 640x480 (%s)\n", why);
    return 0;
}

static int standard_for_own(void) {
    int i, ok = 1;
    for (i = NVAL - 1; i >= 0; i--) ok &= drop(i);
    if (!ok) return give_up();
    printf("Screen mode: high-definition renderer, size of the monitor\n");
    return 0;
}

/* The player's own choice: all four values as the game writes them, not written by us. */
static int players_choice(int *w, int *h, int *bpp) {
    int i;
    for (i = 0; i < OURS; i++) if (!old[i].there || old[i].size != sizes[i]) return 0;
    memcpy(w, old[MODE].data + 20, 4); memcpy(h, old[MODE].data + 24, 4); memcpy(bpp, old[MODE].data + 28, 4);
    return !(old[OURS].there && old[OURS].size == 12 && !memcmp(old[OURS].data, old[MODE].data + 20, 12)
             && *(int *)old[DRIVERS].data == 0);
}

static LONG WINAPI crashed(EXCEPTION_POINTERS *e) {
    (void)e;
    ExitProcess(standard("the graphics driver could not be asked"));
    return EXCEPTION_EXECUTE_HANDLER;
}

int main(int argc, char **argv) {
    char dir[MAX_PATH], *slash;
    int i, w, h, bpp, best = -1, ren = -1, asked, own;
    static BYTE drivers[0x248], devs[0x508];
    const DWORD set[3] = { 0, 1, 1 };
    Mode m;

    SetProcessDPIAware();       /* real pixels, also with display scaling */
    setvbuf(stdout, 0, _IONBF, 0);
    if (RegCreateKeyExA(HKEY_CURRENT_USER, KEY, 0, 0, 0, KEY_READ | KEY_WRITE, 0, &key, 0) != ERROR_SUCCESS) {
        printf("Screen mode: could not be saved, nothing changed\n");
        return 1;
    }
    read_old();
    if (argc > 1 && !lstrcmpiA(argv[1], "off")) { RegDeleteValueA(key, "HD Samples"); return standard("standard"); }
    if (argc > 1) { printf("Use: hdmode.exe [off]\n"); return 2; }

    GetModuleFileNameA(0, dir, sizeof dir);
    if ((slash = strrchr(dir, '\\'))) { *slash = 0; SetCurrentDirectoryA(dir); }
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    SetUnhandledExceptionFilter(crashed);
    own = hook_plugin("KLIB_OpenGL_PlugIn.dll", "KLIB_OpenGL_HookDll");   /* it tries itself out here */
    asked = ask_plugin();

    if (players_choice(&w, &h, &bpp)) {
        int cur = *(int *)(old[DRIVERS].data + 4);
        const char *dev = cur >= 0 && cur < 8 ? (char *)old[DRIVERS].data + 8 + cur * sizeof(Device) : "";
        int d3d = asked && !strncmp(dev, devices.e[0].name, 0x40);
        if (d3d ? offered(w, h, bpp) : screen_has(w, h, bpp)) {
            printf("Screen mode: %dx%d (the player's choice)\n", w, h);
            return 0;
        }
    }
    if (own) return standard_for_own();
    if (!asked) return standard("the graphics driver could not be asked");

    for (i = 0; i < modes.n; i++) {
        Mode *q = &modes.e[i];
        if (q->w * 3 != q->h * 4 || q->bpp != 16 || q->w > MAXW) continue;
        if (best < 0 || q->w > modes.e[best].w) best = i;
    }
    /* the same renderer the game takes by itself: the last hardware one of this device */
    for (i = 0; i < renderers.n; i++) if (renderers.e[i].device == 0 && (renderers.e[i].flags & 2)) ren = i;
    if (best < 0 || ren < 0 || modes.e[best].w <= 640) return standard("nothing larger fits this screen");

    /* count 0 makes the game look the two names up instead of comparing whole lists */
    memcpy(drivers + 8, devices.e[0].name, 0x40);
    memcpy(devs + 8, renderers.e[ren].name, 0x40);
    memset(&m, 0, sizeof m);
    m.w = modes.e[best].w; m.h = modes.e[best].h; m.bpp = 16;
    if (!put(OURS, &m.w) || !put(DRIVERS, drivers) || !put(DEVICES, devs) || !put(SETTINGS, set) || !put(MODE, &m))
        return give_up();
    printf("Screen mode: %dx%d (largest 4:3 mode of this screen)\n", m.w, m.h);
    return 0;
}
