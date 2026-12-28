/* filmdec.exe film.avi [codec.dll]: writes the frames of a film to its
 * standard output, exactly as the game gets them: 24 bits a pixel, bottom row
 * first. Needs the Indeo codec from the game's disc, which is a Windows DLL, so
 * this is a 32-bit Windows program. On Linux it runs in the game's Wine.
 * Output: "LCF1", width, height, frames, rate, scale (32 bits each), then the
 * frames. MIT licence, see LICENSE. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <vfw.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

static int put(HANDLE o, const void *p, DWORD n) {
    DWORD w; const char *c = p;
    while (n) { if (!WriteFile(o, c, n, &w, NULL) || !w) return 0; c += w; n -= w; }
    return 1;
}
static int fail(const char *s) { fprintf(stderr, "filmdec: %s\n", s); return 1; }
int wmain(int argc, wchar_t **argv) {
    IAVIStream *s; AVISTREAMINFOW i; IGetFrame *g; BITMAPINFOHEADER b = { sizeof b }, *f; DWORD head[6]; LONG k;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (argc < 2) return fail("filmdec film.avi [codec.dll]");
    if (argc > 2 && argv[2][0] && argv[2][0] != '-') {
        HMODULE m = LoadLibraryW(argv[2]); FARPROC p = m ? GetProcAddress(m, "DriverProc") : NULL;
        if (!p || !ICInstall(ICTYPE_VIDEO, mmioFOURCC('I','V','5','0'), (LPARAM)p, NULL, ICINSTALL_FUNCTION)) return fail("the film codec does not load");
    }
    AVIFileInit();
    if (AVIStreamOpenFromFileW(&s, argv[1], streamtypeVIDEO, 0, OF_READ | OF_SHARE_DENY_WRITE, NULL)) return fail("cannot open the film");
    if (AVIStreamInfoW(s, &i, sizeof i)) return fail("cannot read the film");
    b.biWidth = i.rcFrame.right - i.rcFrame.left; b.biHeight = i.rcFrame.bottom - i.rcFrame.top;
    b.biPlanes = 1; b.biBitCount = 24; b.biSizeImage = ((b.biWidth * 3 + 3) & ~3) * b.biHeight;
    if (!(g = AVIStreamGetFrameOpen(s, &b))) return fail("no codec for this film");
    memcpy(head, "LCF1", 4); head[1] = b.biWidth; head[2] = b.biHeight; head[3] = i.dwLength; head[4] = i.dwRate; head[5] = i.dwScale;
    if (!put(out, head, sizeof head)) return 1;
    for (k = 0; k < (LONG)i.dwLength; k++) {
        if (!(f = AVIStreamGetFrame(g, k))) return fail("a frame cannot be decoded");
        if (f->biBitCount != 24 || f->biWidth != b.biWidth || f->biHeight != b.biHeight) return fail("the codec gives another format");
        if (!put(out, (char *)f + f->biSize + f->biClrUsed * 4, b.biSizeImage)) return 1;
    }
    AVIStreamGetFrameClose(g); AVIStreamRelease(s); AVIFileExit();
    return 0;
}
