/* scgui -- SuperChinese 拼音输入法 GUI（原生应用）
 *
 * 触摸输入逻辑照原版 MicroPython GUI（target/main.py）移植：
 *   虚拟键盘（4 行：字母/功能键，上划出符号）、候选栏、输入框（点击定位、
 *   拖动选择）、候选/符号下拉网格（拖动滚动、松手即点击）、符号面板侧栏
 *   （星号锁定、6 页）。
 *
 * 查询引擎是 superchinese 模块（sc_query），词典是 sc-dict 资源；本应用
 * 不含引擎也不含词典。候选/符号用 unifont 16x16 点阵：字形表是 sc-font
 * 资源（scfont.bin），启动时读进 arena。
 */
#include <nbapp.h>
#include "sc.h"
#include "nbfont.h"

/* 字形通过 nbfont 服务统一获取（SCF1 点阵 / TTF 由它分派），本应用不含字形表。 */
static nb_lib g_nflib;
static void *g_nf;                 /* nbfont face */
static nbfont_fb g_nfb;            /* target framebuffer */
static int (*g_nf_measure)(void *, const char *);
static int (*g_nf_draw)(void *, int, int, const char *, unsigned,
                        const nbfont_fb *, int);

static void *nf_alloc(unsigned n) { return nb_alloc((uint32_t)n); }
static void *nf_open(const char *path, const char *mode) { return nb_open(path, mode); }
static int nf_read(void *f, void *dst, int n) { return (int)nb_read(f, dst, n); }
static int nf_seek(void *f, int off, int whence) { return (int)nb_seek(f, off, whence); }
static void nf_close(void *f) { nb_close(f); }
static int nf_lib_open(const char *name, unsigned req, const char *file, void **out)
{
    nb_lib *l;
    (void)file;
    l = (nb_lib *)nb_alloc((uint32_t)sizeof(nb_lib));
    if (!l) return -1;
    if (nb_lib_open_req(l, name, req) != NB_LIB_OK) { nb_free(l); return -1; }
    *out = l;
    return 0;
}
static void *nf_lib_entry(void *lib, int idx) { return nb_lib_entry((nb_lib *)lib, idx); }
static void nf_lib_close(void *lib) { nb_lib_close((nb_lib *)lib); nb_free(lib); }
static const nbfont_host g_nfhost = {
    1u, nf_alloc, nb_free, nf_open, nf_read, nf_seek, nf_close,
    nf_lib_open, nf_lib_entry, nf_lib_close
};

static void cp_utf8(unsigned cp, char *b)
{
    if (cp < 0x80u) { b[0] = (char)cp; b[1] = 0; }
    else if (cp < 0x800u) {
        b[0] = (char)(0xC0u | (cp >> 6));
        b[1] = (char)(0x80u | (cp & 0x3Fu));
        b[2] = 0;
    } else if (cp < 0x10000u) {
        b[0] = (char)(0xE0u | (cp >> 12));
        b[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        b[2] = (char)(0x80u | (cp & 0x3Fu));
        b[3] = 0;
    } else {
        b[0] = (char)(0xF0u | (cp >> 18));
        b[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        b[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        b[3] = (char)(0x80u | (cp & 0x3Fu));
        b[4] = 0;
    }
}
static int cp_w(unsigned cp)
{
    char b[8];
    cp_utf8(cp, b);
    return g_nf_measure(g_nf, b);
}

#define SCR_W 320
#define SCR_H 240
#define VKB_H 144
#define VKB_Y (SCR_H - VKB_H)          /* 96 */
#define CL_H 25
#define CL_Y (VKB_Y - CL_H)            /* 71 */
#define KEY_W 25
#define WKEY_W 35
#define KEY_H 30
#define SP_W ((SCR_W - 10 * KEY_W) / 11.0)
#define SP_H ((VKB_H - 4 * KEY_H) / 4) /* 6 */
#define DD_ROWS 5
#define DD_COLS 6
#define DD_H (VKB_H + CL_H)            /* 169 */
#define DD_Y (SCR_H - DD_H)            /* 71 */
#define SB_W 60
#define DD_W (SCR_W - SB_W)            /* 260 */
#define CL_CHARS 5
#define CL_PADL 6
#define CL_CANDW ((SCR_W - CL_PADL - 25) / (double)CL_CHARS)
#define CL_MAXC 28
#define MAX_CAND 64
#define MAX_TEXT 256
#define MAX_PY 64

#define C_WHITE 0xFFFFFFu
#define C_BLACK 0x000000u
#define C_LGREY 0xE3E3E3u
#define C_MGREY 0xB3B3B3u
#define C_DGREY 0x5B5B5Bu
#define C_BLUE  0x1060FFu
#define C_SELBG 0xC8E0FFu

static const char *S_LETS_ZH   = "QWERTYUIOPASDFGHJKLZXCVBNM，。";
static const char *S_LETS_EN   = "qwertyuiopasdfghjklzxcvbnm,.";
static const char *S_LETS_EN_U = "QWERTYUIOPASDFGHJKLZXCVBNM,.";
static const char *S_PUNCS_ZH  = "1234567890~！@#%“”*？（）-_：；/";
static const char *S_PUNCS_EN  = "1234567890~!@#%'&*?()-_:; /";

static const char *SYMBS[6] = {
    "，。？！、：；—…·¥（）‘’“”『』〔〕【】〖〗《》「」〈〉",
    ".@~-,:*?!_#/=+&^; %$()\\<>|[]\"{}-'",
    "=+-*/×÷^<>≤≥≡≠≈±√π∵∴∷∫∮∂∑∏∝∞∂∇∆∈∉⊂⊃⊆⊇∩∪∅",
    "ΑΒΓΔΕΖΗΘΙΚΛΜΝΞΟΠΡΣΤΥΦΧΨΩαβγδεζηθικλμνξοπρςτυφχψω",
    "ÀÁÂÃÄÅÆÇÈÉÊËÌÍÎÏÐÑÒÓÔÕÖØÙÚÛÜÝÞßàáâãäåæçèéêëìíîïðñòóôõöøùúûüýþÿ",
    "─│┌┐└┘├┤┬┴┼═║╔╗╚╝╠╣╦╩╬╱╲╳╭╮╯╰",
};
static const char *SYMB_PAGES[6] = { "中文", "英文", "数学", "希腊", "拉丁", "制表" };

/* ---- engine ------------------------------------------------------------- */
static int (*sc_open_fn)(const void *, unsigned);
static int (*sc_query_fn)(const char *, sc_cand *, int);
static sc_cand g_cand[MAX_CAND];
static int g_ncand;

/* ---- state -------------------------------------------------------------- */
static nb_color *fb;
static uint32_t g_text[MAX_TEXT];
static int g_tn;
static uint32_t g_py[MAX_PY];
static int g_pn;
static int g_cur, g_sel;
static int g_mode = 1;          /* 1 Chinese, 2 English */
static int g_caps;              /* 0 off, 1 on, 2 lock */
static int g_drop;              /* 0 off, 1 symb, 2 pinyin */
static int g_lock;
static int g_page = 1;
static int g_grid;

/* ---- font --------------------------------------------------------------- */
static void putp(int x, int y, nb_color c)
{
    if ((unsigned)x < SCR_W && (unsigned)y < SCR_H) fb[y * SCR_W + x] = c;
}

static void draw_cp(int x, int y, unsigned cp, nb_color c)
{
    char b[8];
    cp_utf8(cp, b);
    g_nf_draw(g_nf, x, y + 12, b, c, &g_nfb, 2);
}

static void draw_cp_small(int x, int y, unsigned cp, nb_color c)
{
    char b[8];
    cp_utf8(cp, b);
    g_nf_draw(g_nf, x, y + 6, b, c, &g_nfb, 1);
}

static unsigned utf8_at(const char *s, int idx)
{
    const unsigned char *p = (const unsigned char *)s;
    int n = 0;
    while (*p) {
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
        if (n == idx) return c;
        ++n;
    }
    return 0;
}

static int utf8_len(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    int n = 0;
    while (*p) {
        if (*p >= 0xF0) p += 4;
        else if (*p >= 0xE0) p += 3;
        else if (*p >= 0xC0) p += 2;
        else p += 1;
        ++n;
    }
    return n;
}

static void draw_utf8(int x, int y, const char *s, nb_color c)
{
    int n = utf8_len(s), i;
    for (i = 0; i < n; ++i) {
        unsigned cp = utf8_at(s, i), w;
        w = (unsigned)cp_w(cp);
        draw_cp(x, y, cp, c);
        x += (int)w;
    }
}

static int utf8_width(const char *s)
{
    int n = utf8_len(s), i, wsum = 0;
    for (i = 0; i < n; ++i) {
        unsigned w, cp = utf8_at(s, i);
        w = (unsigned)cp_w(cp);
        wsum += (int)w;
    }
    return wsum;
}

static void draw_cps(int x, int y, const unsigned *s, int n, nb_color c)
{
    int i;
    for (i = 0; i < n; ++i) {
        unsigned w;
        w = (unsigned)cp_w(s[i]);
        draw_cp(x, y, s[i], c);
        x += (int)w;
    }
}

static int cps_width(const unsigned *s, int n)
{
    int i, wsum = 0;
    for (i = 0; i < n; ++i) {
        unsigned w;
        w = (unsigned)cp_w(s[i]);
        wsum += (int)w;
    }
    return wsum;
}

/* ---- text model (UTF-32 arrays, like the original Python strings) ------- */
static void del_range(int lo, int hi)
{
    int t = g_tn, th, pl, ph, i;
    if (hi <= lo) return;
    th = hi < t ? hi : t;
    if (th > lo) {
        for (i = lo; i < g_tn - (th - lo); ++i) g_text[i] = g_text[i + (th - lo)];
        g_tn -= th - lo;
    }
    pl = lo - t > 0 ? lo - t : 0;
    ph = hi - t > 0 ? hi - t : 0;
    if (ph > pl) {
        for (i = pl; i < g_pn - (ph - pl); ++i) g_py[i] = g_py[i + (ph - pl)];
        g_pn -= ph - pl;
    }
}

static void add_text_cp(unsigned cp)
{
    int p;
    if (!cp) return;
    if (g_sel >= 0 && g_sel != g_cur) {
        int lo = g_sel < g_cur ? g_sel : g_cur, hi = g_sel < g_cur ? g_cur : g_sel;
        del_range(lo, hi);
        g_cur = lo;
        g_sel = -1;
    }
    p = g_cur < 0 ? 0 : (g_cur > g_tn ? g_tn : g_cur);
    if (g_tn < MAX_TEXT) {
        int i;
        for (i = g_tn; i > p; --i) g_text[i] = g_text[i - 1];
        g_text[p] = cp;
        ++g_tn;
    }
    ++g_cur;
    g_sel = -1;
    if (g_mode == 2 && g_caps == 1) { g_caps = 0; }
}

static void add_pinyin_cp(unsigned cp)
{
    int p;
    if (g_mode == 2) { add_text_cp(cp); return; }
    if (g_sel >= 0 && g_sel != g_cur) {
        int lo = g_sel < g_cur ? g_sel : g_cur, hi = g_sel < g_cur ? g_cur : g_sel;
        del_range(lo, hi);
        g_cur = lo;
        g_sel = -1;
    }
    if (g_cur < g_tn) g_cur = g_tn;
    p = g_cur - g_tn;
    if (p < 0) p = 0;
    if (p > g_pn) p = g_pn;
    if (cp >= 'A' && cp <= 'Z') cp = cp - 'A' + 'a';
    if (g_pn < MAX_PY) {
        int i;
        for (i = g_pn; i > p; --i) g_py[i] = g_py[i - 1];
        g_py[p] = cp;
        ++g_pn;
    }
    g_cur = g_tn + p + 1;
    g_sel = -1;
}

static void del_text_cp(void)
{
    if (g_sel >= 0 && g_sel != g_cur) {
        int lo = g_sel < g_cur ? g_sel : g_cur, hi = g_sel < g_cur ? g_cur : g_sel;
        del_range(lo, hi);
        g_cur = lo;
        g_sel = -1;
        return;
    }
    if (g_cur > 0) {
        del_range(g_cur - 1, g_cur);
        --g_cur;
        g_sel = -1;
    }
}

static void update_pinyin(void);

static void select_candidate(int idx)
{
    sc_cand *c;
    int clen, ins, i;
    if (idx < 0 || idx >= g_ncand) return;
    c = &g_cand[idx];
    clen = c->consumed;
    if (g_sel >= 0 && g_sel != g_cur) {
        int lo = g_sel < g_cur ? g_sel : g_cur, hi = g_sel < g_cur ? g_cur : g_sel;
        del_range(lo, hi);
        g_cur = lo;
        g_sel = -1;
    }
    ins = g_cur < 0 ? 0 : (g_cur > g_tn ? g_tn : g_cur);
    for (i = 0; i < c->len; ++i) add_text_cp(c->cp[i]);
    if (clen < g_pn) {
        int k;
        for (k = 0; k < g_pn - clen; ++k) g_py[k] = g_py[k + clen];
        g_pn -= clen;
    } else {
        g_pn = 0;
    }
    g_sel = -1;
    g_cur = ins + c->len;
    update_pinyin();
}

static int input_index_at(int x)
{
    int n = g_tn + g_pn, i, start, acc = 4;
    start = n > CL_MAXC ? n - CL_MAXC + 1 : 1;
    for (i = start; i <= n; ++i) {
        uint32_t cp = (i <= g_tn) ? g_text[i - 1] : g_py[i - 1 - g_tn];
        unsigned w;
        w = (unsigned)cp_w(cp);
        if (x < acc + (int)w / 2) return i - 1;
        acc += (int)w;
    }
    return n;
}

/* ---- drawing ------------------------------------------------------------ */
static void draw_input(void)
{
    int n = g_tn + g_pn, i, x = 4, start;
    int lo = -1, hi = -1;
    nb_fill(0, 0, SCR_W, 40, C_WHITE);
    nb_frame(0, 0, SCR_W, 40, C_MGREY);
    if (g_sel >= 0) {
        lo = g_sel < g_cur ? g_sel : g_cur;
        hi = g_sel < g_cur ? g_cur : g_sel;
    }
    start = n > CL_MAXC ? n - CL_MAXC + 1 : 1;
    for (i = start; i <= n; ++i) {
        uint32_t cp = (i <= g_tn) ? g_text[i - 1] : g_py[i - 1 - g_tn];
        unsigned w;
        w = (unsigned)cp_w(cp);
        if (lo <= i - 1 && i - 1 < hi) nb_fill(x, 8, (int)w, 23, C_SELBG);
        draw_cp(x, 10, cp, i <= g_tn ? C_BLACK : C_BLUE);
        if (i - 1 == g_cur) nb_line(x, 7, x, 31, C_BLUE);
        x += (int)w;
    }
    if (g_cur >= n) nb_line(x, 7, x, 31, C_BLUE);
}

static void draw_column(void)
{
    int i;
    nb_fill(0, CL_Y, SCR_W, CL_H, C_WHITE);
    if (g_pn > 0) {
        for (i = 0; i < g_ncand && i < CL_CHARS; ++i) {
            int k = g_cand[i].len > 3 ? 3 : g_cand[i].len;
            int w = cps_width(g_cand[i].cp, k);
            draw_cps((int)(CL_PADL + i * CL_CANDW), CL_Y + 5, g_cand[i].cp, k, C_BLACK);
            (void)w;
        }
        draw_cp(SCR_W - 22, CL_Y + 4, 0x226B, C_BLACK);      /* ≫ */
    } else {
        draw_cp(SCR_W - 22, CL_Y + 4, 0x2297, C_BLACK);      /* ⊗ */
    }
}

static void key_face(int x, int y, int w, int h, nb_color fill)
{
    nb_fill(x, y, w, h, fill);
    nb_fill(x, y + h - 1, w, 1, C_DGREY);
}

static void draw_func(int x, int y, int w, const char *s, nb_color c)
{
    int tw = utf8_width(s);
    draw_utf8(x + (w - tw) / 2, y + (KEY_H - 16) / 2, s, c);
}

static const char *cur_lets(void)
{
    if (g_mode == 1) return S_LETS_ZH;
    return g_caps ? S_LETS_EN_U : S_LETS_EN;
}

static const char *cur_puncs(void)
{
    return g_mode == 1 ? S_PUNCS_ZH : S_PUNCS_EN;
}

static void draw_vkb(void)
{
    const char *lets = cur_lets(), *puncs = cur_puncs();
    double y, x;
    int i, row;
    nb_fill(0, VKB_Y, SCR_W, VKB_H, C_LGREY);

    /* rows 0..2 letter keys */
    for (row = 0; row < 3; ++row) {
        int n = row == 0 ? 10 : (row == 1 ? 9 : 7);
        double y0 = VKB_Y + (row + 1) * SP_H + row * KEY_H;
        for (i = 0; i < n; ++i) {
            double x0 = row == 0 ? SP_W + i * (KEY_W + SP_W)
                      : row == 1 ? SP_W * 1.5 + KEY_W * 0.5 + i * (KEY_W + SP_W)
                                 : SP_W * 2.5 + KEY_W * 1.5 + i * (KEY_W + SP_W);
            int idx = row == 0 ? i : (row == 1 ? 10 + i : 19 + i);
            unsigned cp = utf8_at(lets, idx);
            unsigned pc = utf8_at(puncs, idx);
            unsigned w;
            w = (unsigned)cp_w(cp);
            key_face((int)x0, (int)y0, KEY_W, KEY_H, C_WHITE);
            draw_cp_small((int)x0 + 2, (int)y0 + 2, pc, C_DGREY);
            draw_cp((int)(x0 + (KEY_W - w) / 2), (int)y0 + 12, cp, C_BLACK);
        }
    }
    y = VKB_Y + 3 * SP_H + 2 * KEY_H;
    /* row 2 shift + del */
    key_face((int)SP_W, (int)y, WKEY_W, KEY_H, C_MGREY);
    if (g_mode == 1) draw_func((int)SP_W, (int)y, WKEY_W, "分词", C_BLACK);
    else draw_func((int)SP_W, (int)y, WKEY_W, g_caps ? "Lock" : "Caps", C_BLACK);
    key_face((int)(SCR_W - SP_W - WKEY_W), (int)y, WKEY_W, KEY_H, C_MGREY);
    draw_func((int)(SCR_W - SP_W - WKEY_W), (int)y, WKEY_W,
              g_mode == 1 ? "删除" : "Del", C_BLACK);

    /* row 3 */
    y = VKB_Y + 4 * SP_H + 3 * KEY_H;
    key_face((int)SP_W, (int)y, WKEY_W, KEY_H, C_MGREY);
    draw_func((int)SP_W, (int)y, WKEY_W, g_mode == 1 ? "符" : "Symb", C_BLACK);
    key_face((int)(SP_W * 2 + WKEY_W), (int)y, WKEY_W, KEY_H, C_MGREY);
    draw_func((int)(SP_W * 2 + WKEY_W), (int)y, WKEY_W,
              g_mode == 1 ? "Eng" : "中", C_BLACK);
    /* comma */
    {
        int cx = (int)(SP_W * 3 + WKEY_W * 2);
        unsigned cp = utf8_at(lets, 26), w;
        w = (unsigned)cp_w(cp);
        key_face(cx, (int)y, KEY_W, KEY_H, C_WHITE);
        draw_cp((int)(cx + (KEY_W - w) / 2), (int)y + 7, cp, C_BLACK);
    }
    /* space */
    {
        int sx = (int)(SP_W * 4 + WKEY_W * 2 + KEY_W);
        int ex = (int)(SCR_W - SP_W * 4 - KEY_W - WKEY_W * 2);
        key_face(sx, (int)y, ex - sx, KEY_H, C_WHITE);
        if (g_mode == 1) draw_func(sx, (int)y, ex - sx, "空格", C_BLACK);
    }
    /* period */
    {
        int px = (int)(SCR_W - SP_W * 3 - WKEY_W * 2 - KEY_W);
        unsigned cp = utf8_at(lets, 27), w;
        w = (unsigned)cp_w(cp);
        key_face(px, (int)y, KEY_W, KEY_H, C_WHITE);
        draw_cp((int)(px + (KEY_W - w) / 2), (int)y + 7, cp, C_BLACK);
    }
    /* enter */
    {
        int enx = (int)(SCR_W - SP_W * 2 - WKEY_W * 2);
        key_face(enx, (int)y, WKEY_W * 2 + (int)SP_W, KEY_H, C_MGREY);
        draw_func(enx, (int)y, WKEY_W * 2 + (int)SP_W, g_mode == 1 ? "换行" : "Enter", C_BLACK);
    }
}

static double dd_rowh(void) { return (double)DD_H / DD_ROWS; }

static int grid_rows(void)
{
    if (g_drop == 2) return (g_ncand + DD_COLS - 1) / DD_COLS;
    return (utf8_len(SYMBS[g_page - 1]) + DD_COLS - 1) / DD_COLS;
}

static double grid_maxpos(void)
{
    int r = grid_rows() - DD_ROWS;
    return r > 0 ? r * dd_rowh() : 0;
}

static void draw_dropdown(void)
{
    int i, j, k;
    double rh = dd_rowh(), cw = (double)DD_W / DD_COLS;
    int row0 = (int)(g_grid / rh);
    double yoff = g_grid - row0 * rh;
    int n;

    nb_fill(0, DD_Y, SCR_W, DD_H, C_WHITE);
    /* sidebar */
    nb_fill(0, DD_Y, SB_W, DD_H, C_LGREY);
    draw_cp(20, DD_Y, 0x226A, C_BLACK);                 /* ≪ */
    if (g_drop == 1) {
        draw_cp(20, DD_Y + 17, g_lock ? 0x2605 : 0x2606, C_BLACK);
        for (i = 0; i < 6; ++i) {
            char buf[24];
            int p = 0, q;
            buf[p++] = (char)('1' + i);
            buf[p++] = '.';
            for (q = 0; SYMB_PAGES[i][q]; ++q) buf[p++] = SYMB_PAGES[i][q];
            buf[p] = 0;
            draw_utf8(2, DD_Y + 18 + 22 * (i + 1),
                      buf, i + 1 == g_page ? C_BLACK : C_DGREY);
        }
    }
    /* grid lines */
    for (i = 0; i <= DD_ROWS; ++i)
        nb_line(SB_W, (int)(DD_Y + i * rh), SCR_W - 1, (int)(DD_Y + i * rh), C_MGREY);
    for (i = 0; i <= DD_COLS; ++i)
        nb_line(SB_W + (int)(i * cw), DD_Y, SB_W + (int)(i * cw), SCR_H - 1, C_MGREY);

    n = g_drop == 1 ? utf8_len(SYMBS[g_page - 1]) : g_ncand;
    for (j = 0; j <= DD_ROWS; ++j) {
        for (i = 0; i < DD_COLS; ++i) {
            int idx = (row0 + j) * DD_COLS + i;
            int cx = SB_W + (int)(i * cw);
            int cy = (int)(DD_Y + j * rh - yoff);
            if (idx >= n) continue;
            /* 滚到半个格里时不画：nbfont 没有裁剪矩形，画出去就"字符超出网格" */
            if (cy < DD_Y || cy + 16 > SCR_H) continue;
            if (g_drop == 1) {
                unsigned cp = utf8_at(SYMBS[g_page - 1], idx), w;
                w = (unsigned)cp_w(cp);
                draw_cp(cx + (int)((cw - w) / 2), cy + (int)((rh - 16) / 2), cp, C_BLACK);
            } else {
                sc_cand *c = &g_cand[idx];
                int kk = c->len > 4 ? 4 : c->len;
                int w = cps_width(c->cp, kk);
                draw_cps(cx + (int)((cw - w) / 2), cy + (int)((rh - 16) / 2), c->cp, kk, C_BLACK);
            }
        }
    }
}

static void redraw(void)
{
    nb_fill(0, 0, SCR_W, SCR_H, C_WHITE);
    draw_input();
    if (g_drop) draw_dropdown();
    else { draw_column(); draw_vkb(); }
    nb_present();
}

/* ---- actions ------------------------------------------------------------ */
static void update_pinyin(void)
{
    if (g_mode == 1 && g_pn > 0) {
        char py[MAX_PY + 1];
        int i;
        for (i = 0; i < g_pn; ++i) py[i] = (char)g_py[i];
        py[g_pn] = 0;
        g_ncand = sc_query_fn ? sc_query_fn(py, g_cand, MAX_CAND) : 0;
    } else {
        g_ncand = 0;
    }
    if (g_drop == 2) g_grid = 0;
}

static void update_text(void)
{
    /* nothing extra: the input box is redrawn on every redraw() */
}

static void mode_changed(void)
{
    /* labels are derived from g_mode in draw_vkb() */
}

static void open_dropdown(int state)
{
    g_drop = state;
    g_grid = 0;
    redraw();
}

static void close_dropdown(void)
{
    g_drop = 0;
    redraw();
}

static void handle_vkb(int x, int y, int drag)
{
    double yy = y - VKB_Y;
    int row = (int)(yy / (KEY_H + SP_H));
    const char *lets = cur_lets(), *puncs = cur_puncs();
    int col;

    if (row == 0) {
        col = (int)((x - SP_W) / (KEY_W + SP_W));
        if (col >= 0 && col <= 9) {
            if (drag) add_text_cp(utf8_at(puncs, col));
            else add_pinyin_cp(utf8_at(lets, col));
            update_pinyin();
        }
    } else if (row == 1) {
        col = (int)((x - SP_W - KEY_W / 2.0) / (KEY_W + SP_W));
        if (col >= 0 && col <= 8) {
            if (drag) add_text_cp(utf8_at(puncs, 10 + col));
            else add_pinyin_cp(utf8_at(lets, 10 + col));
            update_pinyin();
        }
    } else if (row == 2) {
        col = (int)((x - SP_W * 2.5 - KEY_W * 1.5) / (KEY_W + SP_W));
        if (col > 7) col = 7;
        if (col < -1) col = -1;
        if (col >= 0 && col <= 6) {
            if (drag) add_text_cp(utf8_at(puncs, 19 + col));
            else add_pinyin_cp(utf8_at(lets, 19 + col));
            update_pinyin();
        } else if (col == -1) {
            if (g_mode == 1) { add_pinyin_cp('\''); update_pinyin(); }
            else { g_caps = g_caps == 0 ? 1 : (g_caps == 1 ? 2 : 0); mode_changed(); }
        } else {
            del_text_cp();
            update_pinyin();
        }
    } else {
        if (x <= SP_W + WKEY_W) {
            open_dropdown(1);
        } else if (x <= SP_W * 2 + WKEY_W * 2) {
            g_mode = g_mode == 1 ? 2 : 1;
            mode_changed();
        } else if (x <= SP_W * 3 + WKEY_W * 2 + KEY_W) {
            add_text_cp(utf8_at(lets, 26));
        } else if (x <= SCR_W - SP_W * 4 - WKEY_W * 2 - KEY_W) {
            if (g_mode == 1 && g_ncand > 0) select_candidate(0);
            else add_text_cp(' ');
        } else if (x <= SCR_W - SP_W * 3 - WKEY_W * 2) {
            add_text_cp(utf8_at(lets, 27));
        } else {
            add_text_cp('\n');
        }
    }
    redraw();
}

static void handle_column(int x, int y)
{
    (void)y;
    if (x > SCR_W - 25) {
        if (g_pn > 0) open_dropdown(2);
        else nb_quit();
    } else if (g_pn > 0 && x > CL_PADL) {
        int i = (int)((x - CL_PADL) / CL_CANDW);
        if (i >= 0 && i < g_ncand) { select_candidate(i); redraw(); }
    }
}

static void handle_dropdown_tap(int x, int y)
{
    int yy = y - DD_Y;
    if (x < SB_W) {
        if (yy < 15) { close_dropdown(); return; }
        if (g_drop == 2) return;
        if (yy < 40) { g_lock = !g_lock; redraw(); return; }
        {
            int page = (yy - 40) / 22 + 1;
            if (page < 1) page = 1;
            if (page > 6) page = 6;
            if (page != g_page) { g_page = page; g_grid = 0; redraw(); }
        }
        return;
    }
    {
        double rh = dd_rowh(), cw = (double)DD_W / DD_COLS;
        int col = (int)((x - SB_W) / cw);
        int row = (int)((y - DD_Y + g_grid) / rh);
        int idx;
        if (col < 0 || col >= DD_COLS || row < 0) return;
        idx = row * DD_COLS + col;
        if (g_drop == 2) {
            if (idx < g_ncand) { select_candidate(idx); redraw(); }
        } else {
            int n = utf8_len(SYMBS[g_page - 1]);
            if (idx < n) {
                add_text_cp(utf8_at(SYMBS[g_page - 1], idx));
                if (!g_lock) { g_drop = 0; }
                redraw();
            }
        }
    }
}

/* ---- main loop ---------------------------------------------------------- */
static int touch_region(int x, int y)
{
    if (y < 40) return 3;                       /* input box */
    if (y < CL_Y) return 5;                     /* gap */
    if (g_drop) return 4;                       /* dropdown */
    if (y < VKB_Y) return 2;                    /* candidate bar */
    return 1;                                   /* keyboard */
}

void nb_main(void)
{
    nb_lib lib;
    int (*open_fn)(const void *, unsigned) = 0;
    void *df;
    unsigned char *dict;
    int dsize, rc;
    int t_down = 0, t_x0 = 0, t_y0 = 0, t_moved = 0, t_region = 0;
    int pos0 = 0;
    double rh;

    nb_cls(NB_WHITE);
    fb = nb_fb();
    if (!fb) { nb_text(8, 8, "no framebuffer", NB_BLACK); nb_delay(3000); return; }
    nb_text(8, 8, "loading ...", NB_GREY);
    nb_present();
#define FAIL(msg) do { nb_printf_at(8, 8, NB_RED, "%s", msg); nb_present(); nb_delay(5000); return; } while (0)

    rc = nb_lib_open_req(&lib, "superchinese.nbl", NBL_VER(1, 0));
    if (rc != NB_LIB_OK) {
        nb_printf_at(8, 8, NB_RED, "superchinese.nbl: %d", rc);
        nb_present();
        nb_delay(5000);
        return;
    }
    open_fn = nb_lib_entry(&lib, 1);
    sc_query_fn = nb_lib_entry(&lib, 3);
    if (!open_fn || !sc_query_fn) { FAIL("entry table incomplete"); }

    {
        char fpath[160];
        int ferr = 0;
        int (*nf_bind)(const nbfont_host *);
        void *(*nf_open)(const char *, unsigned, unsigned, int, int *);
        if (nb_lib_open_req(&g_nflib, "nbfont.nbl", NBL_VER(1, 0)) != NB_LIB_OK)
            FAIL("nbfont.nbl not found");
        nf_bind = nb_lib_entry(&g_nflib, 1);
        nf_open = nb_lib_entry(&g_nflib, 2);
        g_nf_measure = nb_lib_entry(&g_nflib, 5);
        g_nf_draw = nb_lib_entry(&g_nflib, 6);
        if (!nf_bind || !nf_open || !g_nf_measure || !g_nf_draw ||
            nf_bind(&g_nfhost) != 0)
            FAIL("nbfont bind failed");
        if (!nb_res_path("sc-font", NBL_VER(1, 0), "scfont.bin", fpath,
                         (unsigned)sizeof fpath))
            FAIL("sc-font not found");
        {
            /* 字形表长度由 nb_size 给：nbfont 不再猜（猜 1 MB 在真机上会失败） */
            void *tf = nb_open(fpath, "rb");
            unsigned flen = 0;
            if (tf) { flen = (unsigned)nb_size(tf); nb_close(tf); }
            g_nf = nf_open(fpath, 0, flen, 16, &ferr);
        }
        if (!g_nf) {
            nb_printf_at(8, 8, NB_RED, "font open: %d", ferr);
            nb_present();
            nb_delay(5000);
            return;
        }
        g_nfb.px = (unsigned *)fb;
        g_nfb.w = SCR_W;
        g_nfb.h = SCR_H;
        g_nfb.stride = SCR_W;
    }
    df = nb_res_open("sc-dict", NBL_VER(1, 0), "dict.bin", "rb");
    if (!df) { FAIL("sc-dict not found"); }
    dsize = nb_size(df);
    dict = (unsigned char *)nb_alloc((uint32_t)dsize);
    if (!dict) { nb_close(df); FAIL("no memory for dict"); }
    if (nb_read(df, dict, dsize) != dsize) { nb_close(df); FAIL("dict read failed"); }
    nb_close(df);
    rc = open_fn(dict, (unsigned)dsize);
    if (rc != 0) { nb_printf_at(8, 8, NB_RED, "dict open: %d", rc); nb_present(); nb_delay(5000); return; }

    redraw();
    /* 输入钩子装不上就等于"屏幕对触摸/按键无响应"——把它变成一个看得见的
     * 事实（模拟器的槽被补丁过，这条在模拟器里必然出现，不影响画面）。 */
    if (!nb_input_ok()) {
        nb_printf_at(8, 60, NB_RED, "input hook install failed");
        nb_present();
    }
    rh = dd_rowh();
    (void)rh;

    for (;;) {
        int n = nb_touch_count(), i;
        for (i = 0; i < n; ++i) {
            int x, y, kind;
            if (!nb_touch_at(i, &x, &y, &kind)) continue;
            if (kind == NB_TOUCH_DOWN) {
                t_down = 1;
                t_x0 = x; t_y0 = y;
                t_moved = 0;
                t_region = touch_region(x, y);
                if (t_region == 3) {
                    g_cur = input_index_at(x);
                    g_sel = -1;
                    redraw();
                } else if (t_region == 4) {
                    pos0 = g_grid;
                }
            } else if (kind == NB_TOUCH_MOVE) {
                if (!t_down) continue;
                if (x - t_x0 > 30 || t_x0 - x > 30 || y - t_y0 > 30 || t_y0 - y > 30)
                    t_moved = 1;
                if (t_region == 3 && t_moved) {
                    int idx = input_index_at(x);
                    if (idx != g_sel) { g_sel = idx; redraw(); }
                } else if (t_region == 4 && t_moved) {
                    /* 手指向上（y 变小）→ 看后面的行 → g_grid 变大。之前写成
                     * pos0 + (y - t_y0) 是反的：往上拖被钳在 0 不动，往下拖
                     * 反而"倒着滚"。 */
                    int v = pos0 - (y - t_y0);
                    double mx = grid_maxpos();
                    if (v < 0) v = 0;
                    if (v > mx) v = (int)mx;
                    g_grid = v;
                    redraw();
                }
            } else if (kind == NB_TOUCH_UP) {
                if (!t_down) continue;
                t_down = 0;
                if (x - t_x0 > 30 || t_x0 - x > 30 || y - t_y0 > 30 || t_y0 - y > 30)
                    t_moved = 1;
                if (t_region == 1) {
                    if (!g_drop) handle_vkb(t_x0, t_y0, t_moved);
                } else if (t_region == 2) {
                    if (!t_moved) handle_column(t_x0, t_y0);
                } else if (t_region == 3) {
                    if (!t_moved) { g_sel = -1; redraw(); }
                } else if (t_region == 4) {
                    if (!t_moved) handle_dropdown_tap(t_x0, t_y0);
                } else if (t_region == 5) {
                    if (g_drop) close_dropdown();
                }
            }
        }
        if (nb_should_quit()) break;
        {
            int k = nb_key();
            if (k != NB_KEY_NONE) {
                /* 网格打开时，Esc/ON 先关网格（"返回"），不退出应用 ——
                 * 之前在这里直接 break，从网格状态走退出路径会重启。 */
                if (g_drop) close_dropdown();
                else if (NB_KEY_IS_EXIT(k)) break;
            }
        }
        nb_delay(10);
    }
    nb_lib_close(&g_nflib);
    nb_lib_close(&lib);
}
