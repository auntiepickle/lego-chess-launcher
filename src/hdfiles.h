/* Sharper pictures and films for LEGO Chess: the file format, and reading it in
 * the renderer. Made by hdmake.c on the player's own PC. MIT licence, see LICENSE.
 *
 * hd\pictures.hdp        every picture the game draws, 4 times as large
 * hd\films\<film>.hdp    every frame of one film
 * A picture is recognised by a checksum of the original, so the game's own files
 * stay as they are. Without these files nothing changes.
 *
 * File: records, then the sorted list of HdEntry, then HdFoot. A record is an
 * HdRec and its data. An unfinished file is called .part and is never read here. */
#ifndef HDFILES_H
#define HDFILES_H
#include <stdint.h>
#include <string.h>

#define HD_VERSION 1            /* raise when the pictures must be made again */
#define HD_REC  0x4352444cu     /* "LDRC" */
#define HD_FOOT 0x5446444cu     /* "LDFT" */
enum { HD_SAME, HD_DXT1, HD_DXT5, HD_JPEG };    /* HD_SAME: like an earlier frame, no data. The DXT kinds are packed with zlib. */

typedef struct { uint64_t key, off; uint32_t len, crc; uint16_t w, h; uint8_t kind, levels; uint16_t zero; } HdEntry; /* 32 */
typedef struct { uint32_t magic, version; HdEntry e; } HdRec;                                                        /* 40 */
typedef struct { uint64_t list; uint32_t count, version, magic, zero; } HdFoot;                                     /* 24 */

static inline uint64_t hd_mix(uint64_t z) {
    z *= 0x9e3779b97f4a7c15ull; z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9ull; z = (z ^ z >> 27) * 0x94d049bb133111ebull; return z ^ z >> 31;
}
/* One pixel of a picture. Only the top 4 bits of a colour and the top bit of the
 * opacity count, so it does not matter which format the game chose. The first 8
 * pixels do not count: the game sends some pictures after freeing them. */
static inline uint64_t hd_pixel(uint64_t n, unsigned a, unsigned r, unsigned g, unsigned b) {
    return n <= 8 ? 0 : (uint64_t)(1 + ((a >> 7) << 12 | (r >> 4) << 8 | (g & 0xf0) | b >> 4)) * hd_mix(n);
}
/* Bytes of a DXT picture with all its levels, unpacked. */
static inline size_t hd_bytes(int w, int h, int levels, int dxt5) {
    size_t n = 0; for (; levels-- > 0; w = w > 1 ? w / 2 : 1, h = h > 1 ? h / 2 : 1) n += (size_t)((w + 3) / 4) * ((h + 3) / 4) * (dxt5 ? 16 : 8); return n;
}
static inline uint64_t hd_size(unsigned w, unsigned h) { return (uint64_t)w << 48 | (uint64_t)h << 32; }
/* A film frame: all its bytes, 24 bits a pixel, as they lie in memory. */
static inline uint64_t hd_frame_key(const uint8_t *p, unsigned w, unsigned h) {
    size_t n = (size_t)((w * 3 + 3) & ~3u) * h, i; uint64_t k = hd_size(w, h) ^ 0x4c45474f46494c4dull, v;
    for (i = 0; i + 8 <= n; i += 8) { memcpy(&v, p + i, 8); k = (k ^ v) * 0x9fb21c651e98df25ull; k ^= k >> 32; }
    if (i < n) { v = 0; memcpy(&v, p + i, n - i); k = (k ^ v) * 0x9fb21c651e98df25ull; k ^= k >> 32; }
    return k;
}

#ifdef _WIN32
/* --- for the renderer --- */
typedef struct { int dxt5, w, h, levels; uint8_t *data; } HdPic;     /* data: all levels, largest first */
void hd_open(const char *dir);      /* NULL: LEGOCHESS_HD_DIR, else "hd" beside the .exe */
void hd_close(void);
/* The masks tell where alpha, red, green and blue are in a pixel. 1 = found; give it back with hd_done. */
int  hd_picture(int w, int h, int pitch, const void *bits, int bpp, const uint32_t argb[4], HdPic *out);
void hd_done(HdPic *p);
/* b: a 24-bit film frame. Returns w*h pixels as 0xffRRGGBB, top row first, valid until the next call, or NULL. */
const uint32_t *hd_film(const void *bitmapinfoheader, int *w, int *h);
#endif
#endif
