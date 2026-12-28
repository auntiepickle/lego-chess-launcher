/* hdmake: makes sharper pictures and films for LEGO Chess (1998) on the player's
 * own PC, from the player's own copy of the game. MIT licence, see LICENSE.
 *
 *   hdmake check                                  is there a usable graphics card?
 *   hdmake pictures GAME UPSCALER OUT             GAME: folder of the installed game
 *   hdmake films CD UPSCALER OUT DECODER...       CD: the disc's files. DECODER: how to start
 *                                                 filmdec.exe; {} stands for the film
 *   hdmake unzip ZIP DIR                          unpacks the downloaded upscaler
 *   hdmake status OUT                             two lines: "pictures done|part|no" and
 *                                                 "films done|part|no"; a third, "running", while one works
 *   hdmake stop OUT                               ends a running one within a second or two
 *   hdmake remove OUT pictures|films              deletes them, also unfinished ones
 * UPSCALER is the folder of realesrgan-ncnn-vulkan. OUT gets pictures.hdp and films/.
 * It can be stopped or killed at any time and goes on where it was. Unfinished work
 * is in *.part and work/, which the game never reads.
 * Options: --plain        one line per step: "progress <percent> <seconds left> <text>"
 *          --disc CD      with pictures: also the start pictures from the disc's files
 *          --film NAME    only films with NAME in their name
 *          --frames N     only the first N frames of each film (test; makes no usable file)
 * Exit: 0 done, 1 error, 2 wrong use, 3 no usable graphics card, 4 disk full, 5 already running,
 *       6 stopped with "hdmake stop". */
#include "sys.h"
#include <math.h>
#include "hdfiles.h"
#include "third_party/miniz.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STB_IMAGE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#define STB_DXT_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "third_party/stb_image.h"
#include "third_party/stb_image_write.h"
#include "third_party/stb_dxt.h"
#pragma GCC diagnostic pop

typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;
enum { K = 4, PAD = 8 };        /* 4 times as large; edge pixels repeated round each picture */
static char out[1024], work[1100], upscaler[1024];
static int plain, only_frames; static const char *only_film, *disc;

static void die(int code, const char *f, ...) {
    va_list a; va_start(a, f); fprintf(stderr, "%shdmake: ", plain ? "" : "\n"); vfprintf(stderr, f, a); fputc('\n', stderr); va_end(a); exit(code);
}
static void *need(void *p) { if (!p) die(1, "out of memory"); return p; }
static void full(void) { die(4, "cannot write in %s (disk full?). Make room and start it again; it goes on from here.", out); }
static char *cat(char *b, size_t n, const char *a, const char *c) { snprintf(b, n, "%s%c%s", a, SEP, c); return b; }
static u8 *slurp(const char *p, size_t *n) {
    FILE *f = xopen(p, "rb"); u8 *b; long long s; if (!f) return NULL;
    fseeko(f, 0, SEEK_END); s = ftello(f); fseeko(f, 0, SEEK_SET); b = need(malloc((size_t)s + 1));
    if (fread(b, 1, (size_t)s, f) != (size_t)s) { free(b); b = NULL; }
    fclose(f); *n = (size_t)s; return b;
}
static int spit(const char *p, const void *d, size_t n) { FILE *f = xopen(p, "wb"); int ok; if (!f) return 0; ok = fwrite(d, 1, n, f) == n; return !fclose(f) && ok; }

/* --- progress ---------------------------------------------------------------- */
static double t0, total, before, done; static char what[200];
static void show(double extra) {
    static double last = -1e9; static int width; double t = seconds(), d = done + extra < total ? done + extra : total, now = d - before, left; char s[300]; int n;
    if (t - last < (plain ? 5 : .5) && (d < total || extra > 0)) return;
    last = t; left = now > total * .002 && now > 0 ? (total - d) * (t - t0) / now : -1;
    if (plain) { printf("progress %.1f %.0f %s\n", total ? 100 * d / total : 100, left, what); fflush(stdout); return; }
    n = snprintf(s, sizeof s, "  %3.0f %%  %s", total ? 100 * d / total : 100, what);
    if (left >= 5400) snprintf(s + n, sizeof s - n, ", about %.1f hours left", left / 3600);
    else if (left >= 90) snprintf(s + n, sizeof s - n, ", about %.0f minutes left", left / 60);
    else if (left >= 0) snprintf(s + n, sizeof s - n, ", about a minute left");
    n = (int)strlen(s); printf("\r%s%*s", s, width > n ? width - n : 0, ""); width = n; fflush(stdout);
}

static int there(const char *p) { FILE *f = xopen(p, "rb"); if (f) fclose(f); return f != NULL; }
/* Waits a moment, unless somebody wants this to stop. */
static void rest(void) {
    char q[1100]; cat(q, sizeof q, out, "stop"); nap();
    if (there(q)) { xunlink(q); printf("%sStopped. Start it again to go on from here.\n", plain ? "" : "\n"); exit(6); }
}

/* --- output files: see hdfiles.h --------------------------------------------- */
typedef struct { FILE *f; char part[1200], name[1200]; HdEntry *e; u32 n, cap; u64 end; } Pack;
static void pack_add(Pack *p, const HdEntry *e) {
    if (p->n == p->cap) p->e = need(realloc(p->e, (p->cap = p->cap * 2 + 256) * sizeof *e)); p->e[p->n++] = *e;
}
static int pack_done(const char *name) {
    HdFoot f; FILE *h = xopen(name, "rb"); int ok; if (!h) return 0;
    ok = !fseeko(h, -(long long)sizeof f, SEEK_END) && fread(&f, sizeof f, 1, h) == 1 && f.magic == HD_FOOT && f.version == HD_VERSION; fclose(h); return ok;
}
/* Opens NAME.part and keeps every whole record in it. */
static void pack_open(Pack *p, const char *name) {
    HdRec r; u8 *b = NULL; u32 cap = 0; long long size;
    memset(p, 0, sizeof *p); snprintf(p->name, sizeof p->name, "%s", name); snprintf(p->part, sizeof p->part, "%s.part", name);
    if (!(p->f = xopen(p->part, "r+b")) && !(p->f = xopen(p->part, "w+b"))) full();
    fseeko(p->f, 0, SEEK_END); size = ftello(p->f); fseeko(p->f, 0, SEEK_SET);
    while (fread(&r, sizeof r, 1, p->f) == 1 && r.magic == HD_REC && r.version == HD_VERSION && r.e.off == p->end + sizeof r && (long long)(r.e.off + r.e.len) <= size) {
        if (r.e.len > cap) b = need(realloc(b, cap = r.e.len));
        if (fread(b, 1, r.e.len, p->f) != r.e.len || (u32)mz_crc32(0, b, r.e.len) != r.e.crc) break;
        pack_add(p, &r.e); p->end = r.e.off + r.e.len;
    }
    free(b); if (!xtrunc(p->f, p->end)) full();
    fseeko(p->f, (long long)p->end, SEEK_SET);
}
static void pack_put(Pack *p, u64 key, int kind, int w, int h, int levels, const void *d, size_t len) {
    HdRec r; memset(&r, 0, sizeof r);
    r.magic = HD_REC; r.version = HD_VERSION; r.e.key = key; r.e.off = p->end + sizeof r; r.e.len = (u32)len; r.e.crc = (u32)mz_crc32(0, d, len);
    r.e.kind = (u8)kind; r.e.w = (uint16_t)w; r.e.h = (uint16_t)h; r.e.levels = (u8)levels;
    if (fwrite(&r, sizeof r, 1, p->f) != 1 || (len && fwrite(d, 1, len, p->f) != len)) full();
    pack_add(p, &r.e); p->end = r.e.off + len;
}
static void pack_sync(Pack *p) { if (!xsync(p->f)) full(); }
static int by_key(const void *a, const void *b) {
    const HdEntry *x = a, *y = b; return x->key != y->key ? (x->key < y->key ? -1 : 1) : x->off < y->off ? -1 : x->off > y->off;
}
static void pack_finish(Pack *p) {
    HdFoot f = { p->end, 0, HD_VERSION, HD_FOOT, 0 }; u32 i;
    qsort(p->e, p->n, sizeof *p->e, by_key);
    for (i = 0; i < p->n; i++) if (p->e[i].kind != HD_SAME && (!f.count || p->e[f.count - 1].key != p->e[i].key)) p->e[f.count++] = p->e[i];
    if (fwrite(p->e, sizeof *p->e, f.count, p->f) != f.count || fwrite(&f, sizeof f, 1, p->f) != 1) full();
    pack_sync(p); if (fclose(p->f)) full();
    if (!xrename(p->part, p->name)) die(1, "cannot rename %s", p->part);
    free(p->e); memset(p, 0, sizeof *p);
}

/* --- the upscaler ------------------------------------------------------------- */
typedef struct { int w, h; u8 *in, *big, *exact, *jpg; size_t njpg; } Job;     /* 3 bytes a pixel */
static void rm_one(void *u, const char *n, int d) { char q[2400]; if (!d) { cat(q, sizeof q, u, n); xunlink(q); } }
static u8 *png_in(const char *p, int *w, int *h) {
    size_t n; int c; u8 *b = slurp(p, &n), *r; if (!b) return NULL; r = stbi_load_from_memory(b, (int)n, w, h, &c, 3); free(b); return r;
}
/* ready() is called for each picture as soon as it is there, while the graphics card
 * makes the next ones. worth: share of the whole work, for the progress line. */
static void upscale(Job *j, int n, double worth, void (*ready)(Job *)) {
    char in[1200], res[1200], q[1300], exe[1100], models[1100]; int i, x, y, code = 1, over; Child c; double began, pause;
    const char *gentle = getenv("LEGOCHESS_HD_PAUSE");      /* rest after each batch, in percent of the time it took */
    char *av[] = { exe, "-i", in, "-o", res, "-m", models, "-n", "realesr-animevideov3", "-s", "4", "-f", "png", "-j", "1:1:2", NULL };
    cat(in, sizeof in, work, "in"); cat(res, sizeof res, work, "out"); cat(models, sizeof models, upscaler, "models");
    cat(exe, sizeof exe, upscaler, SEP == '/' ? "realesrgan-ncnn-vulkan" : "realesrgan-ncnn-vulkan.exe");
    if (!n) return;
    if (!xmkdir(in) || !xmkdir(res)) full();
    listdir(in, rm_one, in); listdir(res, rm_one, res);
    for (i = 0; i < n; i++) {
        int W = j[i].w + 2 * PAD, H = j[i].h + 2 * PAD; u8 *b = need(malloc(W * H * 3)); size_t len; void *png;
        for (y = 0; y < H; y++) for (x = 0; x < W; x++) {
            int X = x - PAD, Y = y - PAD; X = X < 0 ? 0 : X >= j[i].w ? j[i].w - 1 : X; Y = Y < 0 ? 0 : Y >= j[i].h ? j[i].h - 1 : Y;
            memcpy(b + (y * W + x) * 3, j[i].in + (Y * j[i].w + X) * 3, 3);
        }
        png = need(tdefl_write_image_to_png_file_in_memory(b, W, H, 3, &len));
        snprintf(q, sizeof q, "%s%c%05d.png", in, SEP, i); if (!spit(q, png, len)) full();
        mz_free(png); free(b);
    }
    began = seconds();
    if (!start(av, NULL, NULL, &c)) die(1, "cannot start %s", exe);
    for (i = over = 0; i < n;) {
        int W, H; u8 *b = NULL; FILE *f;
        snprintf(q, sizeof q, "%s%c%05d.png", res, SEP, i + 1); if (!over && (f = xopen(q, "rb"))) { fclose(f); b = NULL; } else if (!over) { if (finished(c, 0, &code)) over = 1; else { show(worth * i / n * .95); rest(); continue; } }
        snprintf(q, sizeof q, "%s%c%05d.png", res, SEP, i); b = png_in(q, &W, &H);
        if (!b && !over) { rest(); if (finished(c, 0, &code)) over = 1; continue; }      /* still being written */
        if (!b || W != (j[i].w + 2 * PAD) * K || H != (j[i].h + 2 * PAD) * K) {
            if (freespace(out) < 5e7) full();
            die(code == 0 || code > 100 ? 1 : 3, "the upscaler did not make its pictures (exit code %d). The graphics card or its driver may not be able to.", code);
        }
        j[i].big = need(malloc(j[i].w * j[i].h * 3 * K * K));
        for (y = 0; y < j[i].h * K; y++) memcpy(j[i].big + y * j[i].w * K * 3, b + ((y + PAD * K) * W + PAD * K) * 3, j[i].w * K * 3);
        stbi_image_free(b); ready(&j[i]); i++; show(worth * i / n * .95);
    }
    if (!over) finished(c, 1, &code);
    listdir(in, rm_one, in); listdir(res, rm_one, res);
    pause = gentle ? (seconds() - began) * atof(gentle) / 100 : 0;
    for (began = seconds(); seconds() - began < pause;) rest();
}

/* --- keeping the result true to the original ----------------------------------- */
static float cubic(float t) { t = fabsf(t); return t < 1 ? 1 - t * t * (2.5f - 1.5f * t) : t < 2 ? 2 - t * (4 - t * (2.5f - .5f * t)) : 0; }
/* a: w x h x n. Returns it 4 times as large, smooth. */
static float *enlarge(const float *a, int w, int h, int n, int soft) {
    int W = w * K, H = h * K, x, y, c, i, r = soft ? 1 : 2; float *t = need(malloc(sizeof(float) * W * h * n)), *o = need(malloc(sizeof(float) * W * H * n));
    float k[K][4]; int p;
    for (p = 0; p < K; p++) for (i = 0; i < 2 * r; i++) { float d = (p + .5f) / K - .5f; int b = d < 0 ? -1 : 0; float f = d - b - (i - r + 1); k[p][i] = soft ? 1 - fabsf(f) : cubic(f); }
#define AT(v, m) ((v) < 0 ? 0 : (v) >= (m) ? (m) - 1 : (v))
    for (y = 0; y < h; y++) for (x = 0; x < W; x++) for (c = 0; c < n; c++) {
        float s = 0; int b = x / K - (x % K < K / 2) - r + 1; for (i = 0; i < 2 * r; i++) s += k[x % K][i] * a[(y * w + AT(b + i, w)) * n + c]; t[(y * W + x) * n + c] = s; }
    for (y = 0; y < H; y++) { int b = y / K - (y % K < K / 2) - r + 1; for (x = 0; x < W; x++) for (c = 0; c < n; c++) {
        float s = 0; for (i = 0; i < 2 * r; i++) s += k[y % K][i] * t[(AT(b + i, h) * W + x) * n + c]; o[(y * W + x) * n + c] = s; } }
    free(t); return o;
}
static u8 byte(float v) { return v <= 0 ? 0 : v >= 255 ? 255 : (u8)(v + .5f); }
/* Gives the enlarged picture the colours of the original, and takes the plain
 * smooth enlargement where the original is flat. exact[]: lettering, which must
 * match the original point by point; elsewhere that would bring its steps back. */
static int nbad, nall;
static void judge(double off) {     /* off: average difference from the original */
    nall++; if (off > 45) nbad++;
    if (nall >= 20 && nbad * 2 > nall) die(3, "the graphics card makes wrong pictures, so this does not work on this PC");
}
static void settle(Job *j) {
    const u8 *exact = j->exact;
    int w = j->w, h = j->h, W = w * K, x, y, c, i, n = w * h, pass; double off = 0;
    float *o = need(malloc(sizeof(float) * n * 3)), *d = need(malloc(sizeof(float) * n * 3)), *e = need(malloc(sizeof(float) * n * 3)), *m = need(malloc(sizeof(float) * n)), *s, *big, *mb;
    big = need(malloc(sizeof(float) * n * 3 * K * K)); for (i = 0; i < n * 3; i++) o[i] = j->in[i]; for (i = 0; i < n * 3 * K * K; i++) big[i] = j->big[i];
    s = enlarge(o, w, h, 3, 0);
    for (pass = 0; pass < 2; pass++) {
        float *u; memset(d, 0, sizeof(float) * n * 3);
        for (y = 0; y < h * K; y++) for (x = 0; x < W; x++) for (c = 0; c < 3; c++) d[(y / K * w + x / K) * 3 + c] += big[(y * W + x) * 3 + c] / (K * K);
        for (i = 0; i < n * 3; i++) { d[i] = o[i] - d[i]; if (!pass) off += fabsf(d[i]); }
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) for (c = 0; c < 3; c++) {
            float f = 0; int a, b, i0 = (y * w + x) * 3 + c; if (exact && exact[y * w + x]) { e[i0] = d[i0]; continue; }
            for (b = -1; b <= 1; b++) for (a = -1; a <= 1; a++) f += d[(AT(y + b, h) * w + AT(x + a, w)) * 3 + c] * (2 - abs(a)) * (2 - abs(b)) / 16;
            e[i0] = .75f * f + .25f * d[i0];
        }
        u = enlarge(e, w, h, 3, 1); for (i = 0; i < n * 3 * K * K; i++) big[i] += u[i]; free(u);
    }
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
        int range = 0, a, b;
        for (c = 0; c < 3; c++) { int lo = 255, hi = 0; for (b = -1; b <= 1; b++) for (a = -1; a <= 1; a++) { int v = j->in[(AT(y + b, h) * w + AT(x + a, w)) * 3 + c]; if (v < lo) lo = v; if (v > hi) hi = v; } if (hi - lo > range) range = hi - lo; }
        m[y * w + x] = range <= 12 ? 1 : range >= 32 ? 0 : (32 - range) / 20.f;
        if (off / (n * 3) > 45) m[y * w + x] = 1;     /* nothing like the original: do not use it */
    }
    judge(off / (n * 3)); mb = enlarge(m, w, h, 1, 1);
    for (i = 0; i < n * K * K; i++) for (c = 0; c < 3; c++) j->big[i * 3 + c] = byte(big[i * 3 + c] * (1 - mb[i]) + s[i * 3 + c] * mb[i]);
    free(o); free(d); free(e); free(m); free(s); free(mb); free(big);
}

/* For films: only the colours, from a picture of the difference at a quarter of the size. */
static void tint(Job *j) {
    int w = j->w / 4, h = j->h / 4, S = 4 * K, x, y, c, W = j->w * K, H = j->h * K; double off = 0; int *a = need(calloc(w * h * 3, sizeof *a)), *b = need(calloc(w * h * 3, sizeof *b));
    for (y = 0; y < h * 4; y++) for (x = 0; x < w * 4; x++) for (c = 0; c < 3; c++) a[(y / 4 * w + x / 4) * 3 + c] += j->in[(y * j->w + x) * 3 + c] * K * K;
    for (y = 0; y < h * S; y++) for (x = 0; x < w * S; x++) for (c = 0; c < 3; c++) b[(y / S * w + x / S) * 3 + c] += j->big[(y * W + x) * 3 + c];
    for (x = 0; x < w * h * 3; x++) { a[x] = (a[x] - b[x]) * 256 / (S * S); off += abs(a[x]) / 256.; }
    judge(off / (w * h * 3));
    for (y = 0; y < H; y++) {
        int v = (y * 2 + 1 - S) * 128 / S, y0 = v < 0 ? 0 : v >> 8, y1 = AT(y0 + 1, h), fy = v < 0 ? 0 : v & 255; y0 = AT(y0, h);
        for (x = 0; x < W; x++) {
            int u = (x * 2 + 1 - S) * 128 / S, x0 = u < 0 ? 0 : u >> 8, x1 = AT(x0 + 1, w), fx = u < 0 ? 0 : u & 255; x0 = AT(x0, w);
            for (c = 0; c < 3; c++) {
                int p = (a[(y0 * w + x0) * 3 + c] * (256 - fx) + a[(y0 * w + x1) * 3 + c] * fx) >> 8, q = (a[(y1 * w + x0) * 3 + c] * (256 - fx) + a[(y1 * w + x1) * 3 + c] * fx) >> 8;
                u8 *d = j->big + (y * W + x) * 3 + c; int z = *d + ((((p * (256 - fy) + q * fy) >> 8) + 128) >> 8); *d = (u8)(z < 0 ? 0 : z > 255 ? 255 : z);
            }
        }
    }
    free(a); free(b);
}

/* --- the game's own files ------------------------------------------------------- */
typedef struct { char *name; const u8 *d; size_t n; int used; } File;  /* name: folder/file, small letters */
static File *files; static int nfiles, cfiles;
static void add_file(const char *name, const u8 *d, size_t n) {
    char *s; if (nfiles == cfiles) files = need(realloc(files, (cfiles = cfiles * 2 + 1024) * sizeof *files));
    files[nfiles].name = s = need(strdup(name)); files[nfiles].d = d; files[nfiles].used = 0; files[nfiles++].n = n;
    for (; *s; s++) *s = *s >= 'A' && *s <= 'Z' ? *s + 32 : *s == '\\' ? '/' : *s;
}
static u32 le(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u32 le2(const u8 *p) { return p[0] | p[1] << 8; }
static void res_walk(const u8 *b, size_t n, u32 base, u32 at, const char *path, int depth) {
    int left = 100000;
    while (at != 0xffffffff && left--) {
        const u8 *p = b + base + at; char q[600]; size_t room; u32 size, off;
        if (depth > 8 || (u64)base + at + 21 > n) return;
        room = n - base - at - 20; if (!memchr(p + 20, 0, room < 200 ? room : 200)) return;
        snprintf(q, sizeof q, "%s/%s", path, (const char *)p + 20); size = le(p + 12); off = le(p + 16);
        if (le(p + 8)) { if (le(p) != 0xffffffff) res_walk(b, n, base, le(p), q, depth + 1); }
        else if ((u64)off + size <= n) add_file(q, b + off, size);
        at = le(p + 4);
    }
}
typedef struct { const char *dir, *name; } Walk;
static int ends(const char *s, const char *e) { size_t a = strlen(s), b = strlen(e); while (b && a) { char c = s[--a], d = e[--b]; if (c >= 'A' && c <= 'Z') c += 32; if (c != d) return 0; } return !b; }
static void walk_one(void *u, const char *n, int d) {
    Walk *w = u, v; char p[2048], q[600]; u8 *b; size_t len;
    cat(p, sizeof p, w->dir, n); snprintf(q, sizeof q, "%s/%s", w->name, n);
    if (d) { v.dir = p; v.name = q; listdir(p, walk_one, &v); return; }
    if (!ends(n, ".bmp") && !ends(n, ".tga") && !ends(n, ".loc") && !ends(n, ".res") && !(ends(n, ".avi") && ends(w->name, "advisors"))) return;
    if (!(b = slurp(p, &len))) return;
    if (ends(n, ".res")) { if (len > 24 && (u64)le(b) + 21 < len) res_walk(b, len, le(b), 0, q, 0); } else add_file(q, b, len);
}
static int by_name(const void *a, const void *b) { return strcmp(((const File *)a)->name, ((const File *)b)->name); }
static const File *get(const char *name) { File k; k.name = (char *)name; return bsearch(&k, files, nfiles, sizeof k, by_name); }

typedef struct { int w, h; u8 *p; } Pic;    /* red, green, blue, alpha, in the order the game keeps them */
static int okay(int w, int h) { return w >= 4 && h >= 4 && w <= 512 && h <= 512 && !(w & (w - 1)) && !(h & (h - 1)); }
static int load(const File *f, Pic *o) {
    const u8 *b = f->d; int x, y; memset(o, 0, sizeof *o);
    if (ends(f->name, ".tga")) {
        size_t at; if (f->n < 18 || b[2] != 2 || b[16] != 32) return 0;
        o->w = le2(b + 12); o->h = le2(b + 14); at = 18 + b[0]; if (!okay(o->w, o->h) || at + (size_t)o->w * o->h * 4 > f->n) return 0;
        o->p = need(malloc(o->w * o->h * 4));       /* the game copies the pixels back to front */
        for (x = 0, y = o->w * o->h; x < y; x++) { const u8 *s = b + at + (y - 1 - x) * 4; u8 *d = o->p + x * 4; d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = s[3]; }
        return 1;
    } else {
        int bits, up, line; size_t at; const u8 *pal;
        if (f->n < 54 || b[0] != 'B' || b[1] != 'M' || le(b + 30)) return 0;
        o->w = (int)le(b + 18); o->h = (int)le(b + 22); up = o->h > 0; if (!up) o->h = -o->h;
        bits = le2(b + 28); at = le(b + 10); pal = b + 14 + le(b + 14); if (!okay(o->w, o->h) || (bits != 24 && bits != 8)) return 0;
        line = (o->w * bits / 8 + 3) & ~3; if (at + (size_t)line * o->h > f->n || (bits == 8 && pal + 1024 > b + at)) return 0;
        o->p = need(malloc(o->w * o->h * 4));
        for (y = 0; y < o->h; y++) for (x = 0; x < o->w; x++) {
            const u8 *s = b + at + (up ? o->h - 1 - y : y) * line + x * bits / 8; u8 *d = o->p + (y * o->w + x) * 4;
            if (bits == 8) s = pal + *s * 4;
            d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = 255;
        }
        return 1;
    }
}

typedef struct { u64 key; Pic p; int portrait; const char *name; } Want;
static Want *want; static int nwant, cwant;
static u64 pic_key(const Pic *p) { u64 k = hd_size(p->w, p->h), n = 0; int i; for (i = 0; i < p->w * p->h; i++) { const u8 *s = p->p + i * 4; k += hd_pixel(++n, s[3], s[0], s[1], s[2]); } return k; }
static u32 *hash; static u32 nhash;
static void add_want(Pic p, u64 key, int portrait, const char *name) {
    u32 i; if (nwant * 2 >= (int)nhash) { int j; free(hash); hash = need(calloc(nhash = nhash * 2 + 4096, 4)); for (j = 0; j < nwant; j++) { for (i = want[j].key % nhash; hash[i]; i = (i + 1) % nhash) {} hash[i] = j + 1; } }
    for (i = key % nhash; hash[i]; i = (i + 1) % nhash) if (want[hash[i] - 1].key == key) {
        Want *o = &want[hash[i] - 1]; int n; /* the same picture: prefer the one with see-through parts */
        for (n = 0; n < p.w * p.h && p.p[n * 4 + 3] == 255; n++) ;
        if (n < p.w * p.h) { int m; for (m = 0; m < p.w * p.h && o->p.p[m * 4 + 3] == 255; m++) {} if (m == p.w * p.h) { free(o->p.p); o->p = p; return; } }
        free(p.p); return;
    }
    if (nwant == cwant) want = need(realloc(want, (cwant = cwant * 2 + 1024) * sizeof *want));
    want[nwant].key = key; want[nwant].p = p; want[nwant].portrait = portrait; want[nwant].name = name; hash[i] = ++nwant;
}
static Pic copy(const Pic *a) { Pic p = *a; p.p = need(malloc(a->w * a->h * 4)); memcpy(p.p, a->p, a->w * a->h * 4); return p; }
static void add_masked(const File *f, const File *m) {
    Pic a, b; int i; if (!load(f, &a)) return;
    if (load(m, &b)) { if (a.w == b.w && a.h == b.h) { Pic c = copy(&a); for (i = 0; i < a.w * a.h; i++) c.p[i * 4 + 3] = b.p[i * 4 + 2]; add_want(c, pic_key(&c), 0, f->name); } free(b.p); }
    free(a.p);
}
/* A .loc file says for each numbered picture which colour is see-through and which picture is its mask. */
static void add_set(const File *loc, const char *dir) {
    u32 n, i, at = 0x34; char base[40], q[700];
    if (loc->n < at || (n = le(loc->d)) > 200 || at + n * 8 > loc->n) return;
    memcpy(base, loc->d + 12, 32); base[32] = 0; for (i = 0; base[i]; i++) if (base[i] >= 'A' && base[i] <= 'Z') base[i] += 32;
    for (i = 0; i < n; i++) {
        u32 key = le(loc->d + at + i * 8), mask = le(loc->d + at + i * 8 + 4); const File *f, *m; Pic p; u64 k; int j;
        snprintf(q, sizeof q, "%s/%s%04u.bmp", dir, base, i); if (!(f = get(q))) continue;
        if (mask) { snprintf(q, sizeof q, "%s/%s%04u.bmp", dir, base, mask); if ((m = get(q))) { add_masked(f, m); ((File *)f)->used = ((File *)m)->used = 1; continue; } }
        if (!load(f, &p)) continue;
        ((File *)f)->used = 1;
        k = pic_key(&p);
        if (key >> 24) for (j = 0; j < p.w * p.h; j++) { u8 *s = p.p + j * 4; if (s[0] >> 3 == (key >> 19 & 31) && s[1] >> 3 == (key >> 11 & 31) && s[2] >> 3 == (key >> 3 & 31)) s[3] = 0; }
        add_want(p, k, 0, f->name);
    }
}
/* Portraits: Microsoft Video 1, 16 bits, see-through colour 80 80 90. */
static void add_portraits(const File *f) {
    const u8 *b = f->d, *e = b + f->n, *p; int w, h, i, x, y; u8 *c;
    for (p = b; p + 40 < e && memcmp(p, "strf", 4); p++) ;
    if (p + 48 >= e) return;
    w = (int)le(p + 12); h = (int)le(p + 16); if (!okay(w, h) || le2(p + 22) != 16) return;
    for (; p + 12 < e && memcmp(p, "movi", 4); p++) ;
    c = need(calloc(w * h, 4));
    for (p += 4; p + 8 <= e; p += 8 + ((le(p + 4) + 1) & ~1u)) {
        const u8 *s = p + 8, *z = s + le(p + 4); int skip = 0; Pic o; if (z > e || memcmp(p, "00d", 3)) break;
        for (y = h / 4 - 1; y >= 0; y--) for (x = 0; x < w / 4; x++) {
            u32 a, q[8], fl; int n = 0, px, py;
            if (skip) { skip--; continue; }
            if (s + 2 > z) goto shown;
            a = le2(s); s += 2;
            if ((a >> 8 & 0xfc) == 0x84) { skip = (int)(a - 0x8400) - 1; continue; }
            if (a < 0x8000) { if (s + 4 > z) goto shown; q[0] = le2(s); q[1] = le2(s + 2); s += 4; n = 2;
                if (q[0] & 0x8000) { if (s + 12 > z) goto shown; for (; n < 8; n++, s += 2) q[n] = le2(s); } }
            for (fl = a, py = 3; py >= 0; py--) for (px = 0; px < 4; px++, fl >>= 1) {
                u32 v = !n ? a : q[(n == 8 ? (3 - py & 2) << 1 | (px & 2) : 0) + (~fl & 1)]; u8 *d = c + ((y * 4 + py) * w + x * 4 + px) * 4;
                d[0] = (v >> 10 & 31) << 3; d[1] = (v >> 5 & 31) << 3; d[2] = (v & 31) << 3; }
        }
shown:  o.w = w; o.h = h; o.p = need(malloc(w * h * 4));
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) memcpy(o.p + (y * w + x) * 4, c + (y * w + w - 1 - x) * 4, 4);
        /* the game's own rule, which goes through all rows as one: single see-through pixels are not, and the pixels on both sides are half */
        { int n = w * h, prev = 0; u8 *clear = need(malloc(n + 1)); 
          for (i = 0; i < n; i++) { const u8 *d = o.p + i * 4; clear[i] = d[0] == 0x80 && d[1] == 0x80 && d[2] == 0x90; } clear[n] = 0;
          for (i = 0; i < n; i++) { int next = clear[i + 1], me = clear[i] && (prev || next); o.p[i * 4 + 3] = me ? 0 : prev || next ? 112 : 255; prev = me; }
          free(clear); }
        add_want(o, pic_key(&o), 1, f->name);
    }
    free(c);
}
/* Lettering, which the upscaler would turn into nonsense: file, x, y, width, height. */
static const struct { const char *file; short x, y, w, h; } letters[] = {
#include "letters.h"
    { NULL, 0, 0, 0, 0 } };

static void collect(const char *game) {
    static const struct { const char *a, *m; } pairs[] = {
        { "graphics/2dpieces/stauntonwhite.bmp", "graphics/2dpieces/stauntonmask.bmp" }, { "graphics/2dpieces/stauntonblack.bmp", "graphics/2dpieces/stauntonmask.bmp" },
        { "graphics/shine.bmp", "graphics/shine.bmp" }, { "graphics/shadowimage.bmp", "graphics/shadowmask.bmp" },
        { "graphics/chesssquares/hintarrow.bmp", "graphics/chesssquares/hintarrowmask.bmp" } };
    Walk w = { game, "" }; int i; char q[1100], *s; size_t j;
    listdir(game, walk_one, &w); if (disc) { cat(q, sizeof q, disc, "intro"); w.dir = q; w.name = "/disc"; listdir(q, walk_one, &w); }
    qsort(files, nfiles, sizeof *files, by_name);
    if (!nfiles) die(1, "no game files in %s", game);
    for (i = 0; i < nfiles; i++) if (ends(files[i].name, ".loc")) {
        snprintf(q, sizeof q, "%s", files[i].name); s = strrchr(q, '/'); *s = 0; add_set(&files[i], q); strcpy(s, "/rev"); add_set(&files[i], q);
    }
    for (j = 0; j < sizeof pairs / sizeof *pairs; j++) { const File *a, *m; snprintf(q, sizeof q, "/%s", pairs[j].a); a = get(q); snprintf(q, sizeof q, "/%s", pairs[j].m); m = get(q); if (a && m) add_masked(a, m); }
    for (i = 0; i < nfiles; i++) {
        const File *f = &files[i], *m; Pic p; if (ends(f->name, ".avi")) { add_portraits(f); continue; }
        if (f->used || ends(f->name, ".loc") || !load(f, &p)) continue;
        snprintf(q, sizeof q, "%s", f->name); s = strrchr(q, '/'); strcpy(s, "/tmask.bmp");
        if ((m = get(q)) && m != f) add_masked(f, m);
        add_want(p, pic_key(&p), 0, f->name);
    }
}

/* --- pictures ------------------------------------------------------------------- */
/* Colours go on under the see-through part, so that no other colour shows at its edge. */
static void spread(u8 *rgb, const u8 *known, int w, int h) {
    u8 *k = need(malloc(w * h)), *n = need(malloc(w * h)); int pass, x, y, a, b, c, left = 1; long sum[3] = { 0 }, cnt = 0;
    for (x = 0; x < w * h; x++) if ((k[x] = known[x])) { cnt++; for (c = 0; c < 3; c++) sum[c] += rgb[x * 3 + c]; }
    if (cnt && cnt < w * h) {
        for (pass = 0; pass < 16 && left; pass++) {
            memcpy(n, k, w * h); left = 0;
            for (y = 0; y < h; y++) for (x = 0; x < w; x++) if (!k[y * w + x]) {
                int s[3] = { 0 }, m = 0; for (b = -1; b <= 1; b++) for (a = -1; a <= 1; a++) { int X = x + a, Y = y + b; if (X < 0 || Y < 0 || X >= w || Y >= h || !k[Y * w + X]) continue; m++; for (c = 0; c < 3; c++) s[c] += rgb[(Y * w + X) * 3 + c]; }
                if (m) { for (c = 0; c < 3; c++) rgb[(y * w + x) * 3 + c] = (u8)(s[c] / m); n[y * w + x] = 1; } else left = 1;
            }
            memcpy(k, n, w * h);
        }
        for (x = 0; x < w * h; x++) if (!k[x]) for (c = 0; c < 3; c++) rgb[x * 3 + c] = (u8)(sum[c] / cnt);
    }
    free(k); free(n);
}
/* All sizes down to 1x1, compressed. */
static u8 *squeeze(u8 *p, int w, int h, int alpha, size_t *len, int *levels) {
    int W = w, H = h, x, y, i, j, c, bs = alpha ? 16 : 8; size_t n = 0; u8 *o, *d;
    for (*levels = 0;; W = W > 1 ? W / 2 : 1, H = H > 1 ? H / 2 : 1) { n += (size_t)((W + 3) / 4) * ((H + 3) / 4) * bs; ++*levels; if (W == 1 && H == 1) break; }
    o = d = need(malloc(n)); *len = n; W = w; H = h;
    for (;;) {
        for (y = 0; y < H; y += 4) for (x = 0; x < W; x += 4, d += bs) {
            u8 b[64]; for (j = 0; j < 4; j++) for (i = 0; i < 4; i++) memcpy(b + (j * 4 + i) * 4, p + (AT(y + j, H) * W + AT(x + i, W)) * 4, 4);
            stb_compress_dxt_block(d, b, alpha, STB_DXT_HIGHQUAL);
        }
        if (W == 1 && H == 1) break;
        { int w2 = W > 1 ? W / 2 : 1, h2 = H > 1 ? H / 2 : 1;
          for (y = 0; y < h2; y++) for (x = 0; x < w2; x++) { int s[3] = { 0 }, t[3] = { 0 }, a = 0; u8 v[4];
            for (i = 0; i < 4; i++) { const u8 *q = p + (AT(y * 2 + (i >> 1), H) * W + AT(x * 2 + (i & 1), W)) * 4; a += q[3]; for (c = 0; c < 3; c++) { s[c] += q[c] * q[3]; t[c] += q[c]; } }
            for (c = 0; c < 3; c++) v[c] = (u8)(a ? (s[c] + a / 2) / a : t[c] / 4); v[3] = (u8)((a + 2) / 4); memcpy(p + (y * w2 + x) * 4, v, 4); }
          W = w2; H = h2; }
    }
    return o;
}
/* The part of a picture that is not just one colour at its right and lower end (many are half empty). */
static void used(const u8 *p, int w, int h, int *W, int *H) {
    const u8 *z = p + (w * h - 1) * 3; int x, y; *W = *H = 0;
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) if (memcmp(p + (y * w + x) * 3, z, 3)) { if (x >= *W) *W = x + 1; if (y >= *H) *H = y + 1; }
    *W = (*W + 4 + 7) & ~7; *H = (*H + 4 + 7) & ~7; if (*W > w) *W = w; if (*H > h) *H = h;
}
static Job trimmed(const u8 *rgb, int w, int h) {
    Job j; int y; memset(&j, 0, sizeof j); used(rgb, w, h, &j.w, &j.h); j.in = need(malloc(j.w * j.h * 3)); for (y = 0; y < j.h; y++) memcpy(j.in + y * j.w * 3, rgb + y * w * 3, j.w * 3); return j;
}
static void pictures(const char *game) {
    char name[1200]; Pack p; int i, b, n, x, y, c; double t = seconds(); u8 *have;
    cat(name, sizeof name, out, "pictures.hdp"); if (pack_done(name)) { printf("The sharper pictures are already made.\n"); return; }
    snprintf(what, sizeof what, "reading the game's pictures"); collect(game);
    pack_open(&p, name); have = need(calloc(nwant, 1));
    { HdEntry *s = need(malloc(p.n * sizeof *s + 1)); memcpy(s, p.e, p.n * sizeof *s); qsort(s, p.n, sizeof *s, by_key);
      for (i = 0; i < nwant; i++) { u32 a = 0, z = p.n; while (a < z) { u32 m = (a + z) / 2; if (s[m].key < want[i].key) a = m + 1; else z = m; } have[i] = a < p.n && s[a].key == want[i].key; }
      free(s); }
    for (i = 0; i < nwant; i++) { double a = want[i].p.w * want[i].p.h; total += a; if (have[i]) done += a; }
    if (freespace(out) < (total - done) * 16 * 1.4 + 3e8) die(4, "needs %.1f GB free", ((total - done) * 16 * 1.4 + 3e8) / 1e9);
    before = done; t0 = t; snprintf(what, sizeof what, "sharper pictures"); show(0);
    for (i = 0; i < nwant; i = b) {
        Job *j; int nj = 0; double a = 0; struct { int who, rgb, al; } *s;
        for (b = i, n = 0; b < nwant && a < 1.2e6 && n < 400; b++) if (!have[b]) { a += want[b].p.w * want[b].p.h; n++; }
        if (!n) continue;
        s = need(malloc(n * sizeof *s)); j = need(malloc(2 * n * sizeof *j));
        for (n = 0, x = i; x < b; x++) if (!have[x]) {
            Pic *q = &want[x].p; int m = q->w * q->h, clear = 0; u8 *rgb = need(malloc(m * 3)), *kn = need(malloc(m));
            s[n].who = x; s[n].rgb = nj; s[n].al = -1;
            for (y = 0; y < m; y++) { for (c = 0; c < 3; c++) rgb[y * 3 + c] = q->p[y * 4 + c]; kn[y] = q->p[y * 4 + 3] >= (want[x].portrait ? 200 : 16); clear |= q->p[y * 4 + 3] < 255; }
            if (clear) spread(rgb, kn, q->w, q->h);
            { Job *t = &j[nj++]; int k, X, Y; *t = trimmed(rgb, q->w, q->h);
              for (k = 0; letters[k].file; k++) if (ends(want[x].name, letters[k].file)) {
                if (!t->exact) t->exact = need(calloc(t->w * t->h, 1));
                for (Y = letters[k].y; Y < letters[k].y + letters[k].h && Y < t->h; Y++) for (X = letters[k].x; X < letters[k].x + letters[k].w && X < t->w; X++) t->exact[Y * t->w + X] = 1; } }
            if (clear) {
                for (y = 0; y < m; y++) memset(rgb + y * 3, want[x].portrait ? (q->p[y * 4 + 3] ? 255 : 0) : q->p[y * 4 + 3], 3);
                s[n].al = nj; j[nj++] = trimmed(rgb, q->w, q->h);
            }
            free(rgb); free(kn); n++;
        }
        upscale(j, nj, a, settle);
        for (y = 0; y < n; y++) {
            Want *w = &want[s[y].who]; Job *r = &j[s[y].rgb], *l = s[y].al >= 0 ? &j[s[y].al] : NULL; int W = w->p.w * K, H = w->p.h * K, k, lv; u8 *o = need(malloc(W * H * 4)), *d; size_t len;
            for (k = 0; k < W * H; k++) { int X = k % W, Y = k / W; u8 *v = o + k * 4;
                memcpy(v, r->big + (AT(Y, r->h * K) * r->w * K + AT(X, r->w * K)) * 3, 3); v[3] = l ? l->big[(AT(Y, l->h * K) * l->w * K + AT(X, l->w * K)) * 3 + 1] : 255; }
            d = squeeze(o, W, H, l != NULL, &len, &lv); { mz_ulong z = mz_compressBound((mz_ulong)len); u8 *q = need(malloc(z)); if (mz_compress2(q, &z, d, (mz_ulong)len, 7) != MZ_OK) die(1, "out of memory");
              pack_put(&p, w->key, l ? HD_DXT5 : HD_DXT1, W, H, lv, q, z); free(q); }
            
            free(d); free(o); done += w->p.w * w->p.h; show(0);
        }
        pack_sync(&p);
        for (y = 0; y < nj; y++) { free(j[y].in); free(j[y].big); free(j[y].exact); } free(j); free(s);
    }
    pack_finish(&p); done = total; show(0); printf("%s%d sharper pictures made.\n", plain ? "" : "\n", nwant);
}

/* --- films ------------------------------------------------------------------------ */
typedef struct { char path[1500], name[120]; int frames; } Film;
static Film film[64]; static int nfilm;
static void film_one(void *u, const char *n, int d) {
    Walk *w = u, v; char p[2048], q[600]; FILE *f; u8 h[64];
    cat(p, sizeof p, w->dir, n); snprintf(q, sizeof q, "%s%s%s", w->name, *w->name ? "-" : "", n);
    if (d) { v.dir = p; v.name = q; listdir(p, film_one, &v); return; }
    if (!ends(n, ".avi") || nfilm == 64 || strlen(p) >= sizeof film->path || strlen(q) >= sizeof film->name || !(f = xopen(p, "rb"))) return;
    if (fread(h, 1, 64, f) == 64 && !memcmp(h + 24, "avih", 4)) { char *s; Film *m = &film[nfilm]; strcpy(m->path, p); strcpy(m->name, q); for (s = m->name; *s; s++) if (*s >= 'A' && *s <= 'Z') *s += 32;
        s[-4] = 0; m->frames = (int)le(h + 48); if (!only_film || strstr(m->name, only_film)) nfilm++; }
    fclose(f);
}
static int by_film(const void *a, const void *b) { return strcmp(((const Film *)a)->name, ((const Film *)b)->name); }
typedef struct { u8 *p; size_t n, cap; } Buf;
static void to_buf(void *u, void *d, int n) { Buf *b = u; if (b->n + n > b->cap) b->p = need(realloc(b->p, b->cap = b->cap * 2 + n)); memcpy(b->p + b->n, d, n); b->n += n; }
/* Runs the decoder and puts all frames in a file. Returns it open for reading, or NULL. */
static FILE *decode(char **av, const char *tmp, u32 h[6], int frames) {
    Child c; FILE *in, *o; int code = 1, i, ok = 0; size_t n = 0; u8 *b = NULL;
    if (!(o = xopen(tmp, "w+b"))) full();
    if (!start(av, NULL, &in, &c)) die(1, "cannot start %s", av[0]);
    if (fread(h, 4, 6, in) == 6 && !memcmp(h, "LCF1", 4) && h[1] >= 16 && h[1] <= 1024 && h[2] >= 16 && h[2] <= 1024) {
        if ((int)h[3] < frames) frames = (int)h[3];
        n = (size_t)((h[1] * 3 + 3) & ~3u) * h[2]; b = need(malloc(n));
        for (i = 0; i < frames && fread(b, 1, n, in) == n; i++) if (fwrite(b, 1, n, o) != n) full();
        ok = i == frames && !fflush(o);
    }
    free(b); fclose(in); if (ok) { if (!finished(c, 0, &code)) kill_child(c); return o; }
    finished(c, 1, &code); fclose(o); return NULL;
}
static void film_ready(Job *j) {
    Buf b = { 0 }; tint(j);
    if (!stbi_write_jpg_to_func(to_buf, &b, j->w * K, j->h * K, 3, j->big, 82)) die(1, "out of memory");
    j->jpg = b.p; j->njpg = b.n; free(j->in); free(j->big); j->in = j->big = NULL;
}
enum { BATCH = 60 };
static void films(const char *cd, char **dec) {
    char dir[1200], name[1400]; Walk w = { cd, "" }; int i, k; Pack p[1];
    cat(dir, sizeof dir, cd, "intro"); w.dir = dir; listdir(dir, film_one, &w); if (!nfilm) die(1, "no films in %s", dir);
    qsort(film, nfilm, sizeof *film, by_film); cat(dir, sizeof dir, out, "films"); if (!xmkdir(dir)) full();
    for (i = 0; i < nfilm; i++) { if (only_frames && film[i].frames > only_frames) film[i].frames = only_frames; total += film[i].frames * 64000.;
        snprintf(name, sizeof name, "%s%c%s.hdp", dir, SEP, film[i].name); if (pack_done(name)) done += film[i].frames * 64000.; }
    if (freespace(out) < (total - done) / 64000 * 1.6e5 + 5e8) die(4, "needs %.1f GB free", ((total - done) / 64000 * 1.6e5 + 5e8) / 1e9);
    before = done; t0 = seconds();
    for (i = 0; i < nfilm; i++) {
        Film *m = &film[i]; char *av[40], tmp[1200]; FILE *f; u32 h[6]; int tries, W, H, line; u8 *raw;
        snprintf(name, sizeof name, "%s%c%s.hdp", dir, SEP, m->name); if (pack_done(name)) continue;
        snprintf(what, sizeof what, "film %d of %d", i + 1, nfilm); pack_open(p, name);
        done += (double)(p->n < (u32)m->frames ? p->n : (u32)m->frames) * 64000; before += p->n * 64000.; show(0);
        if (p->n < (u32)m->frames) {
            for (k = 0; dec[k] && k < 38; k++) { char *s = strstr(dec[k], "{}"); if (s) { const char *rel = m->path + strlen(cd) + 1; size_t z = strlen(dec[k]) + strlen(m->path) + 8; av[k] = need(malloc(z));
                /* "{}" is the whole path; "D:\{}" is the path from the disc's top folder, as Windows writes it */
                if (s == dec[k]) snprintf(av[k], z, "%s%s", m->path, s + 2); else { char *t; snprintf(av[k], z, "%.*s%s%s", (int)(s - dec[k]), dec[k], rel, s + 2); for (t = av[k] + (s - dec[k]); *t; t++) if (*t == '/') *t = '\\'; } } else av[k] = dec[k]; }
            av[k] = NULL;
            /* The whole film is decoded first, in a few seconds, and kept in work/. On Linux the
             * decoder shares the game's Wine, which ends when the game is closed: then once more. */
            cat(tmp, sizeof tmp, work, "film.raw");
            for (tries = 0, f = NULL; !f; tries++) {
                if (tries == 5) die(1, "%s cannot be decoded", m->path);
                if (tries) { double t = seconds(); while (seconds() - t < 3 * tries) rest(); }
                f = decode(av, tmp, h, m->frames);
            }
            W = (int)h[1]; H = (int)h[2]; line = (W * 3 + 3) & ~3; raw = need(malloc(line * H)); if ((int)h[3] < m->frames) m->frames = (int)h[3];
            fseeko(f, (long long)p->n * line * H, SEEK_SET);
            while (p->n < (u32)m->frames) {
                Job j[BATCH]; u64 key[BATCH]; int same[BATCH], n, nj = 0, x, y;
                for (n = 0; n < BATCH && p->n + n < (u32)m->frames; n++) {
                    if (fread(raw, 1, line * H, f) != (size_t)line * H) die(1, "cannot read %s", tmp);
                    key[n] = hd_frame_key(raw, W, H); same[n] = 0;
                    for (k = 0; k < n && !same[n]; k++) same[n] = key[k] == key[n];
                    for (k = 0; k < (int)p->n && !same[n]; k++) same[n] = p->e[k].key == key[n];
                    if (same[n]) continue;
                    memset(&j[nj], 0, sizeof *j); j[nj].w = W; j[nj].h = H; j[nj].in = need(malloc(W * H * 3));
                    for (y = 0; y < H; y++) for (x = 0; x < W; x++) { const u8 *s = raw + (H - 1 - y) * line + x * 3; u8 *d = j[nj].in + (y * W + x) * 3; d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; }
                    nj++;
                }
                upscale(j, nj, n * 64000., film_ready);
                for (k = nj = 0; k < n; k++) {
                    if (same[k]) { pack_put(p, key[k], HD_SAME, 0, 0, 0, "", 0); continue; }
                    pack_put(p, key[k], HD_JPEG, W * K, H * K, 1, j[nj].jpg, j[nj].njpg); free(j[nj].jpg); nj++;
                }
                pack_sync(p); done += n * 64000.; show(0);
            }
            fclose(f); xunlink(tmp); free(raw);
        }
        if (only_frames) { fclose(p->f); free(p->e); } else pack_finish(p);
    }
    if (!only_frames && !only_film) { snprintf(name, sizeof name, "%s%call", dir, SEP); if (!spit(name, "", 0)) full(); }     /* tells "status" that none is missing */
    done = total; show(0); printf("%s%d sharper films made.\n", plain ? "" : "\n", nfilm);
}

/* --- is there a graphics card for it? ------------------------------------------------ */
static int check(int quiet) {
    typedef struct { u32 api, driver, vendor, device, type; char name[256]; u8 rest[4096]; } Props;
    typedef struct { u32 ntype; struct { u32 flags, heap; } type[32]; u32 nheap; struct { u64 size; u32 flags, pad; } heap[16]; u8 rest[512]; } Mem;
    typedef struct { u32 flags, count, bits, g[3]; } Queue;
    typedef void *(VKCALL *Get)(void *, const char *);
    struct { u32 s; const void *n; const char *a; u32 av; const char *e; u32 ev, api; } app = { 0, NULL, "hdmake", 1, "", 0, 1u << 22 };
    struct { u32 s; const void *n; u32 f; const void *app; u32 nl; const void *l; u32 ne; const void *e; } ci = { 1, NULL, 0, &app, 0, NULL, 0, NULL };
    void *l = lib(VULKAN), *inst = NULL, *dev[16]; u32 n = 16, i, k; Get get; int found = 0;
    if (!l || !(get = (Get)sym(l, "vkGetInstanceProcAddr"))) { if (!quiet) printf("no: Vulkan is not installed\n"); return 0; }
    { int (VKCALL *mk)(const void *, const void *, void **) = (int (VKCALL *)(const void *, const void *, void **))get(NULL, "vkCreateInstance"); if (!mk || mk(&ci, NULL, &inst)) { if (!quiet) printf("no: Vulkan does not start\n"); return 0; } }
    { int (VKCALL *en)(void *, u32 *, void **) = (int (VKCALL *)(void *, u32 *, void **))get(inst, "vkEnumeratePhysicalDevices");
      void (VKCALL *gp)(void *, Props *) = (void (VKCALL *)(void *, Props *))get(inst, "vkGetPhysicalDeviceProperties");
      void (VKCALL *gm)(void *, Mem *) = (void (VKCALL *)(void *, Mem *))get(inst, "vkGetPhysicalDeviceMemoryProperties");
      void (VKCALL *gq)(void *, u32 *, Queue *) = (void (VKCALL *)(void *, u32 *, Queue *))get(inst, "vkGetPhysicalDeviceQueueFamilyProperties");
      void (VKCALL *bye)(void *, const void *) = (void (VKCALL *)(void *, const void *))get(inst, "vkDestroyInstance");
      if (en && gp && gm && gq && en(inst, &n, dev) >= 0) for (i = 0; i < n && !found; i++) {
        static Props p; static Mem m; Queue q[16]; u32 nq = 16; u64 big = 0; int comp = 0;
        gp(dev[i], &p); gm(dev[i], &m); gq(dev[i], &nq, q); p.name[255] = 0;
        for (k = 0; k < m.nheap && k < 16; k++) if (m.heap[k].size > big) big = m.heap[k].size;
        for (k = 0; k < nq; k++) comp |= q[k].flags & 2;
        if (p.type != 4 && comp && big >= 900u << 20) { found = 1; if (!quiet) printf("yes: %s\n", p.name); }     /* 4: no card, only the processor */
      }
      if (bye) bye(inst, NULL); }
    if (!found && !quiet) printf("no: no graphics card with Vulkan and 1 GB of memory\n");
    return found;
}

/* Takes the program and the one model that is used out of the downloaded zip. */
static void unzip(const char *zip, const char *dir) {
    static const char *const want[] = { "realesrgan-ncnn-vulkan", "realesrgan-ncnn-vulkan.exe", "vcomp140.dll", "vcomp140d.dll", "models/realesr-animevideov3-x4.bin", "models/realesr-animevideov3-x4.param" };
    size_t n, z, i; u8 *b = slurp(zip, &n); mz_zip_archive a; char p[1300]; int got = 0; memset(&a, 0, sizeof a);
    if (!b || !mz_zip_reader_init_mem(&a, b, n, 0)) die(1, "%s is not a zip file", zip);
    if (!xmkdir(dir) || !xmkdir(cat(p, sizeof p, dir, "models"))) die(4, "cannot write %s", dir);
    for (i = 0; i < sizeof want / sizeof *want; i++) {
        int k = mz_zip_reader_locate_file(&a, want[i], NULL, 0); void *d; if (k < 0) continue;
        d = need(mz_zip_reader_extract_to_heap(&a, (mz_uint)k, &z, 0)); cat(p, sizeof p, dir, want[i]);
        if (!spit(p, d, z)) die(4, "cannot write %s", p);
        mz_free(d); got++;
#ifndef _WIN32
        if (!i) chmod(p, 0755);
#endif
    }
    if (got < 3) die(1, "%s is not the right download", zip);
}
typedef struct { const char *dir; int full, part, kill; } Look;
static void look_one(void *u, const char *n, int d) {
    Look *k = u; char q[2400]; int f = ends(n, ".hdp"), p = ends(n, ".hdp.part"); if (d || (!f && !p)) return;
    k->full += f; k->part += p; if (k->kill) { cat(q, sizeof q, k->dir, n); xunlink(q); }
}
static int status(const char *o) {
    char q[1300], d[1200]; Look k = { d, 0, 0, 0 }; int f, p;
    cat(q, sizeof q, o, "pictures.hdp"); f = pack_done(q); strcat(q, ".part"); p = there(q); printf("pictures %s\n", f ? "done" : p ? "part" : "no");
    cat(d, sizeof d, o, "films"); listdir(d, look_one, &k); cat(q, sizeof q, d, "all"); f = there(q); printf("films %s\n", f ? "done" : k.full + k.part ? "part" : "no");
    cat(q, sizeof q, o, "lock"); if (held(q)) printf("running\n");
    return 0;
}
static int removal(const char *o, const char *which) {
    char q[1300], d[1200]; Look k = { d, 0, 0, 1 };
    cat(q, sizeof q, o, "lock"); if (held(q)) die(5, "it is running; stop it first");
    if (!strcmp(which, "pictures")) { cat(q, sizeof q, o, "pictures.hdp"); xunlink(q); strcat(q, ".part"); xunlink(q); }
    else if (!strcmp(which, "films")) { cat(d, sizeof d, o, "films"); cat(q, sizeof q, d, "all"); xunlink(q); listdir(d, look_one, &k); }
    else return 2;
    cat(q, sizeof q, o, "work"); cat(d, sizeof d, q, "in"); listdir(d, rm_one, d); cat(d, sizeof d, q, "out"); listdir(d, rm_one, d); listdir(q, rm_one, q); return 0;
}
static int run(int argc, char **argv) {
    char *a[64]; int n = 0, i; char q[1300];
    for (i = 1; i < argc && n < 63; i++) {
        if (!strcmp(argv[i], "--plain")) plain = 1;
        else if (!strcmp(argv[i], "--disc") && i + 1 < argc) disc = argv[++i];
        else if (!strcmp(argv[i], "--film") && i + 1 < argc) only_film = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) only_frames = atoi(argv[++i]);
        else a[n++] = argv[i];
    }
    a[n] = NULL;
    if (n == 1 && !strcmp(a[0], "check")) return check(0) ? 0 : 3;
    if (n == 2 && !strcmp(a[0], "list")) { collect(a[1]); for (i = 0; i < nwant; i++) printf("%016llx %dx%d %s\n", (unsigned long long)want[i].key, want[i].p.w, want[i].p.h, want[i].name); return 0; }
    if (n == 3 && !strcmp(a[0], "unzip")) { unzip(a[1], a[2]); return 0; }
    if (n == 2 && !strcmp(a[0], "status")) return status(a[1]);
    if (n == 2 && !strcmp(a[0], "stop")) { cat(q, sizeof q, a[1], "lock"); if (!held(q)) return 0; cat(q, sizeof q, a[1], "stop"); return !spit(q, "", 0); }
    if (n == 3 && !strcmp(a[0], "remove")) return removal(a[1], a[2]);
    if (!(n == 4 && !strcmp(a[0], "pictures")) && !(n >= 5 && !strcmp(a[0], "films"))) {
        printf("hdmake check | pictures GAME UPSCALER OUT | films CD UPSCALER OUT DECODER... | unzip ZIP DIR | status OUT | stop OUT | remove OUT pictures|films\n"); return 2; }
    if (!check(1)) die(3, "this PC has no graphics card that can do it (Vulkan)");
    snprintf(upscaler, sizeof upscaler, "%s", a[2]); snprintf(out, sizeof out, "%s", a[3]);
    if (!xmkdir(out)) full();
    cat(q, sizeof q, out, "lock"); if (!lockfile(q)) die(5, "it is already running");
    cat(q, sizeof q, out, "stop"); if (there(q)) xunlink(q);
    cat(work, sizeof work, out, "work"); if (!xmkdir(work)) full();
    be_nice();
    if (!strcmp(a[0], "pictures")) pictures(a[1]); else films(a[1], a + 4);
    return 0;
}
#ifdef _WIN32
int wmain(int argc, wchar_t **w) {
    char **v = need(malloc((argc + 1) * sizeof *v)); int i;
    for (i = 0; i < argc; i++) { int n = WideCharToMultiByte(CP_UTF8, 0, w[i], -1, NULL, 0, NULL, NULL); v[i] = need(malloc(n)); WideCharToMultiByte(CP_UTF8, 0, w[i], -1, v[i], n, NULL, NULL); }
    v[argc] = NULL; SetConsoleOutputCP(CP_UTF8); return run(argc, v);
}
#else
int main(int argc, char **v) { return run(argc, v); }
#endif
