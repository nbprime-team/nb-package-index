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

/* ===================================================================
 * 1.1: all-parse lattice, Viterbi segmentation, learning, prediction,
 * user dictionary.
 *
 * Same rules as the rest of this file: no allocation, no file I/O, no
 * state of our own -- the learning / user / bigram tables live in the
 * caller's sc_ctx, the dictionary stays the one handed to sc_open().
 * =================================================================== */

#define SC_INF		0x3fffffff
#define SC_LMAX		32
#define SC_POOL		128
#define SC_BUCKET_CAP	12	/* 桶内是词频序，只看最前面的 */

#define SC_SEG_PREFIX	6	/* 简拼段：基础罚分 */
#define SC_LEN_BONUS	5	/* 每多一个字减 5 分（长词优先） */
#define SC_WORD_BONUS	6	/* 词（>=2 音节）整体再减 6：打完整音节时词排在单字前面 */
#define SC_LEARN_BOUND	(-8)	/* 命中用户的分词边界 */
#define SC_LEARN_TEXT	(-16)	/* 命中用户选过的词 */
#define SC_USER_WORD	(-32)	/* 用户词库 */
#define SC_PARTIAL	2	/* 没打满全串：每个剩余字母 +2 */

typedef struct {
	unsigned cp[SC_HIT_MAXCP + 1];
	unsigned char len;
	unsigned char consumed;
	unsigned char bound;
	unsigned char src;
	unsigned char start;	/* 这条边从哪个字母开始（0 = 候选；>0 = 只给整句路径用） */
	int score;
} sc_pool_rec;

static sc_pool_rec g_pool[SC_POOL];
static int g_pool_n;

static int sc_strlen(const char *s)
{
	int n = 0;
	while (s && s[n]) ++n;
	return n;
}

static int sc_strncmp(const char *a, const char *b, int n)
{
	int i;
	for (i = 0; i < n; ++i) {
		int d = (int)(unsigned char)a[i] - (int)(unsigned char)b[i];
		if (d) return d;
	}
	return 0;
}

static unsigned sc_hash(const char *s, int n)
{
	unsigned h = 2166136261u;
	int i;
	for (i = 0; i < n; ++i) { h ^= (unsigned char)s[i]; h *= 16777619u; }
	return h ^ ((unsigned)n << 24);
}

static int sc_decode_utf8(const char *s, unsigned *out, int cap)
{
	int n = 0, i = 0;
	while (s[i] && n < cap) {
		unsigned char c = (unsigned char)s[i];
		unsigned v;
		int k, j;
		if (c < 0x80) { v = c; k = 1; }
		else if (c < 0xE0) { v = c & 0x1Fu; k = 2; }
		else if (c < 0xF0) { v = c & 0x0Fu; k = 3; }
		else { v = c & 0x07u; k = 4; }
		for (j = 1; j < k; ++j)
			v = (v << 6) | ((unsigned char)s[i + j] & 0x3Fu);
		out[n++] = v;
		i += k;
	}
	out[n] = 0;
	return n;
}

static int packed_len(unsigned v)
{
	int n = 0;
	while (n < 6 && ((v >> (5 * (5 - n))) & 31u)) ++n;
	return n;
}

static int rank_cost(int r)
{
	if (r < 8) return r;
	if (r < 16) return 8 + (r - 8) / 2;
	if (r < 32) return 12 + (r - 16) / 4;
	return 16 + (r - 32) / 8;
}

static int cp_same(const unsigned *a, int an, const unsigned *b, int bn)
{
	int i;
	if (an != bn) return 0;
	for (i = 0; i < an; ++i) if (a[i] != b[i]) return 0;
	return 1;
}

/* pool 按文本去重，同文本保留最小分。返回池下标（满了 -1）。 */
static int pool_add(const unsigned *cp, int len, int consumed, unsigned bound,
		    int src, int start, int score)
{
	int i, idx;

	if (len > SC_HIT_MAXCP) len = SC_HIT_MAXCP;
	for (i = 0; i < g_pool_n; ++i) {
		if (cp_same(g_pool[i].cp, g_pool[i].len, cp, len)) {
			if (score < g_pool[i].score) {
				g_pool[i].score = score;
				g_pool[i].consumed = (unsigned char)consumed;
				g_pool[i].bound = (unsigned char)bound;
				g_pool[i].src = (unsigned char)src;
				g_pool[i].start = (unsigned char)start;
			}
			return i;
		}
	}
	if (g_pool_n >= SC_POOL) return -1;
	idx = g_pool_n++;
	for (i = 0; i < len; ++i) g_pool[idx].cp[i] = cp[i];
	g_pool[idx].cp[len] = 0;
	g_pool[idx].len = (unsigned char)len;
	g_pool[idx].consumed = (unsigned char)consumed;
	g_pool[idx].bound = (unsigned char)bound;
	g_pool[idx].src = (unsigned char)src;
	g_pool[idx].start = (unsigned char)start;
	g_pool[idx].score = score;
	return idx;
}

/* 小写化 + 去分隔符；' 和空格记成强制边界位（bit i = 第 i 个字母后断开）。 */
static int sc_letterise(const char *pinyin, char *key, unsigned *forced)
{
	int L = 0, sep = 1;
	unsigned m = 0;

	if (!pinyin) return -1;
	for (; *pinyin; ++pinyin) {
		unsigned char c = (unsigned char)*pinyin;
		if (c == '\'' || c == ' ' || c == '\t' || c == '\n' || c == '\r') {
			if (!sep && L > 0) { m |= 1u << (L - 1); sep = 1; }
			continue;
		}
		if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
		if (c < 'a' || c > 'z') return -1;
		if (L >= SC_LMAX - 1) break;
		key[L++] = (char)c;
		sep = 0;
	}
	key[L] = 0;
	*forced = m;
	return L;
}

static int cross_boundary(unsigned forced, int i, int j)
{
	int b;
	for (b = i; b < j - 1; ++b)
		if (forced & (1u << b)) return 1;
	return 0;
}

/* 词 w（k 个音节，物理号 phys）能否匹配 key[i..]？
 * 先走两条快路（全音节整段 / 末音节只给前缀），都不中且 abbrev 时再做
 * 一次小 DP（每音节可只给前缀，k<=7、L<=31）。
 * 返回吃掉的字母数（0 = 不匹配）；*miss = 总音节字母数 - 吃掉；
 * *wbound = 词内音节边界位（相对 i，不含最后一个音节之后）。 */
static int word_match(const char *key, int L, int i, unsigned phys, int k,
		      int *miss, unsigned *wbound, int abbrev)
{
	unsigned rids[8];
	int sl[8], total = 0, t, p, n, best;
	unsigned sp, wb = 0;
	unsigned char dp[8][SC_LMAX + 1];
	signed char pv[8][SC_LMAX + 1];

	unpack_syl(g_woff[k] + phys * ((9 * k + 7) / 8), (unsigned)k, rids);
	for (t = 0; t < k; ++t) {
		sl[t] = packed_len(rd32(g_syl, rids[t]));
		total += sl[t];
	}

	/* 快路 1：全音节整段 */
	p = i;
	for (t = 0; t < k; ++t) {
		sp = rd32(g_syl, rids[t]);
		if (L - p < sl[t]) break;
		if ((pack6(key + p, (unsigned)sl[t]) >> (5 * (6 - sl[t]))) !=
		    (sp >> (5 * (6 - sl[t])))) break;
		p += sl[t];
		if (t != k - 1) wb |= 1u << (p - 1 - i);
	}
	if (t == k) {
		if (miss) *miss = 0;
		if (wbound) *wbound = wb;
		return p - i;
	}

	/* 快路 2：末音节只给前缀（全拼打了一半） */
	p = i; wb = 0;
	for (t = 0; t < k; ++t) {
		int rem = L - p;
		sp = rd32(g_syl, rids[t]);
		if (t == k - 1 && rem >= 1 && rem < sl[t] &&
		    (pack6(key + p, (unsigned)rem) >> (5 * (6 - rem))) ==
		    (sp >> (5 * (6 - rem)))) {
			p += rem;
			if (miss) *miss = sl[t] - rem;
			if (wbound) *wbound = wb;
			return p - i;
		}
		if (rem < sl[t]) break;
		if ((pack6(key + p, (unsigned)sl[t]) >> (5 * (6 - sl[t]))) !=
		    (sp >> (5 * (6 - sl[t])))) break;
		p += sl[t];
		if (t != k - 1) wb |= 1u << (p - 1 - i);
	}
	if (!abbrev) return 0;

	/* 简拼：每个音节可只给前缀（1..sl 个字母），DP 取能吃最多的 */
	for (t = 0; t <= k; ++t)
		for (p = i; p <= L; ++p) { dp[t][p] = 0; pv[t][p] = -1; }
	dp[0][i] = 1;
	for (t = 0; t < k; ++t) {
		sp = rd32(g_syl, rids[t]);
		for (p = i; p <= L; ++p) {
			if (!dp[t][p]) continue;
			for (n = 1; n <= sl[t] && p + n <= L; ++n) {
				if ((pack6(key + p, (unsigned)n) >> (5 * (6 - n))) !=
				    (sp >> (5 * (6 - n)))) break;
				dp[t + 1][p + n] = 1;
				pv[t + 1][p + n] = (signed char)p;
			}
		}
	}
	best = -1;
	for (p = L; p >= i; --p) if (dp[k][p]) { best = p; break; }
	if (best < 0) return 0;
	wb = 0;
	{
		int q = best;
		for (t = k; t >= 1; --t) {
			int pp = pv[t][q];
			if (pp < 0) break;
			if (t != 1) wb |= 1u << (pp - 1 - i);
			q = pp;
		}
	}
	if (miss) *miss = total - (best - i);
	if (wbound) *wbound = wb;
	return best - i;
}

/* 强制边界不能落在一个音节内部：span 内 forced 的位必须是 wbound 的位。 */
static int bound_ok(unsigned forced, unsigned wbound, int i, int consumed)
{
	unsigned span = 0;
	int b;

	if (consumed <= 1) return 1;
	for (b = i; b < i + consumed - 1; ++b) span |= 1u << b;
	return (forced & span & ~(wbound << i)) == 0;
}

/* 学习表命中：返回折扣（<=0）。sig = 切分边界位（不含末尾）。
 * 同一个 key 可以有多条（不同切分/不同词），全都要看。 */
#define SC_LP_MAX 8

typedef struct {
	int n;
	unsigned bound[SC_LP_MAX];
	unsigned char len[SC_LP_MAX];
	unsigned cp[SC_LP_MAX][SC_HIT_MAXCP + 1];
} sc_lp;

static int learn_adj(const sc_lp *lp, const unsigned *cp, int len, unsigned sig)
{
	int d = 0, i;
	for (i = 0; i < lp->n; ++i) {
		if (lp->bound[i] == sig) d += SC_LEARN_BOUND;
		if (lp->len[i] == len && cp_same(lp->cp[i], lp->len[i], cp, len))
			d += SC_LEARN_TEXT;
	}
	return d;
}

int sc_query_ctx(const char *pinyin, const sc_ctx *ctx, sc_hit *out, int max)
{
	char key[SC_LMAX + 1];
	unsigned forced = 0;
	unsigned ends[SC_LMAX], pfx[SC_LMAX];
	int cost[SC_LMAX + 1], back[SC_LMAX + 1], bptr[SC_LMAX + 1];
	unsigned bmask[SC_LMAX + 1];
	int L, i, k, j, n;
	unsigned flags = ctx ? ctx->flags : 0;
	sc_lp lp;

	if (!g_syl || !pinyin || !out || max <= 0) return 0;
	L = sc_letterise(pinyin, key, &forced);
	if (L <= 0) return 0;

	/* ---- 位置格 ---- */
	for (i = 0; i < L; ++i) { ends[i] = 0; pfx[i] = 0; }
	for (i = 0; i < L; ++i) {
		for (k = 1; k <= 6 && i + k <= L; ++k) {
			if (cross_boundary(forced, i, i + k)) break;
			if (get_sid(key + i, (unsigned)k) >= 0) {
				ends[i] |= 1u << (i + k);
			} else if ((flags & SC_F_ABBREV) && k < 6) {
				unsigned lo, hi;
				prefix_range(key + i, (unsigned)k, &lo, &hi);
				if (lo < hi) pfx[i] |= 1u << (i + k);
			}
		}
	}

	/* ---- 学习表查找（同一个 key 可能有多条） ---- */
	lp.n = 0;
	if (ctx && (flags & SC_F_LEARN) && ctx->learn && ctx->nlearn) {
		unsigned h = sc_hash(key, L);
		unsigned e;
		for (e = 0; e < ctx->nlearn && lp.n < SC_LP_MAX; ++e) {
			const sc_learn *r = &ctx->learn[e];
			if (r->h != h || r->keylen != (unsigned char)L) continue;
			lp.bound[lp.n] = r->bound;
			lp.len[lp.n] = (unsigned char)sc_decode_utf8(r->text,
					lp.cp[lp.n], SC_HIT_MAXCP);
			lp.n++;
		}
	}

	g_pool_n = 0;

	/* ---- 用户词库：从位置 0 起，key 是输入的前缀 ---- */
	if (ctx && ctx->user && ctx->nuser) {
		unsigned e;
		for (e = 0; e < ctx->nuser; ++e) {
			const sc_userword *uw = &ctx->user[e];
			int ul = sc_strlen(uw->key);
			unsigned cps[SC_HIT_MAXCP + 1];
			int cn;
			if (ul <= 0 || ul > L) continue;
			if (sc_strncmp(uw->key, key, ul) != 0) continue;
			cn = sc_decode_utf8(uw->text, cps, SC_HIT_MAXCP);
			if (cn <= 0) continue;
			pool_add(cps, cn, ul, uw->bound, SC_SRC_USER, 0,
				 SC_USER_WORD + SC_PARTIAL * (L - ul));
		}
	}

	/* ---- Viterbi ---- */
	for (j = 0; j <= L; ++j) {
		cost[j] = SC_INF;
		back[j] = -1;
		bptr[j] = -1;
		bmask[j] = 0;
	}
	cost[0] = 0;

	for (i = 0; i < L; ++i) {
		unsigned bits;
		if (cost[i] >= SC_INF) continue;

		/* 字边：i → i+k 一个完整音节 */
		for (k = 1; k <= 6 && i + k <= L; ++k) {
			int sid;
			unsigned a, e, cnt = 0;
			unsigned jj;
			if (!(ends[i] & (1u << (i + k)))) continue;
			sid = get_sid(key + i, (unsigned)k);
			if (sid < 0) continue;
			jj = (unsigned)(i + k);
			a = rd16(g_cidx, (unsigned)sid);
			e = ((unsigned)sid + 1 < g_nsyl)
			    ? rd16(g_cidx, (unsigned)sid + 1) : g_nchar;
			for (; a < e && cnt < SC_BUCKET_CAP; ++a, ++cnt) {
				unsigned cp1 = rd16(g_cfreq, a);
				unsigned nb = bmask[i] | (1u << (jj - 1));
				unsigned sig = nb & ~(1u << (jj - 1));
				int ec = rank_cost((int)cnt);
				int sc = cost[i] + ec
					 + SC_PARTIAL * (L - (int)jj)
					 + learn_adj(&lp, &cp1, 1, sig);
				int idx = -1;
				if (i == 0 || cost[i] + ec < cost[jj])
					idx = pool_add(&cp1, 1, (int)jj, sig,
						       SC_SRC_CHAR, i, sc);
				if (cost[i] + ec < cost[jj]) {
					cost[jj] = cost[i] + ec;
					back[jj] = i;
					bptr[jj] = idx;
					bmask[jj] = nb;
				}
			}
		}

		/* 词边 */
		for (k = 2; k <= 7; ++k) {
			unsigned sids[64];
			int nsid = 0, q;
			bits = ends[i];
			while (bits) {
				unsigned bm = bits & (0u - bits);
				int b = 0;
				int sid;
				bits &= bits - 1;
				while ((1u << b) != bm) ++b;
				sid = get_sid(key + i, (unsigned)(b - i));
				if (sid >= 0 && nsid < 64) sids[nsid++] = (unsigned)sid;
			}
			if (flags & SC_F_ABBREV) {
				bits = pfx[i];
				while (bits) {
					unsigned bm = bits & (0u - bits);
					int b = 0;
					unsigned lo, hi, s;
					bits &= bits - 1;
					while ((1u << b) != bm) ++b;
					prefix_range(key + i, (unsigned)(b - i),
						     &lo, &hi);
					for (s = lo; s < hi && nsid < 64; ++s) {
						int dup = 0;
						for (q = 0; q < nsid; ++q)
							if (sids[q] == s) { dup = 1; break; }
						if (!dup) sids[nsid++] = s;
					}
				}
			}
			for (q = 0; q < nsid; ++q) {
				unsigned a, e, idx, cnt = 0;
				a = rd16(g_widx[k], sids[q]);
				e = ((unsigned)sids[q] + 1 < g_nsyl)
				    ? rd16(g_widx[k], sids[q] + 1) : g_wcnt[k];
				for (idx = a; idx < e && cnt < SC_BUCKET_CAP;
				     ++idx, ++cnt) {
					unsigned phys = rd16(g_gidx[k], idx);
					int miss = 0, consumed;
					unsigned wb = 0, nb, sig;
					unsigned cps[SC_MAX_WORD + 1];
					int ci, ec, sc, idxp, jj;

					consumed = word_match(key, L, i, phys, k,
							      &miss, &wb,
							      (flags & SC_F_ABBREV) != 0);
					if (consumed <= 0) continue;
					if (!bound_ok(forced, wb, i, consumed))
						continue;
					jj = i + consumed;
					nb = bmask[i] | (wb << i) | (1u << (jj - 1));
					sig = nb & ~(1u << (jj - 1));
					for (ci = 0; ci < k; ++ci)
						cps[ci] = rd16(g_foff[k],
							       phys * (unsigned)k +
							       (unsigned)ci);
					ec = rank_cost((int)cnt)
					     - SC_WORD_BONUS
					     - SC_LEN_BONUS * (k - 1)
					     + (miss ? SC_SEG_PREFIX + miss : 0);
					sc = cost[i] + ec
					     + SC_PARTIAL * (L - jj)
					     + learn_adj(&lp, cps, k, sig);
					idxp = -1;
					if (i == 0 || cost[i] + ec < cost[jj])
						idxp = pool_add(cps, k, jj, sig,
								SC_SRC_WORD, i, sc);
					if (cost[i] + ec < cost[jj]) {
						cost[jj] = cost[i] + ec;
						back[jj] = i;
						bptr[jj] = idxp;
						bmask[jj] = nb;
					}
				}
			}
		}
	}

	/* ---- 整句候选（back[L] 路径 >= 2 条边） ---- */
	if ((flags & SC_F_SENTENCE) && back[L] >= 0) {
		unsigned cps[SC_HIT_MAXCP + 1];
		int cn = 0, jj = L, edges = 0;
		while (jj > 0 && bptr[jj] >= 0) {
			int p = bptr[jj], t, len = g_pool[p].len;
			if (cn + len > SC_HIT_MAXCP) break;
			for (t = cn - 1; t >= 0; --t) cps[t + len] = cps[t];
			for (t = 0; t < len; ++t) cps[t] = g_pool[p].cp[t];
			cn += len;
			jj = back[jj];
			edges++;
		}
		if (edges >= 2 && cn > 0) {
			pool_add(cps, cn, L, bmask[L] & ~(1u << (L - 1)),
				 SC_SRC_SENT, 0, cost[L] - 1);
		}
	}

	/* ---- 按分数升序：对下标排序（整块结构体赋值会让编译器叫 memcpy，
	 * 模块是 freestanding 的，没有 libc） ---- */
	{
		int ord[SC_POOL];
		for (i = 0; i < g_pool_n; ++i) ord[i] = i;
		for (i = 1; i < g_pool_n; ++i) {
			int t = ord[i];
			j = i - 1;
			while (j >= 0 && g_pool[ord[j]].score > g_pool[t].score) {
				ord[j + 1] = ord[j];
				--j;
			}
			ord[j + 1] = t;
		}
		n = 0;
		for (i = 0; i < g_pool_n && n < max; ++i) {
			int q = ord[i], t;
			if (g_pool[q].start != 0) continue;	/* 中间边：只给整句路径用 */
			for (t = 0; t < g_pool[q].len; ++t) out[n].cp[t] = g_pool[q].cp[t];
			out[n].cp[g_pool[q].len] = 0;
			out[n].len = g_pool[q].len;
			out[n].consumed = g_pool[q].consumed;
			out[n].bound = g_pool[q].bound;
			out[n].src = g_pool[q].src;
			out[n].score = (short)g_pool[q].score;
			n++;
		}
	}
	return n;
}

/* ---- 学习 / 联想 / 用户词库 --------------------------------------- */

static int sc_utf8_put(char *o, unsigned cp)
{
	if (cp < 0x80) { o[0] = (char)cp; return 1; }
	if (cp < 0x800) {
		o[0] = (char)(0xC0 | (cp >> 6));
		o[1] = (char)(0x80 | (cp & 0x3F));
		return 2;
	}
	if (cp < 0x10000) {
		o[0] = (char)(0xE0 | (cp >> 12));
		o[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
		o[2] = (char)(0x80 | (cp & 0x3F));
		return 3;
	}
	o[0] = (char)(0xF0 | (cp >> 18));
	o[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
	o[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
	o[3] = (char)(0x80 | (cp & 0x3F));
	return 4;
}

/* 某码点所在音节的 sid（找不到 -1）。按 cidx 的桶扫，O(nchar) 一次。 */
static int sc_sid_of_cp(unsigned cp)
{
	unsigned s;
	for (s = 0; s < g_nsyl; ++s) {
		unsigned a = rd16(g_cidx, s);
		unsigned e = (s + 1 < g_nsyl) ? rd16(g_cidx, s + 1) : g_nchar;
		for (; a < e; ++a)
			if (rd16(g_cfreq, a) == cp) return (int)s;
	}
	return -1;
}

void sc_commit(sc_ctx *ctx, const char *pinyin, int consumed, unsigned bound,
	       const char *text)
{
	char key[SC_LMAX + 1];
	unsigned forced = 0;
	int L, tl;

	(void)consumed;
	if (!ctx || !text || !text[0]) return;
	L = sc_letterise(pinyin, key, &forced);
	if (L < 0) L = 0;
	tl = sc_strlen(text);
	if (tl > 20) tl = 20;

	/* 1) 学习：同一个 (key, 切分) 记下选中的文本 */
	if (ctx->learn && ctx->nlearn) {
		unsigned h = sc_hash(key, L);
		unsigned i, same = 0, empty = 0, min_i = 0;
		sc_learn *r;

		for (i = 0; i < ctx->nlearn; ++i) {
			sc_learn *q = &ctx->learn[i];
			if (q->h == h && q->keylen == (unsigned char)L &&
			    q->bound == (unsigned char)bound) {
				if (q->textlen == (unsigned char)tl &&
				    sc_strncmp(q->text, text, tl) == 0) {
					if (q->count < 255) q->count++;
					return;
				}
				if (!same) same = i + 1;
			}
			if (!empty && q->h == 0) empty = i + 1;
			if (q->count < ctx->learn[min_i].count) min_i = i;
		}
		i = same ? same - 1 : (empty ? empty - 1 : min_i);
		r = &ctx->learn[i];
		r->h = h;
		r->keylen = (unsigned char)L;
		r->bound = (unsigned char)bound;
		r->textlen = (unsigned char)tl;
		r->count = 1;
		{
			int t;
			for (t = 0; t < tl; ++t) r->text[t] = text[t];
			r->text[tl] = 0;
		}
	}

	/* 2) 联想：上一词 -> 本词 */
	if (ctx->next && ctx->nnext && ctx->prev && ctx->prev[0]) {
		unsigned h = sc_hash(ctx->prev, sc_strlen(ctx->prev));
		unsigned i, same = 0, empty = 0, min_i = 0;
		sc_next *r;

		for (i = 0; i < ctx->nnext; ++i) {
			sc_next *q = &ctx->next[i];
			if (q->h == h) {
				if (q->len == (unsigned char)tl &&
				    sc_strncmp(q->text, text, tl) == 0) {
					if (q->count < 255) q->count++;
					return;
				}
				if (!same) same = i + 1;
			}
			if (!empty && q->h == 0) empty = i + 1;
			if (q->count < ctx->next[min_i].count) min_i = i;
		}
		i = same ? same - 1 : (empty ? empty - 1 : min_i);
		r = &ctx->next[i];
		r->h = h;
		r->len = (unsigned char)tl;
		r->count = 1;
		{
			int t;
			for (t = 0; t < tl; ++t) r->text[t] = text[t];
			r->text[tl] = 0;
		}
	}
}

static int pred_add(char out[][24], int n, int max, const char *s)
{
	int i;
	for (i = 0; i < n; ++i)
		if (sc_strncmp(out[i], s, 24) == 0) return n;
	if (n >= max) return n;
	{
		int t = 0;
		while (s[t] && t < 23) { out[n][t] = s[t]; ++t; }
		out[n][t] = 0;
	}
	return n + 1;
}

int sc_predict(const sc_ctx *ctx, const char *prev, char out[][24], int max)
{
	int n = 0;
	unsigned i;

	if (!ctx || !prev || !prev[0] || !out || max <= 0) return 0;

	/* 1) 学到的二元组 */
	if (ctx->next && ctx->nnext) {
		unsigned h = sc_hash(prev, sc_strlen(prev));
		for (i = 0; i < ctx->nnext && n < max; ++i)
			if (ctx->next[i].h == h && ctx->next[i].text[0])
				n = pred_add(out, n, max, ctx->next[i].text);
	}

	/* 2) 用户词库中以 prev 为前缀的词 */
	if (ctx->user && ctx->nuser) {
		int pl = sc_strlen(prev);
		for (i = 0; i < ctx->nuser && n < max; ++i) {
			const char *t = ctx->user[i].text;
			if (t[0] && sc_strncmp(t, prev, pl) == 0 && t[pl])
				n = pred_add(out, n, max, t);
		}
	}

	/* 3) 同音联想：prev 的最后一个字 -> 它的音节 -> 该音节最高频的词 */
	if (g_syl && n < max) {
		unsigned cps[SC_HIT_MAXCP + 1];
		int cn = sc_decode_utf8(prev, cps, SC_HIT_MAXCP);
		if (cn > 0) {
			int sid = sc_sid_of_cp(cps[cn - 1]);
			if (sid >= 0) {
				unsigned a = rd16(g_widx[2], (unsigned)sid);
				unsigned e = ((unsigned)sid + 1 < g_nsyl)
					     ? rd16(g_widx[2], (unsigned)sid + 1)
					     : g_wcnt[2];
				unsigned cnt = 0;
				for (; a < e && cnt < 8 && n < max; ++a, ++cnt) {
					unsigned phys = rd16(g_gidx[2], a);
					char buf[24];
					int t = 0, q;
					for (q = 0; q < 2; ++q)
						t += sc_utf8_put(buf + t,
							rd16(g_foff[2],
							     phys * 2 + (unsigned)q));
					buf[t] = 0;
					if (sc_strncmp(buf, prev, 24) == 0) continue;
					n = pred_add(out, n, max, buf);
				}
			}
		}
	}
	return n;
}

int sc_user_add(sc_ctx *ctx, const char *key, const char *text)
{
	unsigned i;
	int k = 0, tl;

	if (!ctx || !ctx->user || !ctx->nuser || !key || !text) return -1;
	tl = sc_strlen(text);
	if (tl <= 0 || tl > 23) return -1;

	for (i = 0; i < ctx->nuser; ++i)
		if (ctx->user[i].key[0] == 0) break;
	if (i >= ctx->nuser) return -1;

	for (; *key && k < 31; ++key) {
		unsigned char c = (unsigned char)*key;
		if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
		if ((c >= 'a' && c <= 'z') || c == '\'') ctx->user[i].key[k++] = (char)c;
	}
	ctx->user[i].key[k] = 0;
	if (k == 0) return -1;
	ctx->user[i].bound = 0;
	ctx->user[i].weight = 100;
	{
		int t;
		for (t = 0; t < tl; ++t) ctx->user[i].text[t] = text[t];
		ctx->user[i].text[tl] = 0;
	}
	return (int)i;
}

int sc_user_del(sc_ctx *ctx, const char *text)
{
	unsigned i;
	int tl;

	if (!ctx || !ctx->user || !text) return -1;
	tl = sc_strlen(text);
	for (i = 0; i < ctx->nuser; ++i) {
		if (ctx->user[i].key[0] == 0) continue;
		if (ctx->user[i].text[0] && sc_strncmp(ctx->user[i].text, text, tl) == 0) {
			ctx->user[i].key[0] = 0;
			ctx->user[i].text[0] = 0;
			return (int)i;
		}
	}
	return -1;
}
