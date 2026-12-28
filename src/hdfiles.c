/* Reads the sharper pictures and films. See hdfiles.h. MIT licence, see LICENSE. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <wchar.h>
#include "hdfiles.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG           /* for its zlib */
#define STBI_NO_STDIO
#define STB_IMAGE_STATIC
#ifdef __SSE2__
#define STBI_MINGW_ENABLE_SSE2
#endif
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "third_party/stb_image.h"
#pragma GCC diagnostic pop

typedef struct { HANDLE file, map; HdEntry *e; uint32_t n; uint64_t size; } Pack;
static Pack pics, films[64]; static int nfilms = -1;
static wchar_t dir[MAX_PATH];
static uint32_t *frame; static int fw, fh; static uint64_t fkey;

static void pack_close(Pack *p) {
    free(p->e); if (p->map) CloseHandle(p->map); if (p->file) CloseHandle(p->file); memset(p, 0, sizeof *p);
}
static int pack_open(Pack *p, const wchar_t *name) {
    HdFoot f; DWORD got, hi = 0, lo; LARGE_INTEGER at; uint32_t i;
    memset(p, 0, sizeof *p);
    p->file = CreateFileW(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, NULL);
    if (p->file == INVALID_HANDLE_VALUE) { p->file = NULL; return 0; }
    lo = GetFileSize(p->file, &hi); p->size = (uint64_t)hi << 32 | lo;
    if (p->size < sizeof f) goto bad;
    at.QuadPart = (LONGLONG)(p->size - sizeof f);
    if (!SetFilePointerEx(p->file, at, NULL, FILE_BEGIN) || !ReadFile(p->file, &f, sizeof f, &got, NULL) || got != sizeof f) goto bad;
    if (f.magic != HD_FOOT || f.version != HD_VERSION || f.count > 100000 || f.list + (uint64_t)f.count * sizeof(HdEntry) + sizeof f != p->size) goto bad;
    at.QuadPart = (LONGLONG)f.list; p->n = f.count;
    if (!(p->e = malloc(f.count * sizeof(HdEntry) + 1)) || !SetFilePointerEx(p->file, at, NULL, FILE_BEGIN)
        || !ReadFile(p->file, p->e, f.count * sizeof(HdEntry), &got, NULL) || got != f.count * sizeof(HdEntry)) goto bad;
    for (i = 0; i < p->n; i++) if (p->e[i].off + p->e[i].len > f.list) goto bad;
    if (!(p->map = CreateFileMappingW(p->file, NULL, PAGE_READONLY, 0, 0, NULL))) goto bad;
    return 1;
bad: pack_close(p); return 0;
}
static const HdEntry *find(const Pack *p, uint64_t key) {
    uint32_t a = 0, b = p->n;
    while (a < b) { uint32_t m = (a + b) / 2; if (p->e[m].key < key) a = m + 1; else b = m; }
    return a < p->n && p->e[a].key == key ? &p->e[a] : NULL;
}
/* Only the piece that is needed is mapped: the game has little address space. */
static const uint8_t *view(const Pack *p, const HdEntry *e, void **v) {
    uint64_t at = e->off & ~(uint64_t)0xffff;
    *v = MapViewOfFile(p->map, FILE_MAP_READ, (DWORD)(at >> 32), (DWORD)at, (SIZE_T)(e->off - at + e->len));
    return *v ? (const uint8_t *)*v + (e->off - at) : NULL;
}

void hd_open(const char *d) {
    wchar_t p[MAX_PATH + 32], *s; DWORD n;
    hd_close();
    if (d) n = MultiByteToWideChar(CP_ACP, 0, d, -1, dir, MAX_PATH);
    else n = GetEnvironmentVariableW(L"LEGOCHESS_HD_DIR", dir, MAX_PATH);
    if (!n || n >= MAX_PATH) {
        n = GetModuleFileNameW(NULL, dir, MAX_PATH); if (!n || n > MAX_PATH - 8 || !(s = wcsrchr(dir, L'\\'))) { dir[0] = 0; return; }
        wcscpy(s + 1, L"hd");
    }
    swprintf(p, MAX_PATH + 32, L"%ls\\pictures.hdp", dir); pack_open(&pics, p);
}
void hd_close(void) {
    pack_close(&pics); while (nfilms > 0) pack_close(&films[--nfilms]);
    nfilms = -1; free(frame); frame = NULL; fkey = 0;
}
static inline unsigned part(uint32_t v, uint32_t m, int t) { return !m ? 255 : t >= 7 ? (v & m) >> (t - 7) & 255 : (v & m) << (7 - t) & 255; }
int hd_picture(int w, int h, int pitch, const void *bits, int bpp, const uint32_t m[4], HdPic *o) {
    uint64_t k = hd_size(w, h), n = 0; int x, y, i, t[4], B = bpp / 8; const HdEntry *e; const uint8_t *d; void *v; size_t size;
    if (!pics.n || !bits || B < 2 || B > 4 || !m[1]) return 0;
    for (i = 0; i < 4; i++) for (t[i] = 31; t[i] > 0 && !(m[i] >> t[i] & 1); t[i]--) ;
    for (y = 0; y < h; y++) {
        const uint8_t *p = (const uint8_t *)bits + y * pitch;
        for (x = 0; x < w; x++, p += B) {
            uint32_t v = B == 2 ? *(const uint16_t *)p : B == 3 ? p[0] | p[1] << 8 | (uint32_t)p[2] << 16 : *(const uint32_t *)p;
            k += hd_pixel(++n, part(v, m[0], t[0]), part(v, m[1], t[1]), part(v, m[2], t[2]), part(v, m[3], t[3]));
        }
    }
    if (!(e = find(&pics, k)) || (e->kind != HD_DXT1 && e->kind != HD_DXT5) || e->w > 4096 || e->h > 4096 || !(d = view(&pics, e, &v))) return 0;
    size = hd_bytes(e->w, e->h, e->levels, e->kind == HD_DXT5);
    if (!(o->data = malloc(size)) || stbi_zlib_decode_buffer((char *)o->data, (int)size, (const char *)d, (int)e->len) != (int)size) { free(o->data); UnmapViewOfFile(v); return 0; }
    UnmapViewOfFile(v); o->dxt5 = e->kind == HD_DXT5; o->w = e->w; o->h = e->h; o->levels = e->levels;
    return 1;
}
void hd_done(HdPic *p) { free(p->data); p->data = NULL; }

static void films_open(void) {
    wchar_t p[MAX_PATH + 32]; WIN32_FIND_DATAW f; HANDLE h;
    nfilms = 0; if (!dir[0]) return;
    swprintf(p, MAX_PATH + 32, L"%ls\\films\\*.hdp", dir);
    if ((h = FindFirstFileW(p, &f)) == INVALID_HANDLE_VALUE) return;
    do {
        wchar_t q[2 * MAX_PATH + 16]; swprintf(q, 2 * MAX_PATH + 16, L"%ls\\films\\%ls", dir, f.cFileName);
        if (nfilms < 64 && pack_open(&films[nfilms], q)) nfilms++;
    } while (FindNextFileW(h, &f));
    FindClose(h);
}
/* The game may call with a stack that is not lined up for SSE2. */
__attribute__((force_align_arg_pointer))
const uint32_t *hd_film(const void *header, int *w, int *h) {
    const BITMAPINFOHEADER *b = header; const HdEntry *e = NULL; uint64_t k; int i, n, W, HH; void *v; const uint8_t *d; uint8_t *px;
    if (nfilms < 0) films_open();
    if (!nfilms || b->biBitCount != 24 || b->biCompression != BI_RGB || b->biHeight <= 0) return NULL;
    k = hd_frame_key((const uint8_t *)b + b->biSize + b->biClrUsed * 4, b->biWidth, b->biHeight);
    if (!frame || k != fkey) {
        for (i = 0; i < nfilms && !e; i++) e = find(&films[i], k);
        if (!e || e->kind != HD_JPEG || !(d = view(&films[i - 1], e, &v))) return NULL;
        px = stbi_load_from_memory(d, (int)e->len, &W, &HH, &n, 4); UnmapViewOfFile(v);
        if (!px) return NULL;
        free(frame); frame = (uint32_t *)px; fw = W; fh = HH; fkey = k;
        for (n = W * HH, i = 0; i < n; i++) { uint32_t c = frame[i]; frame[i] = (c & 0xff00ff00) | (c & 255) << 16 | (c >> 16 & 255); }
    }
    *w = fw; *h = fh; return frame;
}
