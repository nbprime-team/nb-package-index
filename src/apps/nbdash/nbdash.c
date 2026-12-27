/* nbdash -- two modules, one screen: nb-freetype draws the text, nbui draws the
 * widgets, and this application is the only thing that knows both exist.
 *
 * The wiring is the interesting part, because it is what "nbui depends on
 * nb-freetype" means on a machine with no dynamic linker:
 *
 *     nb-freetype.nso  --(offset table)-->  this app  --(host table)-->  nbui.nso
 *
 * The app holds two nb_lib handles, builds an nbfreetype_api from one and an
 * nbui_host from the other, and from then on neither module knows the other's
 * address.  If nb-freetype fails to load, the same host table is pointed at the
 * SDK's 5x8 font and the widgets still come up -- that is the fallback path,
 * exercised for real in nbstress.
 *
 * The dashboard animates for a few seconds and then leaves by itself.
 */
#include <nbapp.h>
#include <nbapp_diag.h>
#include "nbfreetype.h"
#include "nbui.h"

#define ARM_FIR    "A:\\programs\\misc\\armfir.dat"
#define BOLD_OFF   0x3F220Cu
#define BOLD_LEN   102196u
#define MONO_OFF   0x8716D0u
#define MONO_LEN   44220u
#define BUDGET     (200u * 1024u)

static nb_lib      tlib, ulib;
static nbfreetype_api  T;
static nbui_api    W;
static unsigned char *face;
static void       *h_small, *h_normal, *h_large;
static int         text_ok;
static nb_color   *fb;

/* ---- the host table nbui calls ---------------------------------------- */
static unsigned host_measure(void *ctx, const char *s, int size)
{
    void *h = (size == NBUI_SMALL) ? h_small : (size == NBUI_LARGE) ? h_large : h_normal;
    (void)ctx;
    if (text_ok && h) return (unsigned)T.measure(h, s);
    return (unsigned)nb_fwfont_width(s) > 0 ? (unsigned)nb_fwfont_width(s)
                                            : 6u * 5u;   /* 5x8 fallback */
}

static void host_draw(void *ctx, int x, int baseline, const char *s,
                      unsigned colour, int size)
{
    void *h = (size == NBUI_SMALL) ? h_small : (size == NBUI_LARGE) ? h_large : h_normal;
    (void)ctx;
    if (text_ok && h) {
        nbfreetype_fb spec;
        spec.px = (unsigned *)fb; spec.w = 320; spec.h = 240; spec.stride = 320;
        T.draw(h, x, baseline, s, colour, &spec);
        return;
    }
    nb_text(x, baseline - 8, s, colour);       /* graceful: SDK font */
}

static int host_line(void *ctx, int size)
{
    int asc = 0, desc = 0, line = 0;
    void *h = (size == NBUI_SMALL) ? h_small : (size == NBUI_LARGE) ? h_large : h_normal;
    (void)ctx;
    if (text_ok && h && T.metrics(h, &asc, &desc, &line) == 0 && line > 0) return line;
    return 12;
}

/* a two-function formatter: the SDK has nb_printf_at for the screen, but the
 * values here go into widget text, which is just a string */
static void fmt_u(char *dst, unsigned v, const char *suffix, int *ms)
{
    char tmp[12];
    int n = 0, i = 0;
    if (ms) {
        if (*ms >= 0) { fmt_u(dst, (unsigned)*ms, " ms", 0); }
        return;
    }
    if (!v) tmp[n++] = '0';
    while (v) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n) dst[i++] = tmp[--n];
    while (suffix && *suffix) dst[i++] = *suffix++;
    dst[i] = 0;
}

static void *app_alloc(unsigned n) { return nb_alloc((uint32_t)n); }
static void app_free(void *p) { nb_free(p); }

static int load_face(void)
{
    void *f = nb_open(ARM_FIR, "rb");
    int n;
    if (!f) return 0;
    if (nb_seek(f, (int)BOLD_OFF, 0) < 0) { nb_close(f); return 0; }
    face = (unsigned char *)nb_alloc(BOLD_LEN);
    if (!face) { nb_close(f); return 0; }
    n = nb_read(f, face, (int)BOLD_LEN);
    nb_close(f);
    return n == (int)BOLD_LEN;
}

static void text_direct(int x, int baseline, const char *s, unsigned c, void *h)
{
    if (text_ok && h) {
        nbfreetype_fb spec;
        spec.px = (unsigned *)fb; spec.w = 320; spec.h = 240; spec.stride = 320;
        T.draw(h, x, baseline, s, c, &spec);
    } else {
        nb_text(x, baseline - 8, s, c);
    }
}

void nb_main(void)
{
    int err = 0, i, frames = 0;
    unsigned arena0 = nb_heap_used();
    unsigned used = 0, peak = 0;
    unsigned t0;
    nbui_surface surf;
    nbui_host host;
    char val[24];

    nb_cls(NB_WHITE);
    fb = nb_fb();
    if (!fb) { nb_text(8, 8, "no framebuffer", 0xC02020); nb_delay(3000); return; }
    nb_log("== nbdash ==");

    /* ---- module 1: nb-freetype --------------------------------------------- */
    if (nb_lib_open(&tlib, "nb-freetype.nbl") == NB_LIB_OK) {
        static nbfreetype_mem mem;
        T.version = (int (*)(void))nb_lib_entry(&tlib, NBFREETYPE_FN_VERSION);
        T.bind    = (int (*)(const nbfreetype_mem *, unsigned))nb_lib_entry(&tlib, NBFREETYPE_FN_BIND);
        T.open    = (void *(*)(const unsigned char *, unsigned, int, int *))nb_lib_entry(&tlib, NBFREETYPE_FN_OPEN);
        T.measure = (int (*)(void *, const char *))nb_lib_entry(&tlib, NBFREETYPE_FN_MEASURE);
        T.draw    = (int (*)(void *, int, int, const char *, unsigned, const nbfreetype_fb *))nb_lib_entry(&tlib, NBFREETYPE_FN_DRAW);
        T.stats   = (int (*)(void *, unsigned *, unsigned *))nb_lib_entry(&tlib, NBFREETYPE_FN_STATS);
        T.close   = (int (*)(void *))nb_lib_entry(&tlib, NBFREETYPE_FN_CLOSE);
        T.metrics = (int (*)(void *, int *, int *, int *))nb_lib_entry(&tlib, NBFREETYPE_FN_METRICS);
        mem.alloc = app_alloc;
        mem.free = app_free;
        if (T.bind(&mem, BUDGET) == 0 && load_face()) {
            h_small  = T.open(face, BOLD_LEN, 11, &err);
            h_normal = T.open(face, BOLD_LEN, 14, &err);
            h_large  = T.open(face, BOLD_LEN, 20, &err);
            text_ok = (h_normal != 0);
        }
        nb_logf("nb-freetype: image %u B, text %s", tlib.size, text_ok ? "on" : "off");
    } else {
        nb_logf("nb-freetype: load failed reason %d -> SDK font fallback", tlib.why);
    }

    /* ---- module 2: nbui (depends on the host table below) -------------- */
    if (nb_lib_open(&ulib, "nbui.nbl") != NB_LIB_OK) {
        nb_logf("nbui: load failed reason %d", ulib.why);
        nb_text(6, 20, "nbui.nso did not load", NB_RED);
        nb_printf_at(6, 40, NB_BLACK, "reason %d", ulib.why);
        nb_delay(8000);
        return;
    }
    W.version = (int (*)(void))nb_lib_entry(&ulib, NBUI_FN_VERSION);
    W.init    = (int (*)(const nbui_host *))nb_lib_entry(&ulib, NBUI_FN_INIT);
    W.begin   = (int (*)(const nbui_surface *))nb_lib_entry(&ulib, NBUI_FN_BEGIN);
    W.panel   = (void (*)(int, int, int, int, const char *))nb_lib_entry(&ulib, NBUI_FN_PANEL);
    W.label   = (void (*)(int, int, const char *, int, unsigned))nb_lib_entry(&ulib, NBUI_FN_LABEL);
    W.button  = (void (*)(int, int, int, int, const char *, int))nb_lib_entry(&ulib, NBUI_FN_BUTTON);
    W.rule    = (void (*)(int, int, int, unsigned))nb_lib_entry(&ulib, NBUI_FN_RULE);
    W.field   = (void (*)(int, int, int, const char *, const char *))nb_lib_entry(&ulib, NBUI_FN_FIELD);
    W.end     = (void (*)(void))nb_lib_entry(&ulib, NBUI_FN_END);

    host.ctx = 0;
    host.measure = host_measure;
    host.draw = host_draw;
    host.line_height = host_line;
    host.alloc = app_alloc;
    host.free = app_free;
    if (W.init(&host) != NBUI_OK) {
        nb_text(6, 20, "nbui_init refused", NB_RED);
        nb_delay(8000);
        return;
    }
    nb_logf("nbui: image %u B, api v%x, %d entries", ulib.size,
            ulib.api_version >> 16, ulib.n_entries);

    surf.px = (unsigned *)fb;
    surf.w = 320; surf.h = 240; surf.stride = 320;

    /* ---- animate: redraw the whole frame N times ----------------------- */
    t0 = nb_millis();
    for (i = 0; i <= 40; ++i) {
        int k;
        for (k = 0; k < 320 * 240; ++k) fb[k] = 0xF2F4F7u;

        W.begin(&surf);
        W.panel(8, 8, 304, 132, "nbprime / loaded modules");
        W.field(20, 48, 280, "nb-freetype", text_ok ? "FreeType 2.14, 18px" : "fallback: SDK 5x8");
        fmt_u(val, tlib.size, " B", 0);
        W.field(20, 70, 280, "nb-freetype image", val);
        fmt_u(val, ulib.size, " B", 0);
        W.field(20, 92, 280, "nbui image", val);
        fmt_u(val, (unsigned)i, "", 0);
        W.field(20, 114, 280, "frames drawn", val);

        W.button(20, 156, 88, 30, "Start", NBUI_UP);
        W.button(116, 156, 88, 30, "Stop", NBUI_DOWN);
        W.button(212, 156, 88, 30, "Reset", NBUI_FOCUS);

        W.panel(8, 196, 304, 36, 0);
        W.label(20, 220, "two .nso files, one screen", NBUI_NORMAL, 0x00171A1Du);
        W.end();

        if (i == 0) nb_present();
        if ((i & 7) == 0) nb_present();            /* ~8 presents */
        frames++;
        nb_delay(120);
    }

    T.stats(h_small, &used, &peak);
    nb_logf("frames %d in %u ms, module heap used %u B peak %u B",
            frames, nb_millis() - t0, used, peak);
    nb_logf("arena %u B used of %u B", nb_heap_used() - arena0, nb_heap_size());
    nb_log("== nbdash done ==");

    nb_delay(3000);

    /* Nothing is freed here on purpose.
     *
     * Once nb_main() returns, this whole process is torn down and every byte
     * goes back with it, so exit-time frees buy nothing -- while every single
     * "the calculator restarted when I left the app" bug we have hit came from
     * handing memory back while the firmware might still be looking at it.
     * Teardown is for mid-run unloads (see nbstress); at the end, just return. */
}
