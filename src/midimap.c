/* midimap.dll - a MIDI mapper for Wine with a synthesiser inside.
 *
 * LEGO Chess plays its music as MIDI. Wine hands MIDI to the Linux sequencer,
 * where on most PCs nothing is listening, so the music would be silent. Wine
 * loads this DLL in place of its own mapper; it plays the notes itself with
 * TinySoundFont and the soundfont named in %LEGOCHESS_SF2%.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <mmddk.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#define TSF_IMPLEMENTATION
#include "third_party/tsf.h"

#define RATE   44100
#define FRAMES 512          /* 11.6 ms a block */
#define BLOCKS 5
#define BASE_DB (-12.0f)

static tsf *synth;
static CRITICAL_SECTION cs;
static HANDLE thread, wake;
static volatile LONG running;
static DWORD volume = 0xffffffff;
static MIDIOPENDESC client; static DWORD client_flags;

static void notify(WORD msg, DWORD_PTR p1)
{
    DriverCallback(client.dwCallback, HIWORD(client_flags), (HDRVR)client.hMidi, msg, client.dwInstance, p1, 0);
}

static DWORD WINAPI player(void *arg)
{
    WAVEFORMATEX wf = {WAVE_FORMAT_PCM, 2, RATE, RATE * 4, 4, 16, 0};
    static short pcm[BLOCKS][FRAMES * 2];
    WAVEHDR h[BLOCKS]; HWAVEOUT out; int i;
    (void)arg;
    if (waveOutOpen(&out, WAVE_MAPPER, &wf, (DWORD_PTR)wake, 0, CALLBACK_EVENT)) return 1;
    memset(h, 0, sizeof h);
    for (i = 0; i < BLOCKS; i++) {
        h[i].lpData = (char *)pcm[i]; h[i].dwBufferLength = sizeof pcm[i];
        waveOutPrepareHeader(out, &h[i], sizeof h[i]); h[i].dwFlags |= WHDR_DONE;
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    while (running) {
        for (i = 0; i < BLOCKS && running; i++) {
            while (running && !(h[i].dwFlags & WHDR_DONE)) WaitForSingleObject(wake, 100);
            if (!running) break;
            EnterCriticalSection(&cs);
            tsf_render_short(synth, pcm[i], FRAMES, 0);
            LeaveCriticalSection(&cs);
            h[i].dwFlags &= ~WHDR_DONE;
            waveOutWrite(out, &h[i], sizeof h[i]);
        }
    }
    waveOutReset(out);
    for (i = 0; i < BLOCKS; i++) waveOutUnprepareHeader(out, &h[i], sizeof h[i]);
    waveOutClose(out);
    return 0;
}

static void apply_volume(void)
{
    float l = LOWORD(volume) / 65535.0f, r = HIWORD(volume) / 65535.0f, v = l > r ? l : r;
    if (synth) tsf_set_volume(synth, v * v * powf(10.0f, BASE_DB / 20));
}
static void reset_synth(void)
{
    int c; tsf_reset(synth);
    for (c = 0; c < 16; c++) tsf_channel_set_bank_preset(synth, c, c == 9 ? 128 : 0, 0);
    apply_volume();
}

static DWORD open_synth(MIDIOPENDESC *d, DWORD flags)
{
    char path[MAX_PATH];
    if (running) return MMSYSERR_ALLOCATED;
    if (!synth) {
        DWORD n = GetEnvironmentVariableA("LEGOCHESS_SF2", path, sizeof path);
        if (!n || n >= sizeof path || !(synth = tsf_load_filename(path))) return MMSYSERR_NODRIVER;
        tsf_set_max_voices(synth, 128);     /* no allocation while playing */
        tsf_set_output(synth, TSF_STEREO_INTERLEAVED, RATE, BASE_DB);
    }
    reset_synth();
    client = *d; client_flags = flags; running = 1;
    if (!(thread = CreateThread(0, 0, player, 0, 0, 0))) { running = 0; return MMSYSERR_NOMEM; }
    notify(MOM_OPEN, 0);
    return MMSYSERR_NOERROR;
}
static DWORD close_synth(void)
{
    if (!running) return MMSYSERR_INVALHANDLE;
    running = 0; SetEvent(wake);
    WaitForSingleObject(thread, 2000); CloseHandle(thread); thread = 0;
    notify(MOM_CLOSE, 0);
    return MMSYSERR_NOERROR;
}

static void short_msg(DWORD m)
{
    int ch = m & 15, a = m >> 8 & 127, b = m >> 16 & 127;
    EnterCriticalSection(&cs);
    switch (m & 0xf0) {
    case 0x80: tsf_channel_note_off(synth, ch, a); break;
    case 0x90: if (b) tsf_channel_note_on(synth, ch, a, b / 127.0f); else tsf_channel_note_off(synth, ch, a); break;
    case 0xb0: tsf_channel_midi_control(synth, ch, a, b); break;
    case 0xc0: tsf_channel_set_presetnumber(synth, ch, a, ch == 9); break;
    case 0xe0: tsf_channel_set_pitchwheel(synth, ch, a | b << 7); break;
    }
    LeaveCriticalSection(&cs);
}

__declspec(dllexport) DWORD WINAPI modMessage(UINT id, UINT msg, DWORD_PTR user, DWORD_PTR p1, DWORD_PTR p2)
{
    (void)id;
    switch (msg) {
    case DRVM_INIT: case DRVM_EXIT: case DRVM_ENABLE: case DRVM_DISABLE: return 0;
    case MODM_GETNUMDEVS: return 1;
    case MODM_GETDEVCAPS: {
        MIDIOUTCAPSW c; memset(&c, 0, sizeof c);
        c.wMid = 1; c.wPid = 1; c.vDriverVersion = 0x100; lstrcpyW(c.szPname, L"LEGO Chess synth");
        c.wTechnology = MOD_MAPPER; c.wVoices = 128; c.wNotes = 128; c.wChannelMask = 0xffff;
        c.dwSupport = MIDICAPS_VOLUME | MIDICAPS_LRVOLUME;
        memcpy((void *)p1, &c, p2 < sizeof c ? p2 : sizeof c); return 0; }
    case MODM_OPEN: *(DWORD_PTR *)user = 1; return open_synth((MIDIOPENDESC *)p1, (DWORD)p2);
    case MODM_CLOSE: return close_synth();
    case MODM_DATA: if (!running) return MMSYSERR_INVALHANDLE; short_msg((DWORD)p1); return 0;
    case MODM_PREPARE: ((MIDIHDR *)p1)->dwFlags |= MHDR_PREPARED; return 0;
    case MODM_UNPREPARE: ((MIDIHDR *)p1)->dwFlags &= ~MHDR_PREPARED; return 0;
    case MODM_LONGDATA: {       /* SysEx: only the "GM/GS reset" ones matter */
        MIDIHDR *h = (MIDIHDR *)p1; const BYTE *d = (const BYTE *)h->lpData;
        if (!running) return MMSYSERR_INVALHANDLE;
        if (h->dwBufferLength >= 6 && d[0] == 0xf0 && ((d[1] == 0x7e && d[3] == 9) || (d[1] == 0x41 && d[3] == 0x42 && h->dwBufferLength >= 9 && d[6] == 0 && d[7] == 0x7f))) {
            EnterCriticalSection(&cs); reset_synth(); LeaveCriticalSection(&cs);
        }
        h->dwFlags = (h->dwFlags & ~MHDR_INQUEUE) | MHDR_DONE; notify(MOM_DONE, p1); return 0; }
    case MODM_RESET:
        if (!running) return MMSYSERR_INVALHANDLE;
        EnterCriticalSection(&cs); tsf_note_off_all(synth); LeaveCriticalSection(&cs); return 0;
    case MODM_GETVOLUME: *(DWORD *)p1 = volume; return 0;
    case MODM_SETVOLUME: volume = (DWORD)p1; EnterCriticalSection(&cs); apply_volume(); LeaveCriticalSection(&cs); return 0;
    }
    return MMSYSERR_NOTSUPPORTED;
}

__declspec(dllexport) LRESULT CALLBACK DriverProc(DWORD_PTR id, HDRVR h, UINT msg, LPARAM a, LPARAM b)
{
    switch (msg) {
    case DRV_LOAD: case DRV_FREE: case DRV_OPEN: case DRV_CLOSE: case DRV_ENABLE: case DRV_DISABLE: return 1;
    case DRV_INSTALL: case DRV_REMOVE: return DRVCNF_RESTART;
    }
    return DefDriverProc(id, h, msg, a, b);
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD why, void *r)
{
    (void)r;
    if (why == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst); InitializeCriticalSection(&cs); wake = CreateEventA(0, FALSE, FALSE, 0);
    }
    return TRUE;
}
