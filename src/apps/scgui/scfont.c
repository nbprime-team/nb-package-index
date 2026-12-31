/* scfont.c -- glyph table loader for the sc-font resource (see gen_font.py). */
#include "scfont.h"

static unsigned rd32(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) |
           ((unsigned)p[3] << 24);
}

int scfont_open(const void *buf, unsigned size, scfont *out)
{
    const unsigned char *p = (const unsigned char *)buf;
    unsigned n, rows, need;
    if (!p || !out || size < 12) return -1;
    if (p[0] != 'S' || p[1] != 'C' || p[2] != 'F' || p[3] != '1') return -2;
    n = rd32(p + 4);
    rows = rd32(p + 8);
    need = 12u + 8u * n + 2u * rows;
    if (n == 0 || size < need) return -3;
    out->cps = (const uint16_t *)(const void *)(p + 12);
    out->widths = (const uint16_t *)(const void *)(p + 12 + 2 * n);
    out->offs = (const uint32_t *)(const void *)(p + 12 + 4 * n);
    out->rows = (const uint16_t *)(const void *)(p + 12 + 8 * n);
    out->n = n;
    return 0;
}

const uint16_t *scfont_lookup(const scfont *f, unsigned cp, unsigned *w)
{
    int lo = 0, hi;
    if (!f || !f->n) { if (w) *w = 8; return 0; }
    hi = (int)f->n - 1;
    /* 无符号 hi 在 cp 小于最小码点时下溢成 0xFFFFFFFF，mid 随即越界读取
     * ——真机上按"换行"（'\n' < 0x20）就是这个路径，直接重启。必须用有符号。 */
    while (lo <= hi) {
        unsigned mid = (lo + hi) >> 1;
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
