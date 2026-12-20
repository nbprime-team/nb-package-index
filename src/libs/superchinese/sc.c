/* sc.c -- SuperChinese pinyin input-method engine.
 *
 * Port of the PPL/MicroPython reference engine to C: syllable table binary
 * search, greedy LCP segmentation, word lookup through per-syllable group
 * indices, and candidate ordering (longer words first, then frequency).
 * The dictionary is dict.bin (v1.0.2); everything is read in place from the
 * caller's buffer, so a query performs no allocation and no file I/O.
 */
#include "sc.h"

typedef unsigned char u8;

static const u8 *g_d;
static unsigned g_size;
static unsigned g_nsyl, g_nchar;
static unsigned g_wcnt[8];
static const u8 *g_syl;       /* u32[n_syl] packed syllables       */
static const u8 *g_cidx;      /* u16[n_syl] per-syllable char start */
static const u8 *g_widx[8];   /* u16[n_syl] per-syllable word start */
static const u8 *g_csyl;      /* u16[n_char] global frequency index */
static const u8 *g_woff[8];   /* packed syllable ids, per word      */
static const u8 *g_gidx[8];   /* u16[word_count] physical indices   */
static const u8 *g_cfreq;     /* u16[n_char] codepoints (freq order)*/
static const u8 *g_foff[8];   /* u16[word_count*n] codepoints       */
static const char *g_err = "";

static unsigned rd16(const u8 *p, unsigned i)
{
    return (unsigned)p[2 * i] | ((unsigned)p[2 * i + 1] << 8);
}

static unsigned rd32(const u8 *p, unsigned i)
{
    return (unsigned)p[4 * i] | ((unsigned)p[4 * i + 1] << 8) |
           ((unsigned)p[4 * i + 2] << 16) | ((unsigned)p[4 * i + 3] << 24);
}

static unsigned pack6(const char *s, unsigned n)
{
    unsigned v = 0, i;
    for (i = 0; i < 6; ++i) {
        unsigned c = (i < n) ? (unsigned char)s[i] : 0;
        unsigned code = 0;
        if (c == ' ' || c == 0) code = 0;
        else if (c >= 'a' && c <= 'z') code = c - 96;
        else if (c >= 'A' && c <= 'Z') code = c - 64;
        else code = (c - 96) & 31u;
        v |= (code & 31u) << (5 * (5 - i));
    }
    return v;
}

static unsigned lower_bound(unsigned packed)
{
    unsigned lo = 0, hi = g_nsyl;
    while (lo < hi) {
        unsigned mid = (lo + hi) >> 1;
        if (rd32(g_syl, mid) < packed) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

static int get_sid(const char *s, unsigned n)
{
    unsigned p = pack6(s, n);
    unsigned lo = lower_bound(p);
    if (lo < g_nsyl && rd32(g_syl, lo) == p) return (int)lo;
    return -1;
}

static unsigned lcp5(unsigned pid, unsigned packed)
{
    unsigned x = pid ^ packed, l5 = 0;
    while (l5 < 30 && (x & (0x1Fu << (25 - l5))) == 0) l5 += 5;
    return l5 / 5;
}

static unsigned cut_len(const char *py, unsigned n)
{
    unsigned packed = pack6(py, n);
    unsigned lo = lower_bound(packed), best = 0;
    if (lo < g_nsyl && rd32(g_syl, lo) == packed)
        return n < 6 ? n : 6;
    if (lo > 0) best = lcp5(rd32(g_syl, lo - 1), packed);
    if (lo < g_nsyl) {
        unsigned l = lcp5(rd32(g_syl, lo), packed);
        if (l > best) best = l;
    }
    return best ? best : 1;
}

static int segment(const char *py, unsigned n, const char **seg,
                   unsigned *slen, int cap)
{
    int cnt = 0;
    unsigned i = 0;
    while (i < n && cnt < cap) {
        unsigned l = cut_len(py + i, n - i);
        seg[cnt] = py + i;
        slen[cnt] = l;
        ++cnt;
        i += l;
    }
    return cnt;
}

static void prefix_range(const char *p, unsigned n, unsigned *lo, unsigned *hi)
{
    char up[8];
    unsigned i;
    *lo = lower_bound(pack6(p, n));
    if (n > 6) n = 6;
    for (i = 0; i < n; ++i) up[i] = p[i];
    if (n == 0) { *hi = *lo; return; }
    up[n - 1] = (char)((unsigned char)p[n - 1] + 1);
    *hi = lower_bound(pack6(up, n));
}

static int seg_match(unsigned pid, unsigned p, int full, unsigned seglen)
{
    unsigned sh;
    if (full) return pid == p;
    sh = 30 - seglen * 5;
    return (pid >> sh) == (p >> sh);
}

static unsigned unpack_syl(const u8 *rec, unsigned n, unsigned *out)
{
    unsigned long long bits = 0;
    unsigned i;
    for (i = 0; i < n; ++i) {
        unsigned sh = 9 * i;
        unsigned long long v = 0;
        unsigned b;
        for (b = 0; b < 9; ++b) {
            unsigned bit = sh + b;
            if (rec[bit >> 3] & (1u << (bit & 7)))
                v |= 1ull << b;
        }
        bits |= v << sh;
    }
    for (i = 0; i < n; ++i)
        out[i] = (unsigned)((bits >> (9 * i)) & 0x1FFull);
    return 0;
}

static int query_words(const char **seg, const unsigned *slen, int n,
                       unsigned *out, int max)
{
    unsigned p0 = pack6(seg[0], slen[0]);
    int full0 = get_sid(seg[0], slen[0]) >= 0;
    unsigned lo, hi, sid0;
    int count = 0;

    if (n < 2 || n > 7) return 0;
    if (full0) {
        sid0 = (unsigned)get_sid(seg[0], slen[0]);
        lo = sid0;
        hi = sid0 + 1;
    } else {
        prefix_range(seg[0], slen[0], &lo, &hi);
    }
    for (sid0 = lo; sid0 < hi && count < max; ++sid0) {
        unsigned start = rd16(g_widx[n], sid0);
        unsigned end = (sid0 + 1 < g_nsyl) ? rd16(g_widx[n], sid0 + 1)
                                           : g_wcnt[n];
        unsigned k;
        for (k = start; k < end && count < max; ++k) {
            unsigned phys = rd16(g_gidx[n], k);
            unsigned rids[7];
            unsigned rec = phys * ((9 * n + 7) / 8);
            unsigned i;
            int ok = 1;
            unpack_syl(g_woff[n] + rec, (unsigned)n, rids);
            for (i = 1; i < (unsigned)n; ++i) {
                unsigned p = pack6(seg[i], slen[i]);
                int full = get_sid(seg[i], slen[i]) >= 0;
                if (!seg_match(rd32(g_syl, rids[i]), p, full, slen[i])) {
                    ok = 0;
                    break;
                }
            }
            if (ok) out[count++] = phys;
        }
    }
    (void)p0;
    /* sort physical indices ascending (frequency order within a word length) */
    {
        int a, b;
        for (a = 1; a < count; ++a) {
            unsigned v = out[a];
            b = a - 1;
            while (b >= 0 && out[b] > v) { out[b + 1] = out[b]; --b; }
            out[b + 1] = v;
        }
    }
    return count;
}

static int word_chars(unsigned phys, int n, unsigned *cp)
{
    unsigned i;
    for (i = 0; i < (unsigned)n; ++i)
        cp[i] = rd16(g_foff[n], phys * (unsigned)n + i);
    cp[n] = 0;
    return n;
}

int sc_query(const char *pinyin, sc_cand *out, int max)
{
    char buf[128];
    unsigned n = 0, i;
    const char *seg[8];
    unsigned slen[8];
    int ns, l, cnt = 0;
    unsigned pre[9];

    if (!g_syl || !pinyin || !out || max <= 0) return 0;
    /* lowercase + collapse whitespace */
    while (*pinyin && n + 1 < sizeof buf) {
        char c = *pinyin++;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\'') {
            if (n && buf[n - 1] != ' ') buf[n++] = ' ';
        } else {
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            buf[n++] = c;
        }
    }
    while (n && buf[n - 1] == ' ') --n;
    if (!n) return 0;
    buf[n] = 0;

    if (buf[0]) {
        /* any space? -> forced syllable boundaries */
        unsigned k;
        int has_space = 0;
        for (k = 0; k < n; ++k) if (buf[k] == ' ') { has_space = 1; break; }
        if (has_space) {
            ns = 0;
            k = 0;
            while (k < n) {
                unsigned st;
                while (k < n && buf[k] == ' ') ++k;
                if (k >= n) break;
                st = k;
                while (k < n && buf[k] != ' ') ++k;
                if (ns >= 8) return 0;
                if (get_sid(buf + st, k - st) < 0) return 0;
                seg[ns] = buf + st;
                slen[ns] = k - st;
                ++ns;
            }
        } else {
            ns = segment(buf, n, seg, slen, 8);
        }
    } else {
        ns = 0;
    }
    if (ns < 1) return 0;

    pre[0] = 0;
    for (i = 0; i < (unsigned)ns; ++i) pre[i + 1] = pre[i] + slen[i];

    /* words, longest first */
    for (l = ns; l >= 2 && cnt < max; --l) {
        unsigned phys[64];
        int np = query_words(seg, slen, l, phys, max - cnt > 64 ? 64 : max - cnt);
        int j;
        for (j = 0; j < np && cnt < max; ++j) {
            word_chars(phys[j], l, out[cnt].cp);
            out[cnt].len = (unsigned char)l;
            out[cnt].consumed = (unsigned char)pre[l];
            ++cnt;
        }
    }

    /* single characters */
    {
        int sid = get_sid(seg[0], slen[0]);
        if (sid >= 0) {
            unsigned start = rd16(g_cidx, (unsigned)sid);
            unsigned end = ((unsigned)sid + 1 < g_nsyl)
                         ? rd16(g_cidx, (unsigned)sid + 1) : g_nchar;
            unsigned k;
            for (k = start; k < end && cnt < max; ++k) {
                out[cnt].cp[0] = rd16(g_cfreq, k);
                out[cnt].cp[1] = 0;
                out[cnt].len = 1;
                out[cnt].consumed = (unsigned char)slen[0];
                ++cnt;
            }
        } else {
            unsigned lo, hi, sid0, k;
            unsigned pair[256][2];
            int np = 0;
            prefix_range(seg[0], slen[0], &lo, &hi);
            for (sid0 = lo; sid0 < hi; ++sid0) {
                unsigned start = rd16(g_cidx, sid0);
                unsigned end = (sid0 + 1 < g_nsyl) ? rd16(g_cidx, sid0 + 1)
                                                   : g_nchar;
                for (k = start; k < end && np < 256; ++k) {
                    pair[np][0] = rd16(g_csyl, k);
                    pair[np][1] = rd16(g_cfreq, k);
                    ++np;
                }
            }
            /* insertion sort by global frequency index */
            {
                int a, b;
                for (a = 1; a < np; ++a) {
                    unsigned f = pair[a][0], c = pair[a][1];
                    b = a - 1;
                    while (b >= 0 && pair[b][0] > f) {
                        pair[b + 1][0] = pair[b][0];
                        pair[b + 1][1] = pair[b][1];
                        --b;
                    }
                    pair[b + 1][0] = f;
                    pair[b + 1][1] = c;
                }
            }
            for (k = 0; k < (unsigned)np && cnt < max; ++k) {
                out[cnt].cp[0] = pair[k][1];
                out[cnt].cp[1] = 0;
                out[cnt].len = 1;
                out[cnt].consumed = (unsigned char)slen[0];
                ++cnt;
            }
        }
    }
    return cnt;
}

unsigned sc_version(void)
{
    return SC_VER(SC_ABI_MAJOR, SC_ABI_MINOR);
}

const char *sc_error(void)
{
    return g_err;
}

int sc_open(const void *dict, unsigned size)
{
    const u8 *d = (const u8 *)dict;
    unsigned off = 32, n;

    g_syl = 0;
    g_err = "";
    if (!d || size < 32) { g_err = "dict too small"; return -1; }
    if (!(d[0] == 'D' && d[1] == 'I' && d[2] == 'C' && d[3] == 'T')) {
        g_err = "bad magic";
        return -2;
    }
    g_nsyl = (unsigned)d[8] | ((unsigned)d[9] << 8);
    g_nchar = (unsigned)d[10] | ((unsigned)d[11] << 8);
    if (!g_nsyl || !g_nchar) { g_err = "empty table"; return -3; }
    for (n = 2; n <= 7; ++n)
        g_wcnt[n] = (unsigned)d[12 + 2 * (n - 2)] |
                    ((unsigned)d[13 + 2 * (n - 2)] << 8);

    g_d = d;
    g_size = size;
    g_syl = d + off; off += g_nsyl * 4;
    g_cidx = d + off; off += g_nsyl * 2;
    for (n = 2; n <= 7; ++n) { g_widx[n] = d + off; off += g_nsyl * 2; }
    g_csyl = d + off; off += g_nchar * 2;
    for (n = 2; n <= 7; ++n) {
        g_woff[n] = d + off;
        off += g_wcnt[n] * ((9 * n + 7) / 8);
    }
    for (n = 2; n <= 7; ++n) {
        g_gidx[n] = d + off;
        off += g_wcnt[n] * 2;
    }
    g_cfreq = d + off; off += g_nchar * 2;
    for (n = 2; n <= 7; ++n) {
        g_foff[n] = d + off;
        off += g_wcnt[n] * n * 2;
    }
    if (off > size) {
        g_syl = 0;
        g_err = "table exceeds dictionary";
        return -4;
    }
    return 0;
}

void sc_close(void)
{
    g_syl = 0;
    g_err = "";
}
