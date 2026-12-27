/* sanguosha -- TI-Lua 三国杀 Expansion 在 nbapp 上跑。
 *
 * 三层：
 *   nblua（模块） 跑 Lua 5.4；ti_shim.lua 把 TI-Lua 的 platform/gc/on/timer/
 *   image 补出来；game/*.lua 是 Expansion 本体（一行不改）。
 *   画东西：Lua 里 host("fill"|"text"|"drawimg"|...) -> 这里的回调 -> nb_fb。
 *   字：nbfont + PrimeSans（7/9/11 px，跟 TI 的 sansserif 字号对应）。
 */
#include <nbapp.h>
#include <nbapp_diag.h>
#include "nblua.h"
#include "nbfont.h"

/* ---- nbfont（可选字体） ---- */
static nb_lib g_nf;
static int (*p_nf_bind)(const nbfont_host *);
static void *(*p_nf_open)(const char *, unsigned, unsigned, int, int *);
static int (*p_nf_close)(void *);
static int (*p_nf_measure)(void *, const char *);
static int (*p_nf_draw)(void *, int, int, const char *, unsigned,
			const nbfont_fb *, int);

static void *nf_alloc(unsigned n) { return nb_alloc(n); }
static void *nf_open_cb(const char *p, const char *m) { return nb_open(p, m); }
static int nf_read_cb(void *f, void *d, int n) { return nb_read(f, d, n); }
static int nf_seek_cb(void *f, int o, int w) { return nb_seek(f, o, w); }
static void nf_close_cb(void *f) { nb_close(f); }
static int nf_lib_open_cb(const char *name, unsigned req, const char *file, void **out)
{
	nb_lib *l; (void)file;
	l = (nb_lib *)nb_alloc((uint32_t)sizeof(nb_lib));
	if (!l) return -1;
	if (nb_lib_open_req(l, name, req) != NB_LIB_OK) { nb_free(l); return -1; }
	*out = l;
	return 0;
}
static void *nf_lib_entry_cb(void *lib, int idx) { return nb_lib_entry((nb_lib *)lib, idx); }
static void nf_lib_close_cb(void *lib) { nb_lib_close((nb_lib *)lib); nb_free(lib); }

static nbfont_host g_nfhost = {
	1u, nf_alloc, nb_free, nf_open_cb, nf_read_cb, nf_seek_cb, nf_close_cb,
	nf_lib_open_cb, nf_lib_entry_cb, nf_lib_close_cb
};

static void *g_face[3];		/* 7 / 9 / 11 px */
static int   g_px = 11;
static int   g_font_ok;

static void font_open_px(int px)
{
	int i = (px <= 7) ? 0 : (px <= 9 ? 1 : 2);
	int want = i == 0 ? 7 : (i == 1 ? 9 : 11);
	char path[128];
	void *f;
	int sz, err = 0;

	if (g_face[i])
		return;
	if (!g_font_ok)
		return;
	if (!nb_res_path("prime-sans", NBL_VER(1, 0), "PrimeSans.ttf", path,
			 (unsigned)sizeof path))
		return;
	f = nb_open(path, "rb");
	if (!f)
		return;
	sz = nb_size(f);
	nb_close(f);
	if (sz <= 0)
		return;
	g_face[i] = p_nf_open(path, 0, (unsigned)sz, want, &err);
	if (!g_face[i])
		nb_logf("sgs: font px=%d failed err=%d", want, err);
}

static void *font_face(void)
{
	font_open_px(g_px);
	return g_face[(g_px <= 7) ? 0 : (g_px <= 9 ? 1 : 2)];
}

/* ---- 画 ---- */
static unsigned g_rgb;		/* 当前颜色（0xRRGGBB） */

static unsigned col(unsigned rgb)
{
	return 0xFF000000u | rgb;
}

static void blit_image(int x0, int y0, const unsigned char *d, int len)
{
	unsigned w, h, stride;
	const unsigned char *px;
	int x, y;

	if (len < 20)
		return;
	w = (unsigned)d[0] | ((unsigned)d[1] << 8) | ((unsigned)d[2] << 16) |
	    ((unsigned)d[3] << 24);
	h = (unsigned)d[4] | ((unsigned)d[5] << 8) | ((unsigned)d[6] << 16) |
	    ((unsigned)d[7] << 24);
	stride = (unsigned)d[12] | ((unsigned)d[13] << 8) | ((unsigned)d[14] << 16) |
		 ((unsigned)d[15] << 24);
	px = d + 20;
	if (!w || !h || !stride || (int)(20 + stride * h) > len)
		return;
	{
		nb_color *fb = nb_fb();

		if (!fb)
			return;
		for (y = 0; y < (int)h; y++) {
			const unsigned char *row = px + (unsigned)y * stride;

			if (y0 + y < 0 || y0 + y >= nb_screen_h())
				continue;
			for (x = 0; x < (int)w; x++) {
				unsigned v = (unsigned)row[2 * x] |
					     ((unsigned)row[2 * x + 1] << 8);
				unsigned r, g, b;

				/* TI 的 16 位像素是 **ARGB1555**：bit15 = 不透明，
				 * 其余 5-5-5。按 RGB565 解就是一片彩色杂点（bit15=0
				 * 的透明底会被当成浅蓝）。 */
				if (!(v & 0x8000u))
					continue;
				r = ((v >> 10) & 31) * 255 / 31;
				g = ((v >> 5) & 31) * 255 / 31;
				b = (v & 31) * 255 / 31;

				if (x0 + x < 0 || x0 + x >= nb_screen_w())
					continue;
				fb[(y0 + y) * nb_screen_w() + x0 + x] =
					0xFF000000u | (r << 16) | (g << 8) | b;
			}
		}
	}
}

static int g_dirty = 1;
static int g_auto;			/* auto.txt 在：每 0.7s 调一次 __auto() */
static uint32_t g_auto_last;
static unsigned g_text_calls, g_fill_calls;

static int g_timer_ms;
static uint32_t g_timer_last;

static void *my_realloc(void *p, unsigned n)
{
	unsigned old, i;
	unsigned char *q;

	if (!p) return nb_alloc(n);
	old = nb_alloc_size(p);
	if (n <= old) return p;
	q = (unsigned char *)nb_alloc(n);
	if (!q) return 0;
	for (i = 0; i < old; i++) q[i] = ((unsigned char *)p)[i];
	nb_free(p);
	return q;
}

static void sapp(char *d, int cap, const char *s)
{
	int n = 0, i = 0;

	while (d[n]) n++;
	while (s[i] && n < cap - 1) d[n++] = s[i++];
	d[n] = 0;
}

static void num_out(char *out, unsigned cap, int v)
{
	char b[16];
	int n = 0, i = 0;

	if (v < 0) { if (i < (int)cap - 1) out[i++] = '-'; v = -v; }
	if (!v) b[n++] = '0';
	while (v > 0) { b[n++] = (char)('0' + v % 10); v /= 10; }
	while (n > 0 && i < (int)cap - 1) out[i++] = b[--n];
	out[i] = 0;
}

static int host_cb(const char *name, int n, const double *a, const char *s,
		   int slen, char *out, unsigned cap)
{
	int x = n > 0 ? (int)a[0] : 0;
	int y = n > 1 ? (int)a[1] : 0;
	int w = n > 2 ? (int)a[2] : 0;
	int h = n > 3 ? (int)a[3] : 0;

	(void)slen;
	if (name[0] == 'f' && name[1] == 'i') {			/* fill */
		g_fill_calls++;
		g_rgb = n > 4 ? (unsigned)a[4] : 0;
		nb_fill(x, y, w, h, col(g_rgb));
		return 0;
	}
	if (name[0] == 't' && name[1] == 'e') {			/* text */
		g_text_calls++;
		void *face;
		nbfont_fb fb;
		g_rgb = n > 2 ? (unsigned)a[2] : 0;
		face = font_face();
		if (!face || !s)
			return 0;
		fb.px = (unsigned *)nb_fb();
		fb.w = nb_screen_w();
		fb.h = nb_screen_h();
		fb.stride = fb.w;
		p_nf_draw(face, x, y, s, col(g_rgb), &fb, 2);
		return 0;
	}
	if (name[0] == 'm') {					/* measure */
		void *face = font_face();

		num_out(out, cap, face && s ? p_nf_measure(face, s) : 0);
		return 0;
	}
	if (name[0] == 'n') {					/* note: 调试日志 */
		nb_logf("sgs: %s", s ? s : "");
		return 0;
	}
	if (name[0] == 's') {					/* setfont */
		g_px = n > 0 ? (int)a[0] : 11;
		return 0;
	}
	if (name[0] == 'i') {					/* invalid */
		g_dirty = 1;
		return 0;
	}
	if (name[0] == 'r') {					/* rect */
		g_rgb = n > 4 ? (unsigned)a[4] : 0;
		nb_frame(x, y, w, h, col(g_rgb));
		return 0;
	}
	if (name[0] == 'l') {					/* line */
		g_rgb = n > 4 ? (unsigned)a[4] : 0;
		nb_line(x, y, w, h, col(g_rgb));
		return 0;
	}
	if (name[0] == 'd') {					/* drawimg */
		if (s)
			blit_image(x, y, (const unsigned char *)s, slen);
		return 0;
	}
	if (name[0] == 't' && name[1] == 'i') {			/* timer */
		/* TI 的 timer.start(period) 是**秒**（0.2 / 0.6），我们按毫秒计时 */
		g_timer_ms = n > 0 ? (int)(a[0] * 1000.0) : 0;
		g_timer_last = nb_millis();
		return 0;
	}
	return 0;
}

/* ---- nblua 模块（按序号调用） ---- */
static nb_lib g_lua_lib;
static nblua *(*p_lua_open)(const nblua_mem *, unsigned);
static int (*p_lua_run)(nblua *, const char *, const char *);
static const char *(*p_lua_err)(nblua *);
static void (*p_lua_setout)(void (*)(const char *, size_t));
static void (*p_lua_sethost)(nblua_host_fn);

/* 进度写到屏幕最下面一行（调试用；出问题一眼看到停在哪） */
static void status(const char *msg)
{
	nb_fill(0, 224, 320, 16, NB_WHITE);
	nb_text(2, 226, msg, NB_BLACK);
	nb_present();
}

/* ---- 跑一段 Lua ---- */
static nblua *g_L;

static int run_file(const char *path)
{
	void *f = nb_open(path, "rb");
	int sz, got;
	char *buf;

	if (!f)
		return -1;
	sz = nb_size(f);
	if (sz <= 0) { nb_close(f); return -1; }
	buf = (char *)nb_alloc((uint32_t)sz + 1);
	if (!buf) { nb_close(f); return -1; }
	got = nb_read(f, buf, sz);
	nb_close(f);
	buf[got] = 0;
	{
		int rc = p_lua_run(g_L, buf, path);

		if (rc != 0) {
			char m[120];

			m[0] = 0;
			sapp(m, sizeof m, "ERR ");
			sapp(m, sizeof m, path);
			sapp(m, sizeof m, " rc=");
			{
				char b[8];
				int v = rc, i = 0, j = 0;

				if (v < 0) { b[i++] = '-'; v = -v; }
				{ char t[8]; int n = 0; if (!v) t[n++] = '0';
				  while (v) { t[n++] = (char)('0' + v % 10); v /= 10; }
				  while (n) b[i++] = t[--n]; }
				b[i] = 0;
				(void)j;
				sapp(m, sizeof m, b);
			}
			status(m);
			nb_logf("sgs: %s -> rc=%d %s", path, rc, p_lua_err(g_L));
		} else {
			status(path);
		}
		nb_free(buf);
		return rc;
	}
}

static void run_snip(const char *code)
{
	int rc = p_lua_run(g_L, code, "=snip");

	if (rc != 0)
		nb_logf("sgs: %s -> rc=%d %s", code, rc, p_lua_err(g_L));
}

static const char *const GAME[] = {
	"sprite.lua", "build.lua",
	"ai_skills_jin.lua", "ai_skills_qun.lua", "ai_skills_shen.lua",
	"ai_skills_shu.lua", "ai_skills_wei.lua", "ai_skills_wu.lua",
	"ai_cards.lua", "ai_gamerun.lua", "character.lua",
	"skills_gamerun.lua", "skills_jin.lua", "skills_qun.lua",
	"skills_shen.lua", "skills_shu.lua", "skills_wei.lua", "skills_wu.lua",
	"cards.lua", "run.lua", "ui.lua",
};

void nb_main(void)
{
	nblua_mem mem;
	int i;

	/* 先把离屏帧缓冲拿定：nb_fb() 第一次调用会建 grob 并把它设成绘制目标。
	 * 不先调它，之前的绘制就落在"屏幕"目标上，nb_present() 一推就被盖掉。 */
	(void)nb_fb();

	mem.alloc = (nblua_alloc_fn)nb_alloc;
	mem.free = (nblua_free_fn)nb_free;
	mem.realloc = (nblua_realloc_fn)my_realloc;

	/* nbfont（可选：没有字体就只画方块） */
	if (nb_lib_open_req(&g_nf, "nbfont.nbl", NBL_VER(1, 0)) == NB_LIB_OK) {
		p_nf_bind = (int (*)(const nbfont_host *))nb_lib_entry(&g_nf, 1);
		p_nf_open = (void *(*)(const char *, unsigned, unsigned, int, int *))
			    nb_lib_entry(&g_nf, 2);
		p_nf_close = (int (*)(void *))nb_lib_entry(&g_nf, 3);
		p_nf_measure = (int (*)(void *, const char *))nb_lib_entry(&g_nf, 5);
		p_nf_draw = (int (*)(void *, int, int, const char *, unsigned,
				     const nbfont_fb *, int))nb_lib_entry(&g_nf, 6);
		if (p_nf_bind && p_nf_bind(&g_nfhost) == 0)
			g_font_ok = 1;
	}

	if (nb_lib_open_req(&g_lua_lib, "nblua.nbl", NBL_VER(1, 3)) != NB_LIB_OK) {
		nb_text(6, 6, "nblua.nbl 打不开（要 1.3）", NB_RED);
		nb_present();
		nb_delay(5000);
		return;
	}
	p_lua_open = (nblua *(*)(const nblua_mem *, unsigned))nb_lib_entry(&g_lua_lib, 0);
	p_lua_run = (int (*)(nblua *, const char *, const char *))nb_lib_entry(&g_lua_lib, 2);
	p_lua_err = (const char *(*)(nblua *))nb_lib_entry(&g_lua_lib, 3);
	p_lua_setout = (void (*)(void (*)(const char *, size_t)))nb_lib_entry(&g_lua_lib, 5);
	p_lua_sethost = (void (*)(nblua_host_fn))nb_lib_entry(&g_lua_lib, 7);
	if (!p_lua_open || !p_lua_run || !p_lua_sethost) {
		nb_text(6, 6, "nblua 入口表不全", NB_RED);
		nb_present();
		nb_delay(5000);
		return;
	}
	g_L = p_lua_open(&mem, 1500u * 1024u);
	if (!g_L) {
		nb_text(6, 6, "nblua open failed", NB_RED);
		nb_present();
		nb_delay(5000);
		return;
	}
	p_lua_sethost(host_cb);
	if (p_lua_setout)
		p_lua_setout(0);

	run_file("ti_shim.lua");
	for (i = 0; i < (int)(sizeof GAME / sizeof GAME[0]); i++) {
		char path[64];
		const char *g = "game/";
		int k = 0;

		while (g[k]) { path[k] = g[k]; k++; }
		{
			const char *n2 = GAME[i];
			int j = 0;

			while (n2[j]) path[k++] = n2[j++];
			path[k] = 0;
		}
		run_file(path);
	}
	run_snip("if on.construction then on.construction() end");
	/* 模拟器里没有输入钩子：放一个 auto.txt（Lua 片段）就当"用户按键" */
	{
		void *af = nb_open("auto.txt", "rb");

		if (af) {
			int asz = nb_size(af);

			if (asz > 0) {
				char *ab = (char *)nb_alloc((uint32_t)asz + 1);

				if (ab) {
					int got = nb_read(af, ab, asz);

					ab[got] = 0;
					run_snip(ab);
					g_auto = 1;
					nb_free(ab);
				}
			}
			nb_close(af);
		}
	}

	for (;;) {
		nb_poll();
		/* 按键 -> on.* */
		{
			int nk = nb_key_count(), k;

			for (k = 0; k < nk; k++) {
				int c = nb_key_at(k);

				switch (c) {
				case 0x01: run_snip("if on.escapeKey then on.escapeKey() end"); break;
				case 0x02: run_snip("if on.arrowKey then on.arrowKey('left') end"); break;
				case 0x04: run_snip("if on.arrowKey then on.arrowKey('right') end"); break;
				case 0x03: run_snip("if on.arrowKey then on.arrowKey('up') end"); break;
				case 0x05: run_snip("if on.arrowKey then on.arrowKey('down') end"); break;
				case 0x0D: run_snip("if on.enterKey then on.enterKey() end"); break;
				case 0x09: run_snip("if on.tabKey then on.tabKey() end"); break;
				case 0x93: run_snip("if on.contextMenu then on.contextMenu() end"); break;
				default:
					if (c >= 0x20 && c < 0x7F && c != '\'') {
						char s2[64];
						char ch[2];

						/* 只传能当字符的：数字和字母 */
						ch[0] = (char)c;
						ch[1] = 0;
						s2[0] = 0;
						sapp(s2, sizeof s2,
						     "if on.charIn then on.charIn('");
						sapp(s2, sizeof s2, ch);
						sapp(s2, sizeof s2, "') end");
						run_snip(s2);
					}
					break;
				}
			}
			/* 触摸 */
			{
				int nt = nb_touch_count(), t;

				for (t = 0; t < nt; t++) {
					int tx = 0, ty = 0, kind = 0;
					char s2[64];

					if (!nb_touch_at(t, &tx, &ty, &kind))
						continue;
					s2[0] = 0;
					sapp(s2, sizeof s2,
					     "if on.mouseDown then on.mouseDown(0,0) end");
					(void)s2;
				}
			}
		}
		/* 自动脚本（模拟器里没有输入钩子时的按键注入） */
		if (g_auto && nb_millis() - g_auto_last >= 700) {
			g_auto_last = nb_millis();
			run_snip("if __auto then __auto() end");
		}
		/* 定时器 */
		if (g_timer_ms > 0 && nb_millis() - g_timer_last >= (uint32_t)g_timer_ms) {
			g_timer_last = nb_millis();
			run_snip("if on.timer then on.timer() end");
		}
		/* 重画 */
		if (g_dirty) {
			g_dirty = 0;
			nb_fill(0, 0, nb_screen_w(), nb_screen_h(), 0xFFFFFFFFu);	/* nbapp 的 NB_WHITE 没 alpha */
			run_snip("if on.paint then on.paint(gc) end");
			nb_present();
		}
		nb_delay(8);
	}
}
