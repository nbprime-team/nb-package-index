/* nbfont.c -- unified font interface: SCF1 bitmap table and TTF (via nb-freetype). */
#include "nbfont.h"
#include <stddef.h>

typedef struct nbfont_host nbfont_host;
static const nbfont_host *g_h;
static char g_err[128];

static void err(const char *s)
{
    unsigned i = 0;
    if (!s) { g_err[0] = 0; return; }
    while (s[i] && i + 1 < sizeof g_err) { g_err[i] = s[i]; ++i; }
    g_err[i] = 0;
}

unsigned nbfont_version(void) { return (NBFONT_API_MAJOR << 16) | NBFONT_API_MINOR; }

int nbfont_bind(const nbfont_host *h)
{
    if (!h || h->abi != 1u) return -1;
    if (!h->alloc || !h->free) return -1;
    g_h = h;
    return 0;
}

const char *nbfont_error(void) { return g_err; }

/* ---- SCF1 bitmap table -------------------------------------------------- */
typedef struct {
    const unsigned short *cps;
    const unsigned short *widths;
    const unsigned *offs;
    const unsigned short *rows;
    unsigned n;
} scfont;

static unsigned rd32(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) |
           ((unsigned)p[3] << 24);
}

static int scf_open(const unsigned char *p, unsigned size, scfont *out)
{
    unsigned n, rows, need;
    if (!p || size < 12) return -1;
    if (p[0] != 'S' || p[1] != 'C' || p[2] != 'F' || p[3] != '1') return -2;
    n = rd32(p + 4);
    rows = rd32(p + 8);
    need = 12u + 8u * n + 2u * rows;
    if (!n || size < need) return -3;
    out->cps = (const unsigned short *)(const void *)(p + 12);
    out->widths = (const unsigned short *)(const void *)(p + 12 + 2 * n);
    out->offs = (const unsigned *)(const void *)(p + 12 + 4 * n);
    out->rows = (const unsigned short *)(const void *)(p + 12 + 8 * n);
    out->n = n;
    return 0;
}

static const unsigned short *scf_lookup(const scfont *f, unsigned cp, unsigned *w)
{
    int lo = 0, hi;
    if (!f || !f->n) { if (w) *w = 8; return 0; }
    hi = (int)f->n - 1;
    while (lo <= hi) {
        unsigned mid = ((unsigned)lo + (unsigned)hi) >> 1;
        unsigned c = f->cps[mid];
        if (c == cp) {
            if (w) *w = f->widths[mid];
            return &f->rows[f->offs[mid]];
        }
        if (c < cp) lo = (int)mid + 1;
        else hi = (int)mid - 1;
    }
    if (w) *w = 8;
    return 0;
}

/* ---- face --------------------------------------------------------------- */
typedef struct {
    int kind;                 /* 0 = SCF1 bitmap, 1 = TTF */
    unsigned char *buf;       /* SCF1 data (owned) */
    scfont scf;
    void *ttf;                /* nb-freetype handle */
    void *lib;                /* nb-freetype module */
    int px;
} face;

/* nb-freetype entry table (append-only indexes, see nbfreetype.h) */
typedef struct {
    int (*version)(void);
    int (*bind)(const void *mem, unsigned budget);
    void *(*open)(const unsigned char *face, unsigned len, int px, int *err);
    int (*measure)(void *h, const char *utf8);
    int (*draw)(void *h, int x, int baseline, const char *utf8,
                unsigned colour, const void *fb);
    int (*stats)(void *h, unsigned *used, unsigned *peak);
    int (*close)(void *h);
    int (*metrics)(void *h, int *asc, int *desc, int *line);
    void *(*open_file)(const char *path, unsigned off, unsigned len, int px,
                       int *err);
} nbft_api;
static nbft_api g_ft;
static void *g_ft_lib;
static int g_ft_ok;

typedef struct {
    void *(*alloc)(unsigned);
    void (*free)(void *);
    void *(*open)(const char *, const char *);
    int (*read)(void *, void *, int);
    int (*seek)(void *, int, int);
    void (*close)(void *);
} nbft_mem;

static int ensure_ft(void)
{
    void *lib = 0;
    if (g_ft_ok) return 0;
    if (!g_h->lib_open || !g_h->lib_entry || !g_h->lib_close) return -1;
    if (g_h->lib_open("nb-freetype.nbl", (1u << 16) | 0u, "nb-freetype.nbl",
                      &lib) != 0 || !lib)
        return -1;
    g_ft.version = g_h->lib_entry(lib, 0);
    g_ft.bind = g_h->lib_entry(lib, 1);
    g_ft.open = g_h->lib_entry(lib, 2);
    g_ft.measure = g_h->lib_entry(lib, 3);
    g_ft.draw = g_h->lib_entry(lib, 4);
    g_ft.stats = g_h->lib_entry(lib, 5);
    g_ft.close = g_h->lib_entry(lib, 6);
    g_ft.metrics = g_h->lib_entry(lib, 7);
    g_ft.open_file = g_h->lib_entry(lib, 8);
    if (!g_ft.open_file || !g_ft.draw || !g_ft.bind) {
        g_h->lib_close(lib);
        return -1;
    }
    {
        /* STATIC: nbfreetype_bind stores the POINTER (S.mem = mem), not
         * a copy -- a stack local here dangles on return and the next call
         * jumps through a dead callback (SIGILL). */
        static nbft_mem mem;
        mem.alloc = g_h->alloc;
        mem.free = g_h->free;
        mem.open = g_h->open;
        mem.read = g_h->read;
        mem.seek = g_h->seek;
        mem.close = g_h->close;
        if (g_ft.bind(&mem, 1024u * 1024u) != 0) {
            g_h->lib_close(lib);
            return -1;
        }
    }
    g_ft_lib = lib;
    g_ft_ok = 1;
    return 0;
}

static int is_sfnt(const unsigned char *b, unsigned n)
{
    if (n < 4) return 0;
    if (b[0] == 0 && b[1] == 1 && b[2] == 0 && b[3] == 0) return 1;
    if (b[0] == 'O' && b[1] == 'T' && b[2] == 'T' && b[3] == 'O') return 1;
    if (b[0] == 't' && b[1] == 't' && b[2] == 'c' && b[3] == 'f') return 1;
    if (b[0] == 't' && b[1] == 'r' && b[2] == 'u' && b[3] == 'e') return 1;
    return 0;
}

void *nbfont_open(const char *path, unsigned off, unsigned len, int px, int *perr)
{
    face *f;
    unsigned char hdr[16];
    int n;
    if (perr) *perr = NBFONT_OK;
    if (!g_h) { err("bind not called"); if (perr) *perr = NBFONT_E_STATE; return 0; }
    if (!path) { err("no path"); if (perr) *perr = NBFONT_E_ARG; return 0; }
    if (px < 6 || px > 64) { err("px out of range"); if (perr) *perr = NBFONT_E_PX; return 0; }

    /* read the head: detect the format */
    {
        void *fh = g_h->open ? g_h->open(path, "rb") : 0;
        if (!fh) { err("cannot open font"); if (perr) *perr = NBFONT_E_FONT; return 0; }
        if (off) g_h->seek(fh, (int)off, 0);
        n = g_h->read(fh, hdr, 16);
        g_h->close(fh);
        if (n < 4) { err("short font"); if (perr) *perr = NBFONT_E_FONT; return 0; }
    }

    f = (face *)g_h->alloc((unsigned)sizeof(face));
    if (!f) { err("out of memory"); if (perr) *perr = NBFONT_E_MEM; return 0; }
    f->buf = 0; f->ttf = 0; f->lib = 0; f->px = px; f->scf.n = 0;

    if (hdr[0] == 'S' && hdr[1] == 'C' && hdr[2] == 'F' && hdr[3] == '1') {
        /* 整份读进内存。**必须由调用方给 len**（它的 nb_size 就有）。
         * 以前 len==0 时猜 1 MB 去 alloc：真机固件堆给不出来，open 失败 →
         * 上层拿着空 face 就画不出字（屏幕像死掉一样）。 */
        unsigned total = 0;
        unsigned char *buf;
        void *fh;
        if (!len) {
            g_h->free(f);
            err("font length required");
            if (perr) *perr = NBFONT_E_ARG;
            return 0;
        }
        buf = (unsigned char *)g_h->alloc(len);
        if (!buf) { g_h->free(f); err("out of memory"); if (perr) *perr = NBFONT_E_MEM; return 0; }
        fh = g_h->open(path, "rb");
        if (!fh) { g_h->free(buf); g_h->free(f); err("cannot open font"); if (perr) *perr = NBFONT_E_FONT; return 0; }
        if (off) g_h->seek(fh, (int)off, 0);
        {
            unsigned got = 0;
            while (got < len) {
                int r = g_h->read(fh, buf + got, (int)(len - got));
                if (r <= 0) break;
                got += (unsigned)r;
            }
            total = got;
        }
        g_h->close(fh);
        if (scf_open(buf, total, &f->scf) != 0) {
            g_h->free(buf); g_h->free(f);
            err("bad bitmap font"); if (perr) *perr = NBFONT_E_FONT; return 0;
        }
        f->kind = 0;
        f->buf = buf;
        return f;
    }

    if (is_sfnt(hdr, 16)) {
        if (ensure_ft() != 0) {
            g_h->free(f);
            err("TTF backend unavailable");
            if (perr) *perr = NBFONT_E_BACKEND;
            return 0;
        }
        f->ttf = g_ft.open_file(path, off, len, px, perr);
        if (!f->ttf) {
            g_h->free(f);
            err("cannot open TTF");
            if (perr && !*perr) *perr = NBFONT_E_FONT;
            return 0;
        }
        f->kind = 1;
        return f;
    }

    g_h->free(f);
    err("unknown font format");
    if (perr) *perr = NBFONT_E_FONT;
    return 0;
}

int nbfont_close(void *vf)
{
    face *f = (face *)vf;
    if (!f) return -1;
    if (f->kind == 1 && f->ttf) {
        if (g_ft.close) g_ft.close(f->ttf);
    } else if (f->buf) {
        g_h->free(f->buf);
    }
    g_h->free(f);
    return 0;
}

int nbfont_metrics(void *vf, int *asc, int *desc, int *line)
{
    face *f = (face *)vf;
    if (!f) return -1;
    if (f->kind == 1 && g_ft.metrics) return g_ft.metrics(f->ttf, asc, desc, line);
    if (asc) *asc = 12;
    if (desc) *desc = 4;
    if (line) *line = 16;
    return 0;
}

/* utf8 -> codepoint iteration */
static unsigned next_cp(const unsigned char **pp)
{
    const unsigned char *p = *pp;
    unsigned c = *p++;
    if (c >= 0xF0) {
        c = ((c & 7u) << 18) | ((unsigned)(p[0] & 63) << 12) |
            ((unsigned)(p[1] & 63) << 6) | (unsigned)(p[2] & 63);
        p += 3;
    } else if (c >= 0xE0) {
        c = ((c & 15u) << 12) | ((unsigned)(p[0] & 63) << 6) | (unsigned)(p[1] & 63);
        p += 2;
    } else if (c >= 0xC0) {
        c = ((c & 31u) << 6) | (unsigned)(p[0] & 63);
        p += 1;
    }
    *pp = p;
    return c;
}

int nbfont_measure(void *vf, const char *utf8)
{
    face *f = (face *)vf;
    if (!f || !utf8) return -1;
    if (f->kind == 1 && g_ft.measure) return g_ft.measure(f->ttf, utf8);
    {
        const unsigned char *p = (const unsigned char *)utf8;
        int w = 0;
        while (*p) {
            unsigned cw = 8;
            unsigned cp = next_cp(&p);
            scf_lookup(&f->scf, cp, &cw);
            w += (int)cw;
        }
        return w;
    }
}

static void draw_bitmap(face *f, int x, int baseline, const char *utf8,
                        unsigned colour, const nbfont_fb *fb, int scale)
{
    const unsigned char *p = (const unsigned char *)utf8;
    int h = 16 * scale / 2, top = baseline - 12 * scale / 2;
    while (*p) {
        unsigned w = 8;
        unsigned cp = next_cp(&p);
        const unsigned short *rows = scf_lookup(&f->scf, cp, &w);
        int r, col;
        if (rows) {
            for (r = 0; r < 16; ++r) {
                unsigned bits = rows[r];
                int yy = top + r * scale / 2;
                if (yy < 0 || yy >= fb->h) continue;
                for (col = 0; col < (int)w; ++col) {
                    int xx;
                    if (!(bits & (0x8000u >> col))) continue;
                    xx = x + col * scale / 2;
                    if (xx < 0 || xx >= fb->w) continue;
                    fb->px[yy * fb->stride + xx] = colour;
                }
            }
        }
        x += (int)w * scale / 2;
    }
    (void)h;
}

int nbfont_draw(void *vf, int x, int baseline, const char *utf8, unsigned colour,
                const nbfont_fb *fb, int scale)
{
    face *f = (face *)vf;
    if (!f || !utf8 || !fb || !fb->px) return -1;
    if (scale != 1 && scale != 2 && scale != 4) return -1;
    if (f->kind == 1) {
        if (scale != 2) return -1;          /* TTF faces are rendered at px */
        if (!g_ft.draw) return -1;
        return g_ft.draw(f->ttf, x, baseline, utf8, colour, fb);
    }
    draw_bitmap(f, x, baseline, utf8, colour, fb, scale);
    return 0;
}
