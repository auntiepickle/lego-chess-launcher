/* Uses the film codec from the game's disc for this program alone, without
 * registering it on the computer. Windows treats a codec added this way in
 * two ways the codec was not made for (Wine does not):
 *  - it asks for its description before opening it, and the codec crashes;
 *  - it never tells it to load, and then no picture is decoded.
 * So both are done here. MIT licence, see LICENSE. */
#ifndef CODEC_H
#define CODEC_H
typedef LRESULT (CALLBACK *CodecProc)(DWORD_PTR, HDRVR, UINT, LPARAM, LPARAM);
static CodecProc codec_real;

/* Windows may call with a stack that is not lined up for SSE2. */
__attribute__((force_align_arg_pointer))
static LRESULT CALLBACK codec_proc(DWORD_PTR id, HDRVR h, UINT msg, LPARAM a, LPARAM b)
{
    if (msg == ICM_GETINFO && !id) {
        ICINFO i; DWORD n = sizeof i;
        if (!a) return n;
        memset(&i, 0, sizeof i); i.dwSize = sizeof i;
        i.fccType = ICTYPE_VIDEO; i.fccHandler = mmioFOURCC('I','V','5','0');
        if (b < 0) return 0;
        if ((DWORD)b < n) n = (DWORD)b;
        memcpy((void *)a, &i, n);
        return n;
    }
    return codec_real(id, h, msg, a, b);
}
/* Gives what to hand to ICInstall, or NULL. */
static CodecProc codec_ready(HMODULE m)
{
    if (!m || !(codec_real = (CodecProc)(void *)GetProcAddress(m, "DriverProc"))) return NULL;
    codec_real(0, NULL, DRV_LOAD, 0, 0);
    codec_real(0, NULL, DRV_ENABLE, 0, 0);
    return codec_proc;
}
#endif
