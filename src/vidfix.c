/* vidfix.dll - right colours for the small "advisor" portraits under Wine.
 *
 * The portraits are 16-bit Microsoft Video 1 clips. Wine's msvidc32 (11.0 and
 * later, as of December 2026) writes them to 24-bit bitmaps as R,G,B, where
 * Windows bitmaps are B,G,R, so LEGO heads come out cyan. This codec passes
 * everything to Wine's and swaps the two bytes afterwards.
 *
 * It also clears the low 3 bits of each byte. The clips have 5 bits per colour;
 * Windows shifts them up, Wine rounds them up. The game treats exactly
 * 80 80 90 (hex) as see-through, and Wine's 84 84 94 showed as a grey block.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <vfw.h>

static LRESULT (CALLBACK *real)(DWORD_PTR, HDRVR, UINT, LPARAM, LPARAM);

static void fix(const BITMAPINFOHEADER *in, const BITMAPINFOHEADER *out, BYTE *p)
{
    LONG x, y, h, stride;
    if (!in || !out || !p || in->biBitCount != 16 || out->biBitCount != 24) return;
    h = out->biHeight < 0 ? -out->biHeight : out->biHeight; stride = (out->biWidth * 3 + 3) & ~3;
    for (y = 0; y < h; y++, p += stride)
        for (x = 0; x < out->biWidth * 3; x += 3) {
            BYTE t = p[x] & 0xF8; p[x] = p[x + 2] & 0xF8; p[x + 1] &= 0xF8; p[x + 2] = t;
        }
}

__declspec(dllexport) LRESULT CALLBACK DriverProc(DWORD_PTR id, HDRVR h, UINT msg, LPARAM a, LPARAM b)
{
    LRESULT r;
    if (!real) {
        HMODULE m = LoadLibraryA("msvidc32.dll");
        if (!m || !(real = (void *)GetProcAddress(m, "DriverProc"))) return msg == DRV_LOAD ? 0 : ICERR_UNSUPPORTED;
    }
    r = real(id, h, msg, a, b);
    if (r == ICERR_OK && msg == ICM_DECOMPRESS) {
        ICDECOMPRESS *d = (ICDECOMPRESS *)a; fix(d->lpbiInput, d->lpbiOutput, d->lpOutput);
    } else if (r == ICERR_OK && msg == ICM_DECOMPRESSEX) {
        ICDECOMPRESSEX *d = (ICDECOMPRESSEX *)a; fix(d->lpbiSrc, d->lpbiDst, d->lpDst);
    }
    return r;
}
