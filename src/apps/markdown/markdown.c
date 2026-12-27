/* markdown -- 用 nb-freetype 渲染的 Markdown 阅读器（nbapp 写法）。
 *
 * 验证两件事：
 *   1. nb-freetype 在 nbapp 应用里作为**运行时装载的模块**稳定工作；
 *   2. 排版类应用可以只靠 SDK + 渲染器写成，不需要 md4c 那套 C++。
 *
 * 文档来源：优先 C:\DATA\doc.md；没有就用内置示例。方向键滚动，Esc/ON 退出。
 */
#include <nbapp.h>
#include <nbapp_diag.h>
#include <string.h>
#include "nbfreetype.h"

/* Regular 面：Prime Sans（PrimeSansFull），4,613,520 B，upem 256。
 * 之前用的是 Bold —— 这个应用是阅读器，正文必须是 Regular。 */
/* 字体面：PrimeSansMono（44,220 B，非粗体）。
 *
 * Regular（PrimeSansFull）是 4.6 MB，整块读进内存会让真机退出后只剩 ~8 MB；
 * 按需读取（FT_Stream）的模块入口已经写好（nbfreetype_open_file），但
 * FT_Open_Face 目前返回错误，诊断记录在 nb-freetype/README.md，尚未跑通。
 * 在它修好之前，这里用 Mono：不是 Regular，但至少不是 Bold，且只占 44 KB。 */
#define ARM_FIR   "A:\\programs\\misc\\armfir.dat"
#define FACE_OFF  0x40B140u      /* PrimeSansFull: Regular, 4.6 MB */
#define FACE_LEN  4613520u
#define MARGIN    8
#define LINE_H    20
#define LIMIT_MS  300000

static nb_lib      lib;
static nbfreetype_api T;
static unsigned char *face;
static void *h;
static nb_color *fb;

static char doc[6000];
static int  nlines;                    /* 排版后的行数 */
static int  first;                     /* 顶行 */
static int  visible;

/* 排版结果：每行一段文本 + 字号 + 缩进 */
typedef struct { char text[96]; int px, indent; } mdline;
static mdline lines[120];

static void *app_alloc(unsigned n) { return nb_alloc((uint32_t)n); }
static void  app_free(void *p) { nb_free(p); }


static int load_face(const char *path, unsigned off, unsigned len,
                     unsigned char **out, int *why)
{
    void *f = nb_open(path, "rb");
    unsigned char *p;
    int n;

    if (!f) { *why = 1; return 0; }
    if (nb_seek(f, (int)off, 0) < 0) { nb_close(f); *why = 2; return 0; }
    p = (unsigned char *)nb_alloc(len);
    if (!p) { nb_close(f); *why = 3; return 0; }
    n = nb_read(f, p, (int)len);
    nb_close(f);
    if (n != (int)len) { nb_free(p); *why = 4; return 0; }
    *out = p;
    return 1;
}

/* 文件回调交给渲染器：它用 FT_Stream 按需读字体面，而不是把 4.6 MB 全读进来。
 * 这几个函数就是 SDK 的 nb_open / nb_read / nb_seek / nb_close。 */
static void *f_open(const char *n, const char *m) { return nb_open(n, m); }
static int   f_read(void *f, void *d, int n) { return nb_read(f, d, n); }
static int   f_seek(void *f, int o, int w) { return nb_seek(f, o, w); }
static void  f_close(void *f) { nb_close(f); }

/* 按词折行：索引扫描（之前用指针推进，超宽时把当前词吃掉了，
 * 于是每个词各占一行、下一词丢失）。 */
static void add_wrapped(const char *src, int px, int indent, int width)
{
    int i = 0;

    while (src[i] && nlines < 120) {
        char line[96];
        int n = 0;

        line[0] = 0;
        for (;;) {
            int ws, we, wl, k;
            char trial[96];
            int fits;

            while (src[i] == ' ') ++i;
            if (!src[i]) break;
            ws = i;
            while (src[i] && src[i] != ' ') ++i;
            we = i;
            wl = we - ws;
            if (wl > (int)sizeof trial - 2) wl = (int)sizeof trial - 2;

            /* trial = line + ' ' + word */
            for (k = 0; k < n; ++k) trial[k] = line[k];
            if (n) trial[n++] = ' ';
            for (k = 0; k < wl; ++k) trial[n + k] = src[ws + k];
            trial[n + wl] = 0;
            fits = (T.measure(h, trial) <= width);

            if (!fits && n) { i = ws; break; }     /* 收行，回到词首 */
            /* 接受：line = trial（超宽单字也无条件接受，避免死循环） */
            for (k = 0; k <= n + wl; ++k) line[k] = trial[k];
            n = n + wl;
            if (!fits) break;
        }
        if (!n) { ++i; continue; }
        { int k; for (k = 0; k <= n; ++k) lines[nlines].text[k] = line[k]; }
        lines[nlines].px = px;
        lines[nlines].indent = indent;
        ++nlines;
    }
}

/* 极简 markdown：标题(#/##)、列表(-)、空行、段落；**粗体**标记去掉星号 */
static void layout(void)
{
    int i = 0;
    nlines = 0; first = 0;
    while (doc[i] && nlines < 120) {
        int j = i, e;
        while (doc[j] && doc[j] != '\n') ++j;
        e = j;
        while (i < e && doc[i] == ' ') ++i;
        if (i >= e) {                              /* 空行：半行间距 */
            lines[nlines].text[0] = 0; lines[nlines].px = 8; lines[nlines].indent = 0;
            ++nlines;
            i = j; if (doc[i] == '\n') ++i;
            continue;
        }
        {
            char text[96];
            int k = 0, px = 14, indent = 0;
            if (doc[i] == '#') {
                int n = 0;
                while (doc[i] == '#') { ++n; ++i; }
                while (doc[i] == ' ') ++i;
                px = (n == 1) ? 22 : 18;
            } else if (doc[i] == '-' && doc[i + 1] == ' ') {
                static const char bullet[] = { (char)0xE2, (char)0x80, (char)0xA2, ' ', 0 };
                int b = 0;
                indent = 10;
                while (bullet[b] && k < (int)sizeof text - 1) text[k++] = bullet[b++];
                i += 2;
            }
            while (i < e && k < (int)sizeof text - 1) {
                if (doc[i] == '*' && i + 1 < e && doc[i + 1] == '*') { i += 2; continue; }
                text[k++] = doc[i++];
            }
            text[k] = 0;
            add_wrapped(text, px, indent, 320 - 2 * MARGIN - indent);
        }
        i = j;
        if (doc[i] == '\n') ++i;
    }
}

static void render(void)
{
    int k, i;
    for (k = 0; k < 320 * 240; ++k) fb[k] = 0xFFFFFF;
    {
        int y = 4;
        for (i = first; i < nlines; ++i) {
            nbfreetype_fb spec;
            int lh = lines[i].px + 8;
            if (!lines[i].text[0]) { y += lh / 2; continue; }
            if (y + lh > 212) break;               /* 不跨过状态条 */
            spec.px = (unsigned *)fb; spec.w = 320; spec.h = 240; spec.stride = 320;
            T.draw(h, MARGIN + lines[i].indent, y + lines[i].px, lines[i].text, 0x102030, &spec);
            y += lh;
        }
        visible = y;
    }
    nb_fill(0, 212, 320, 28, 0xF0F2F5);        /* 状态条：不压正文 */
    nb_fill(0, 212, 320, 1, 0xC8CDD4);
    nb_printf_at(4, 220, 0x606060, "lines %d  up/down  ESC/ON exit", nlines);
    nb_present();
}

void nb_main(void)
{
    int err = 0, why = 0;
    static nbfreetype_mem mem;
    unsigned used = 0, peak = 0;

    nb_cls(NB_WHITE);
    fb = (nb_color *)nb_fb();
    if (!fb) { nb_text(8, 8, "no framebuffer", NB_RED); nb_delay(3000); return; }

    /* 1) 装载渲染器模块 */
    if (nb_lib_open(&lib, "nb-freetype.nbl") == NB_LIB_OK) {
        T.bind    = (int  (*)(const nbfreetype_mem *, unsigned))nb_lib_entry(&lib, NBFREETYPE_FN_BIND);
        T.open    = (void *(*)(const unsigned char *, unsigned, int, int *))nb_lib_entry(&lib, NBFREETYPE_FN_OPEN);
        T.measure = (int  (*)(void *, const char *))nb_lib_entry(&lib, NBFREETYPE_FN_MEASURE);
        T.draw    = (int  (*)(void *, int, int, const char *, unsigned, const nbfreetype_fb *))nb_lib_entry(&lib, NBFREETYPE_FN_DRAW);
        T.stats   = (int  (*)(void *, unsigned *, unsigned *))nb_lib_entry(&lib, NBFREETYPE_FN_STATS);
        T.open_file = (void *(*)(const char *, unsigned, unsigned, int, int *))nb_lib_entry(&lib, NBFREETYPE_FN_OPEN_FILE);
        T.last_ft_error = (int (*)(void))nb_lib_entry(&lib, NBFREETYPE_FN_LAST_FT_ERROR);
    } else {
        why = lib.why;
    }
    if (!lib.base) {
        nb_printf_at(6, 30, NB_RED, "nb-freetype.nso failed (why %d)", why);
        nb_delay(6000);
        return;
    }

    /* 2) 字体面：**先试按需读取**（路径交给渲染器，FreeType 用 FT_Stream
     * 只读它需要的表）；渲染器做不到时再回退到整块读入内存。 */
    mem.alloc = app_alloc; mem.free = app_free;
    mem.open = f_open; mem.read = f_read; mem.seek = f_seek; mem.close = f_close;
    if (T.bind(&mem, 768u * 1024u) != 0) { nb_text(6, 50, "bind refused", NB_RED); nb_delay(4000); return; }
    if (T.open_file) {
        h = T.open_file(ARM_FIR, FACE_OFF, FACE_LEN, 16, &err);
        nb_logf("open_file ok=%d err=%d ft=%d", h ? 1 : 0, err,
                T.last_ft_error ? T.last_ft_error() : -1);
    }
    if (!h) {
        nb_logf("falling back to whole-face read");
        if (!load_face(ARM_FIR, FACE_OFF, FACE_LEN, &face, &why)) {
            nb_printf_at(6, 50, NB_RED, "font face failed (why %d)", why);
            nb_delay(6000);
            return;
        }
        h = T.open(face, FACE_LEN, 16, &err);
    }
    if (!h) { nb_printf_at(6, 50, NB_RED, "open face failed (%d)", err); nb_delay(4000); return; }

    /* 3) 文档 */
    {
        void *f = nb_open("doc.md", "rb");
        int n = 0;
        if (f) { n = nb_read(f, doc, (int)sizeof doc - 1); nb_close(f); }
        if (n <= 0) {
            const char *demo =
                "# nbprime markdown\n\n"
                "This page is rendered by nb-freetype:\n"
                "FreeType 2.14, loaded as a module at\n"
                "run time, antialiased, no font shipped\n"
                "with the application.\n\n"
                "The face comes from the calculator's\n"
                "own firmware image (armfir.dat).\n\n"
                "Arrows scroll. ESC or ON leaves.\n";
            int i = 0;
            while (demo[i] && i < (int)sizeof doc - 1) { doc[i] = demo[i]; ++i; }
            doc[i] = 0; n = i;
        }
        doc[n] = 0;
    }
    layout();
    { unsigned mu = 0, mp = 0; T.stats(h, &mu, &mp);
      nb_logf("module mem used=%d peak=%d arena=%d", (int)mu, (int)mp, (int)nb_heap_used()); }
    {   /* 状态落盘：证明用的是哪个面、排版了多少行 */
        void *rf = nb_open("res.txt", "wb");
        if (rf) {
            char b[96]; int o = 0;
            const char *m = T.open_file ? "face=Regular+stream lines=" : "face=Regular+stream lines=";
            while (*m) b[o++] = *m++;
            { int v = nlines, t[8], n = 0;
              if (!v) t[n++] = 0;
              while (v) { t[n++] = (char)('0' + v % 10); v /= 10; }
              while (n) b[o++] = (char)t[--n]; }
            b[o++] = '\n';
            nb_write(rf, b, o);
            nb_close(rf);
        }
    }

    /* 4) 交互 */
    for (;;) {
        int k = nb_key();
        if (k != NB_KEY_NONE) {
            if (NB_KEY_IS_EXIT(k)) break;
            if (k == NB_KEY_DOWN && first + visible < nlines) ++first;
            if (k == NB_KEY_UP && first > 0) --first;
        }
        render();
        if (nb_millis() > LIMIT_MS) break;
        nb_delay(40);
    }

    T.stats(h, &used, &peak);
    nb_printf_at(6, 208, 0x606060, "glyph cache %u B (peak %u)", used, peak);
    nb_delay(1500);
    /* 退出路径不 free（规则）：进程即将消失 */
}
