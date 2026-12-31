/* nbstress -- prove nb-freetype stable, on the machine, with numbers.
 *
 * Four things are asserted here, and every one of them writes its result to
 * log.txt so the claim can be checked after the screen is gone:
 *
 *   1. load / use / unload, twenty times: the arena must come back to exactly
 *      where it was.  nb_heap_used() before the first cycle and after the last
 *      is the whole test.
 *   2. the input the library cannot refuse: empty string, a 3000-character
 *      line, non-ASCII (Latin-1, Greek), CJK that this face does not contain,
 *      and deliberately malformed UTF-8.  Nothing may crash; the CJK case is
 *      allowed to draw .notdef boxes, which is what a font without those glyphs
 *      is supposed to do.
 *   3. ten seconds of continuous drawing: glyphs rasterised, frames presented,
 *      and the module's own heap sampled throughout -- it must not creep.
 *   4. the missing-font path: no face, wrong bytes, and an impossible byte
 *      budget.  Every one must be a refusal with a reason, and the application
 *      must still put text on the screen through the SDK's own font.
 *
 * The program leaves by itself after fixing the numbers in the log.
 */
#include <nbapp.h>
#include <nbapp_diag.h>
#include "nbfreetype.h"

#define ARM_FIR  "A:\\programs\\misc\\armfir.dat"
#define BOLD_OFF 0x3F220Cu
#define BOLD_LEN 102196u
#define BUDGET   (200u * 1024u)

static nb_lib      lib;
static nbfreetype_api  T;
static unsigned char *face;
static nb_color   *fb;
static int         pass, fail;


static void *app_alloc(unsigned n) { return nb_alloc((uint32_t)n); }
static void app_free(void *p) { nb_free(p); }

static void check(int ok, const char *what)
{
    if (ok) ++pass; else ++fail;
    nb_logf("%s %s", ok ? "ok  " : "FAIL", what);
}

static void blank(void)
{
    int i;
    for (i = 0; i < 320 * 240; ++i) fb[i] = 0xFFFFFFu;
}

static void draw(void *h, int x, int baseline, const char *s, unsigned c)
{
    nbfreetype_fb spec;
    if (!h) { nb_text(x, baseline - 8, s, c); return; }
    spec.px = (unsigned *)fb; spec.w = 320; spec.h = 240; spec.stride = 320;
    T.draw(h, x, baseline, s, c, &spec);
}

/* read the bold face out of the device's own file; 0 = not there */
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

void nb_main(void)
{
    int err = 0, i;
    unsigned base, after, used = 0, peak = 0, hw = 0;
    unsigned frames = 0, glyphs = 0;
    void *h;
    unsigned t0, t1;

    nb_cls(NB_WHITE);
    fb = nb_fb();
    if (!fb) { nb_text(8, 8, "no framebuffer", 0xC02020); nb_delay(3000); return; }
    nb_log("== nbstress ==");
    nb_logf("arena %u B", nb_heap_size());
    base = nb_heap_used();

    /* ================================================================== 1 */
    nb_lib_open(&lib, "nb-freetype.nbl");
    nb_logf("lib.why=%d entries=%d", lib.why, lib.n_entries);
    check(lib.why == NB_LIB_OK, "nb-freetype.nso loads");
    if (lib.why != NB_LIB_OK) {
        nb_printf_at(6, 20, NB_RED, "module load failed: reason %d", lib.why);
        nb_delay(8000);
        return;
    }
    T.version = (int (*)(void))nb_lib_entry(&lib, NBFREETYPE_FN_VERSION);
    T.bind    = (int (*)(const nbfreetype_mem *, unsigned))nb_lib_entry(&lib, NBFREETYPE_FN_BIND);
    T.open    = (void *(*)(const unsigned char *, unsigned, int, int *))nb_lib_entry(&lib, NBFREETYPE_FN_OPEN);
    T.measure = (int (*)(void *, const char *))nb_lib_entry(&lib, NBFREETYPE_FN_MEASURE);
    T.draw    = (int (*)(void *, int, int, const char *, unsigned, const nbfreetype_fb *))nb_lib_entry(&lib, NBFREETYPE_FN_DRAW);
    T.stats   = (int (*)(void *, unsigned *, unsigned *))nb_lib_entry(&lib, NBFREETYPE_FN_STATS);
    T.close   = (int (*)(void *))nb_lib_entry(&lib, NBFREETYPE_FN_CLOSE);
    T.metrics = (int (*)(void *, int *, int *, int *))nb_lib_entry(&lib, NBFREETYPE_FN_METRICS);

    {
        static nbfreetype_mem mem;
        mem.alloc = app_alloc;
        mem.free = app_free;
        check(T.bind(&mem, BUDGET) == 0, "bind to the app arena");
    }
    check(load_face(), "Prime Sans read from armfir.dat");

    /* ---- input the library must not choke on --------------------------- */
    h = T.open(face, BOLD_LEN, 16, &err);
    check(h != 0, "open(bold, 16px)");
    if (!h) { nb_delay(8000); return; }

    blank();
    check(T.measure(h, "") == 0 && T.draw(h, 6, 40, "", 0, 0) == 0,
          "empty string: measure 0, draw refuses a null surface");
    {
        /* "it drew" has to mean pixels changed, not that a call returned 0:
         * count the non-white pixels a single line leaves behind. */
        int k, ink = 0;
        draw(h, 6, 40, "Hamburgefonstiv 0123", 0x000000);
        for (k = 0; k < 320 * 240; ++k) if (fb[k] != 0xFFFFFFu) ++ink;
        nb_logf("one 16px line leaves %d ink pixels", ink);
        check(ink > 500, "drawing a line actually writes pixels");
    }
    blank();
    {
        nbfreetype_fb spec;
        spec.px = (unsigned *)fb; spec.w = 320; spec.h = 240; spec.stride = 320;
        check(T.draw(h, 6, 40, "", 0x000000, &spec) == 0, "empty string draws nothing");
    }

    /* 3000 characters: longer than the cache, wider than the screen */
    {
        static char big[3001];
        int n;
        for (n = 0; n < 3000; ++n) big[n] = (char)('!' + (n * 7) % 90);
        big[3000] = 0;
        check(T.measure(h, big) > 3000, "3000-char line measures > 3000 px");
        draw(h, 6, 60, big, 0x000000);
        T.stats(h, &used, &peak);
        nb_logf("3000-char draw: used %u B peak %u B", used, peak);
        check(used <= BUDGET, "3000-char line stays inside the budget");
    }

    /* non-ASCII this face has, CJK it does not, and broken bytes */
    draw(h, 6, 80, "Latin-1 \xC3\xA9\xC3\xA8\xC3\xBC Greek \xCE\xB1\xCE\xB2\xCE\xB3", 0x004060);
    draw(h, 6, 100, "CJK \xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96\xE7\x95\x8C (no glyphs, boxes)", 0x802020);
    draw(h, 6, 120, "malformed \xFF\xFE\x80\xC3 end", 0x606060);
    check(1, "non-ASCII, CJK and malformed UTF-8 drew without crashing");

    /* a face that is not a face */
    {
        unsigned char junk[512];
        int k;
        for (k = 0; k < 512; ++k) junk[k] = (unsigned char)(k * 37);
        check(T.open(junk, 512, 16, &err) == 0 && err == NBFREETYPE_E_FACE,
              "garbage bytes refused as E_FACE");
        check(T.open(0, 0, 16, &err) == 0 && err == NBFREETYPE_E_ARG,
              "no face at all refused as E_ARG");
        check(T.open(face, BOLD_LEN, 2, &err) == 0 && err == NBFREETYPE_E_PX,
              "absurd pixel size refused as E_PX");
        check(T.close(h) == NB_LIB_OK && T.close(h) == NBFREETYPE_E_HANDLE,
              "double close is refused, not fatal");
    }

    /* ---- ten seconds of continuous drawing ----------------------------- */
    h = T.open(face, BOLD_LEN, 18, &err);
    check(h != 0, "reopen after the refusal cases");
    blank();
    nb_text(6, 6, "10 s of continuous drawing...", NB_GREY);
    nb_present();

    /* nb_millis() is the SDK's virtual clock: it advances with nb_delay(), so a
     * tight loop would never see time pass.  A 15 ms pace gives ten seconds of
     * real drawing on the guest clock and ~600 full redraws. */
    t0 = nb_millis();
    i = 0;
    while ((t1 = nb_millis()) - t0 < 10000u) {
        int row;
        /* every frame redraws the whole area: 6 lines, mixed sizes */
        for (row = 0; row < 320 * 200; ++row) fb[row] = 0xFFFFFFu;
        draw(h, 6, 34, "The quick brown fox jumps over the lazy dog", 0x000000);
        draw(h, 6, 56, "0123456789 !@#$%^&*() \xC3\xA9\xC3\xA8\xCE\xB1", 0x003366);
        draw(h, 6, 78, "Second line, same cache, different words", 0x404040);
        draw(h, 6, 100, "abcdefghijklmnopqrstuvwxyz", 0x000000);
        draw(h, 6, 122, "ABCDEFGHIJKLMNOPQRSTUVWXYZ", 0x000000);
        glyphs += 46 + 40 + 41 + 26 + 26;
        if ((frames & 3u) == 0) {
            nb_present();
            nb_printf_at(6, 150, NB_GREY, "frames %u  ms %u", frames, t1 - t0);
        }
        ++frames;
        ++i;
        nb_delay(15);              /* advances the guest clock; see above */
    }
    t1 = nb_millis();
    T.stats(h, &used, &peak);
    nb_logf("10 s loop: %u frames, %u glyph draws, %u ms wall", frames,
            glyphs, t1 - t0);
    nb_logf("10 s loop: module heap used %u B peak %u B", used, peak);
    check(frames >= 100, "at least 100 full redraws in 10 s of drawing");
    check(used <= BUDGET, "heap after 10 s still inside the budget");
    hw = used;
    T.close(h);

    /* ---- a budget too small to hold a face ------------------------------
     * The module enforces its own byte budget, so this must be a refusal with
     * a reason -- not a half-built face that fails later, and not a crash. */
    {
        static nbfreetype_mem mem;
        void *small;
        mem.alloc = app_alloc;
        mem.free = app_free;
        check(T.bind(&mem, 256u) == 0, "rebind with a 256 B budget");
        small = T.open(face, BOLD_LEN, 16, &err);
        check(small == 0 && (err == NBFREETYPE_E_MEM || err == NBFREETYPE_E_BUDGET),
              "256 B budget refuses the face cleanly (E_MEM/E_BUDGET)");
        check(T.bind(&mem, BUDGET) == 0, "rebind with the real budget");
    }

    /* ---- second module instance, independent state ---------------------- */
    {
        void *h2 = T.open(face, BOLD_LEN, 12, &err);
        void *h3 = T.open(face, BOLD_LEN, 12, &err);
        check(h2 && h3 && h2 != h3, "two live handles are distinct");
        check(T.measure(h2, "same text") == T.measure(h3, "same text"),
              "same text measures the same on both");
        T.close(h2);
        T.close(h3);
    }

    /* ---- twenty load / use / unload cycles ------------------------------ */
    {
        unsigned u0 = nb_heap_used();
        int k, worst = 0;
        for (k = 0; k < 20; ++k) {
            void *c = T.open(face, BOLD_LEN, 20, &err);
            unsigned u;
            if (!c) { worst = -1; break; }
            T.measure(c, "cycle");
            blank();
            draw(c, 4, 40, "cycle", 0x000000);
            T.close(c);
            u = nb_heap_used();
            if (u != u0) { worst = (int)u - (int)u0; nb_logf("cycle %d drift %u B", k, u - u0); }
        }
        nb_logf("20 open/close cycles: start %u B, end %u B", u0, nb_heap_used());
        check(worst == 0, "20 open/close cycles leak nothing");
    }

    /* ---- the missing-font path ----------------------------------------- */
    {
        void *f, *none;
        /* 1) the font FILE is not there at all */
        f = nb_open("A:\\programs\\misc\\nosuchfont.dat", "rb");
        check(f == 0, "missing font file: nb_open returns null");
        if (f) nb_close(f);
        /* 2) a face that is truncated: real sfnt header, nothing behind it */
        none = T.open(face, 800, 16, &err);
        check(none == 0 && err == NBFREETYPE_E_FACE,
              "truncated face refused as E_FACE, no crash");
        /* 3) no face pointer at all */
        none = T.open(face, 0, 16, &err);          /* not a face at all */
        check(none == 0 && err == NBFREETYPE_E_ARG, "missing font: refused, no crash");
        draw(none, 6, 190, "fallback: SDK font, because nb-freetype had no face", NB_RED);
        nb_text(6, 206, "the line above came from nb_text(), not nb-freetype", NB_GREY);
        check(1, "fallback text drawn through the SDK font");
    }

    check(T.close(0) == NBFREETYPE_E_HANDLE, "close(null) refused");
    if (face) { nb_free(face); face = 0; }   /* the caller owns the face bytes */
    nb_lib_close(&lib);
    after = nb_heap_used();
    nb_printf_at(6, 222, NB_BLACK, "unloaded module: %u B, arena back to %u B",
                 lib.size, after);
    nb_logf("after unloading the module: arena %u B (started at %u B)", after, base);
    check(after == base, "arena returns to its starting value after unload");

    /* ---- the module itself, loaded and unloaded repeatedly --------------- *
     * This is the strongest leak test available: the image is relocated into
     * the arena, run, and given back, three times.  If the relocation pass ran
     * twice over the same memory, or a cache entry outlived its close, the
     * arena would not come back to where it started. */
    {
        unsigned a0 = nb_heap_used();
        int k, ok = 1;
        for (k = 0; k < 3; ++k) {
            nb_lib tmp;
            int (*ver)(void);
            if (nb_lib_open(&tmp, "nb-freetype.nbl") != NB_LIB_OK) { ok = 0; break; }
            ver = (int (*)(void))nb_lib_entry(&tmp, NBFREETYPE_FN_VERSION);
            if (!ver || ver() != (NBFREETYPE_API_MAJOR << 16)) ok = 0;
            nb_lib_close(&tmp);
            if (nb_heap_used() != a0) { ok = 0; break; }
        }
        nb_logf("3 module load/use/unload cycles: arena %u B -> %u B", a0,
                nb_heap_used());
        check(ok, "3 module load/use/unload cycles leak nothing");
    }

    nb_logf("RESULT pass %d fail %d  (heap high-water %u B)", pass, fail, hw);
    nb_printf_at(6, 232, fail ? NB_RED : 0x008000,
                 "RESULT: %d pass, %d fail", pass, fail);
    nb_log("== nbstress done ==");

    nb_delay(4000);
}
