/* scdemo -- superchinese 1.0 API 的示例入口（头文件调用）。
 *
 * 1. 只包含精确 minor 的版本化头文件 <superchinese/1.0/superchinese.h>：
 *    模块文件名、API 版本、入口下标都封在头里，应用源码不再出现；
 * 2. 生命周期显式：nb_open_lib(SC_LIB) -> sc_*() 具名调用 -> sc_close() +
 *    nb_close_lib()。忘了 nb_close_lib() 也不会泄漏（nb_main 返回时 SDK
 *    按打开逆序兜底），close 之后再调 wrapper 会被 nb_lib_entry_checked()
 *    拒绝（返回 SC_E_CLOSED / 0 / 无操作），不会跳进已归还的内存；
 * 3. load dict.bin from the sc-dict resource package into the arena;
 * 4. run a few pinyin queries and write the candidates (UTF-8) + consumed
 *    lengths to result.txt, plus a 1000-query timing loop (markers m0/m1).
 */
#include <nbapp.h>
#include <nbapp_diag.h>
#include <superchinese/1.0/superchinese.h>

#define LOOPS 1000

static void w(void *f, const char *s)
{
    int n = 0;
    while (s[n]) ++n;
    nb_write(f, s, n);
}

static void wn(void *f, unsigned v)
{
    char b[16];
    int i = 0;
    if (!v) b[i++] = '0';
    while (v) { b[i++] = (char)('0' + v % 10); v /= 10; }
    while (i) nb_write(f, &b[--i], 1);
}

static void wcp(void *f, unsigned c)
{
    char b[4];
    int n = 0;
    if (c < 0x80) { b[0] = (char)c; n = 1; }
    else if (c < 0x800) {
        b[0] = (char)(0xC0 | (c >> 6));
        b[1] = (char)(0x80 | (c & 0x3F));
        n = 2;
    } else {
        b[0] = (char)(0xE0 | (c >> 12));
        b[1] = (char)(0x80 | ((c >> 6) & 0x3F));
        b[2] = (char)(0x80 | (c & 0x3F));
        n = 3;
    }
    nb_write(f, b, n);
}

static void mark(const char *name)
{
    char path[64];
    int i = 0, j = 0;
    const char *pre = "C:\\DATA\\scdemo\\";
    while (pre[i]) { path[j++] = pre[i++]; }
    i = 0;
    while (name[i]) { path[j++] = name[i++]; }
    path[j] = 0;
    {
        void *f = nb_open(path, "w");
        if (f) { nb_write(f, "s", 1); nb_close(f); }
    }
}

static const char *const QUERIES[] = {
    "nihao", "zhongguo", "xian", "zho", "hangong", "xi an", "heniunai", "a bing"
};

void nb_main(void)
{
    nb_lib_ctx *lib;
    void *df;
    unsigned char *dict;
    int dsize, rc, i, k, j;
    void *rf;

    nb_cls(NB_WHITE);
    nb_text(6, 6, "scdemo", NB_BLACK);

    lib = nb_open_lib(SC_LIB);
    nb_printf_at(6, 26, NB_BLACK, "module: %d", lib != 0);
    if (!lib) {
        nb_printf_at(6, 44, NB_RED, "why: %d", nb_lib_last_error());
        nb_delay(4000);
        return;
    }

    df = nb_res_open("sc-dict", NBL_VER(1, 0), "dict.bin", "rb");
    nb_printf_at(6, 44, NB_BLACK, "dict: %d", df != 0);
    if (!df) { nb_close_lib(lib); nb_delay(4000); return; }
    dsize = nb_size(df);
    dict = (unsigned char *)nb_alloc((uint32_t)dsize);
    if (!dict) { nb_close(df); nb_close_lib(lib); nb_delay(4000); return; }
    if (nb_read(df, dict, dsize) != dsize) {
        nb_close(df); nb_close_lib(lib); nb_delay(4000); return;
    }
    nb_close(df);

    rc = sc_open(lib, dict, (unsigned)dsize);
    nb_printf_at(6, 62, NB_BLACK, "open: %d", rc);
    if (rc != 0) {
        nb_printf_at(6, 80, NB_RED, "err: %.40s", sc_error(lib));
        nb_close_lib(lib);
        nb_delay(4000);
        return;
    }

    rf = nb_open("C:\\DATA\\scdemo\\result.txt", "w");
    if (rf) {
        w(rf, "module_rc="); wn(rf, 0); w(rf, "\n");
        w(rf, "dict_size="); wn(rf, (unsigned)dsize); w(rf, "\n");
        w(rf, "open_rc="); wn(rf, 0); w(rf, "\n");
        for (i = 0; i < (int)(sizeof QUERIES / sizeof QUERIES[0]); ++i) {
            sc_cand out[8];
            int n = sc_query(lib, QUERIES[i], out, 8);
            w(rf, "q "); w(rf, QUERIES[i]); w(rf, ":");
            for (k = 0; k < n; ++k) {
                w(rf, " ");
                for (j = 0; out[k].cp[j]; ++j) wcp(rf, out[k].cp[j]);
                w(rf, "/"); wn(rf, out[k].consumed);
            }
            w(rf, "\n");
        }
    }

    /* timing: N queries of the same input, markers written around the loop */
    mark("m0");
    {
        sc_cand out[8];
        int n = 0;
        for (i = 0; i < LOOPS; ++i)
            n += sc_query(lib, "zhongguo", out, 8);
        if (rf) { w(rf, "loops="); wn(rf, LOOPS); w(rf, "\ncands_sum="); wn(rf, (unsigned)n); w(rf, "\n"); }
    }
    mark("m1");
    if (rf) {
        w(rf, "heap_used="); wn(rf, nb_heap_used()); w(rf, "\n");
        w(rf, "fallbacks="); wn(rf, nb_alloc_fallbacks()); w(rf, "\n");
        nb_close(rf);
    }
    nb_printf_at(6, 80, NB_GREEN, "queries ok (%d loops)", LOOPS);
    sc_close(lib);
    nb_close_lib(lib);
    nb_delay(2000);
}
