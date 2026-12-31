/* nbterm.c -- 终端（类 bash）模块：屏幕缓冲 + 命令行 + 内置命令。
 *
 * 不分配内存、不碰文件、不画屏：一切经过 nbterm_host 的回调。命令：
 *   help ls cd pwd cat echo clear exit
 *   lua [file] | lua -e <code> | lua     （宿主跑 Lua）
 *   tcc <file.c> [out.elf] [entry]       （宿主编译）
 *   run <file.elf>                       （宿主跑 ELF）
 */
#include "nbterm.h"

#define TERM_LINES	96
#define TERM_COLS	128
#define TERM_INPUT	96
#define TERM_FRAMES	40		/* 一行 = 320 px / 8 = 40 个半格 */
#define PATH_MAX	256

static const nbterm_host *g_h;
static char tl[TERM_LINES][TERM_COLS];
static int  tn, tcol, tscroll;
static char in[TERM_INPUT];
static int  inn;
static char cwd[PATH_MAX];
static int  inited;
static int  lua_repl;

/* ---- 本模块自己的字符串小工具（模块里没有 libc） ---- */
static int t_strlen(const char *s) { int n = 0; while (s && s[n]) ++n; return n; }

static int t_strcmp(const char *a, const char *b)
{
	while (*a && *a == *b) { ++a; ++b; }
	return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static void t_copy(char *d, int cap, const char *s)
{
	int i = 0;
	if (!cap) return;
	while (s && s[i] && i < cap - 1) { d[i] = s[i]; ++i; }
	d[i] = 0;
}

static void t_append(char *d, int cap, const char *s)
{
	int n = t_strlen(d), i = 0;
	while (s && s[i] && n < cap - 1) d[n++] = s[i++];
	d[n] = 0;
}

static void t_fmt_int(char *o, int cap, int v)
{
	char b[16];
	int n = 0, i = 0;
	if (v < 0) { if (i < cap - 1) o[i++] = '-'; v = -v; }
	if (!v) b[n++] = '0';
	while (v > 0) { b[n++] = (char)('0' + v % 10); v /= 10; }
	while (n > 0 && i < cap - 1) o[i++] = b[--n];
	o[i] = 0;
}

/* ---- 屏幕缓冲 ---- */
static void term_nl(void)
{
	int i, j;

	if (tn >= TERM_LINES) {
		for (i = 0; i < TERM_LINES - 1; ++i)
			for (j = 0; j < TERM_COLS; ++j)
				tl[i][j] = tl[i + 1][j];
		tn = TERM_LINES - 1;
	}
	tl[tn][0] = 0;
	tn++;
	tcol = 0;
	tscroll = 0;
}

static void term_putc(const char *ch, int nb)
{
	int w = (nb == 1) ? 1 : 2;
	int len = t_strlen(tl[tn - 1]);

	if (tcol + w > TERM_FRAMES)
		term_nl();
	if (len + nb < TERM_COLS) {
		int i;
		for (i = 0; i < nb; i++) tl[tn - 1][len + i] = ch[i];
		tl[tn - 1][len + nb] = 0;
	}
	tcol += w;
}

static void term_puts(const char *s)
{
	if (!s) return;
	if (tn == 0) term_nl();
	while (*s) {
		unsigned char c = (unsigned char)*s;
		int nb = 1;
		if (c == '\n') { term_nl(); s++; continue; }
		if (c == '\r') { s++; continue; }
		if (c == '\t') { term_putc(" ", 1); s++; continue; }
		if (c >= 0x80) nb = (c < 0xE0) ? 2 : ((c < 0xF0) ? 3 : 4);
		term_putc(s, nb);
		s += nb;
	}
}

static void term_num(int v)
{
	char b[16];
	t_fmt_int(b, sizeof b, v);
	term_puts(b);
}

/* ---- 命令行 ---- */
static int term_word(char **p, char *out, int cap)
{
	char *s = *p;
	int i = 0;

	while (*s == ' ' || *s == '\t') s++;
	if (!*s) { *p = s; return 0; }
	while (*s && *s != ' ' && *s != '\t') {
		if (i < cap - 1) out[i++] = *s;
		s++;
	}
	out[i] = 0;
	*p = s;
	return 1;
}

static void term_lower(char *s)
{
	for (; *s; s++)
		if (*s >= 'A' && *s <= 'Z') *s = (char)(*s - 'A' + 'a');
}

static int term_join(char *out, int cap, const char *a, const char *b)
{
	int n = 0;
	if (a && a[0]) {
		while (a[n] && n < cap - 1) { out[n] = a[n]; n++; }
		if (n > 0 && out[n - 1] != '\\' && out[n - 1] != '/') out[n++] = '\\';
	}
	if (b) {
		int i = 0;
		while (b[i] && n < cap - 1) out[n++] = b[i++];
	}
	out[n] = 0;
	return n;
}

static const char *term_prompt(void)
{
	return lua_repl ? "lua> " : "> ";
}

static void term_enter_lua_repl(void)
{
	lua_repl = 1;
	term_puts("Lua REPL（空行或 exit 离开）\n");
}

static void term_run(char *line)
{
	char cmd[32], a1[PATH_MAX], a2[PATH_MAX], a3[64];
	char *p = line;
	char out[1024];
	int rc;

	if (lua_repl) {
		if (!line[0] || t_strcmp(line, "exit") == 0 ||
		    t_strcmp(line, "quit") == 0) {
			lua_repl = 0;
			if (g_h->lua_close) g_h->lua_close(g_h->ctx);
			return;
		}
		rc = g_h->lua ? g_h->lua(g_h->ctx, line, 1, out, sizeof out) : -1;
		term_puts(out);
		term_puts("\n");
		return;
	}
	if (!term_word(&p, cmd, sizeof cmd)) return;
	term_lower(cmd);

	if (t_strcmp(cmd, "help") == 0) {
		term_puts("命令: help ls cd pwd cat echo clear lua tcc run exit\n");
		term_puts("  lua [file] | lua -e <code> | lua   (Lua 5.4)\n");
		term_puts("  tcc <file.c> [out.elf] [entry]     (nbtcc 编译)\n");
		term_puts("  run <file.elf>                     (跑 TCC 产物)\n");
		return;
	}
	if (t_strcmp(cmd, "clear") == 0) { tn = 0; tcol = 0; tscroll = 0; return; }
	if (t_strcmp(cmd, "exit") == 0 || t_strcmp(cmd, "quit") == 0) {
		if (g_h->leave) g_h->leave(g_h->ctx);
		return;
	}
	if (t_strcmp(cmd, "pwd") == 0) { term_puts(cwd); term_puts("\n"); return; }
	if (t_strcmp(cmd, "echo") == 0) {
		while (*p == ' ' || *p == '\t') p++;
		term_puts(p); term_puts("\n");
		return;
	}
	if (t_strcmp(cmd, "ls") == 0 || t_strcmp(cmd, "ll") == 0) {
		char path[PATH_MAX];
		int n;
		if (term_word(&p, a1, sizeof a1))
			term_join(path, sizeof path, (a1[0] == '\\' || a1[0] == '/' ||
				  (a1[0] && a1[1] == ':')) ? "" : cwd, a1);
		else
			t_copy(path, sizeof path, cwd);
		n = g_h->list ? g_h->list(g_h->ctx, path, out, sizeof out) : -1;
		if (n < 0) term_puts("ls: 打不开目录\n");
		else term_puts(out);
		return;
	}
	if (t_strcmp(cmd, "cd") == 0) {
		char path[PATH_MAX];
		if (!term_word(&p, a1, sizeof a1)) { term_puts(cwd); term_puts("\n"); return; }
		if (t_strcmp(a1, "..") == 0) {
			int i, cut = -1;
			t_copy(path, sizeof path, cwd);
			for (i = 0; path[i]; i++) if (path[i] == '\\') cut = i;
			if (cut > 0) path[cut] = 0;
		} else if (a1[0] == '\\' || (a1[0] && a1[1] == ':')) {
			t_copy(path, sizeof path, a1);
		} else {
			term_join(path, sizeof path, cwd, a1);
		}
		if ((g_h->list ? g_h->list(g_h->ctx, path, out, sizeof out) : -1) < 0) {
			term_puts("cd: 没有这个目录: ");
			term_puts(path);
			term_puts("\n");
			return;
		}
		t_copy(cwd, sizeof cwd, path);
		return;
	}
	if (t_strcmp(cmd, "cat") == 0) {
		char path[PATH_MAX];
		int len = 0;
		char *t;
		if (!term_word(&p, a1, sizeof a1)) { term_puts("用法: cat <file>\n"); return; }
		term_join(path, sizeof path, (a1[0] == '\\' || (a1[0] && a1[1] == ':'))
			  ? "" : cwd, a1);
		t = g_h->slurp ? g_h->slurp(g_h->ctx, path, &len) : 0;
		if (!t) {
			term_puts("cat: 打不开 ");
			term_puts(path);
			term_puts("\n");
			return;
		}
		if (len > 1500) len = 1500;
		{
			char tmp[1501];
			int i;
			for (i = 0; i < len; i++) tmp[i] = t[i];
			tmp[len] = 0;
			term_puts(tmp);
		}
		if (g_h->release) g_h->release(g_h->ctx, t);
		return;
	}
	if (t_strcmp(cmd, "lua") == 0) {
		if (!term_word(&p, a1, sizeof a1)) { term_enter_lua_repl(); return; }
		if (t_strcmp(a1, "-e") == 0) {
			while (*p == ' ' || *p == '\t') p++;
			rc = g_h->lua ? g_h->lua(g_h->ctx, p, 0, out, sizeof out) : -1;
			term_puts(out);
			term_puts("\n");
			if (g_h->lua_close) g_h->lua_close(g_h->ctx);
			if (rc != 0) { term_puts("lua rc="); term_num(rc); term_puts("\n"); }
			return;
		}
		{
			char path[PATH_MAX];
			int len = 0;
			char *src;
			term_join(path, sizeof path, (a1[0] == '\\' ||
				  (a1[0] && a1[1] == ':')) ? "" : cwd, a1);
			src = g_h->slurp ? g_h->slurp(g_h->ctx, path, &len) : 0;
			if (!src) {
				term_puts("lua: 打不开 ");
				term_puts(path);
				term_puts("\n");
				return;
			}
			rc = g_h->lua ? g_h->lua(g_h->ctx, src, 0, out, sizeof out) : -1;
			if (g_h->release) g_h->release(g_h->ctx, src);
			if (g_h->lua_close) g_h->lua_close(g_h->ctx);
			term_puts(out);
			term_puts("\n");
			if (rc != 0) { term_puts("lua rc="); term_num(rc); term_puts("\n"); }
		}
		return;
	}
	if (t_strcmp(cmd, "tcc") == 0) {
		char path[PATH_MAX], opath[PATH_MAX];
		const char *entry = "hp_entry";
		int n;
		if (!term_word(&p, a1, sizeof a1)) {
			term_puts("用法: tcc <file.c> [out.elf] [entry]\n");
			return;
		}
		term_join(path, sizeof path, (a1[0] == '\\' || (a1[0] && a1[1] == ':'))
			  ? "" : cwd, a1);
		if (term_word(&p, a2, sizeof a2)) {
			term_join(opath, sizeof opath,
				  (a2[0] == '\\' || (a2[0] && a2[1] == ':')) ? "" : cwd, a2);
			if (term_word(&p, a3, sizeof a3)) entry = a3;
		} else {
			t_copy(opath, sizeof opath, path);
			n = t_strlen(opath);
			while (n > 0 && opath[n - 1] != '.') n--;
			if (n > 0) t_copy(opath + n - 1, 8, ".elf");
			else t_append(opath, sizeof opath, ".elf");
		}
		rc = g_h->tcc ? g_h->tcc(g_h->ctx, path, opath, entry, out, sizeof out) : -1;
		if (g_h->tcc_close) g_h->tcc_close(g_h->ctx);
		term_puts(out);
		if (rc == 0) { term_puts("ok: "); term_puts(opath); term_puts("\n"); }
		else { term_puts("tcc rc="); term_num(rc); term_puts("\n"); }
		return;
	}
	if (t_strcmp(cmd, "run") == 0) {
		char path[PATH_MAX];
		if (!term_word(&p, a1, sizeof a1)) { term_puts("用法: run <file.elf>\n"); return; }
		term_join(path, sizeof path, (a1[0] == '\\' || (a1[0] && a1[1] == ':'))
			  ? "" : cwd, a1);
		rc = g_h->elf ? g_h->elf(g_h->ctx, path, out, sizeof out) : -1;
		term_puts(out);
		term_puts("\n");
		if (rc != 0) { term_puts("run rc="); term_num(rc); term_puts("\n"); }
		return;
	}
	term_puts("未知命令: ");
	term_puts(cmd);
	term_puts("  (help)\n");
}

/* ---- 入口 ---- */

unsigned nbterm_version(void)
{
	return NBTERM_VER(NBTERM_ABI_MAJOR, NBTERM_ABI_MINOR);
}

int nbterm_bind(const nbterm_host *host)
{
	if (!host || host->abi != NBTERM_HOST_ABI) return -1;
	g_h = host;
	return 0;
}

void nbterm_reset(void)
{
	tn = tcol = tscroll = 0;
	inn = 0;
	in[0] = 0;
	lua_repl = 0;
	inited = 0;
	cwd[0] = 0;
}

void nbterm_set_dir(const char *path)
{
	if (path && path[0]) t_copy(cwd, sizeof cwd, path);
	if (!inited) {
		inited = 1;
		term_puts("nbterm  (help 看命令，esc 回去)\n");
	}
}

void nbterm_key(int what, int ch)
{
	switch (what) {
	case NBT_KEY_CHAR:
		if (inn < TERM_INPUT - 1 && ch) {
			in[inn++] = (char)ch;
			in[inn] = 0;
		}
		break;
	case NBT_KEY_BACKSPACE:
		if (inn > 0) { inn--; in[inn] = 0; }
		break;
	case NBT_KEY_ENTER:
	{
		char line[TERM_INPUT];
		t_copy(line, sizeof line, in);
		inn = 0;
		in[0] = 0;
		term_puts(term_prompt());
		term_puts(line);
		term_puts("\n");
		term_run(line);
		break;
	}
	case NBT_KEY_ESC:
		if (lua_repl) {
			lua_repl = 0;
			if (g_h->lua_close) g_h->lua_close(g_h->ctx);
		} else if (g_h->leave) {
			g_h->leave(g_h->ctx);
		}
		break;
	case NBT_KEY_PGUP:
		tscroll += 8;
		if (tscroll > tn) tscroll = tn;
		break;
	case NBT_KEY_PGDN:
		tscroll -= 8;
		if (tscroll < 0) tscroll = 0;
		break;
	default:
		break;
	}
}

void nbterm_exec(const char *cmd)
{
	char line[TERM_INPUT];

	if (!cmd || !cmd[0]) return;
	term_puts(term_prompt());
	term_puts(cmd);
	term_puts("\n");
	t_copy(line, sizeof line, cmd);
	term_run(line);
}

void nbterm_draw(int x, int y, int w, int h, unsigned fg, unsigned bg)
{
	int vis = h / 16;
	int last = tn - tscroll;
	int first, i;
	char buf[TERM_INPUT + 32];

	if (vis < 1) return;
	if (last > tn) last = tn;
	if (last < 0) last = 0;
	first = last - (vis - 1);
	if (first < 0) first = 0;

	if (g_h->fill) g_h->fill(g_h->ctx, x, y, w, h, bg);
	for (i = 0; i < vis - 1; i++) {
		int li = first + i;
		if (li < last && g_h->text)
			g_h->text(g_h->ctx, x + 2, y + i * 16, tl[li], fg);
	}
	/* 命令行：提示符 + 已输入 */
	t_copy(buf, sizeof buf, term_prompt());
	t_append(buf, sizeof buf, in);
	if (g_h->text) g_h->text(g_h->ctx, x + 2, y + h - 16, buf, fg);
	if (g_h->fill) {
		int wpx = g_h->text_w ? g_h->text_w(g_h->ctx, buf) : 0;
		g_h->fill(g_h->ctx, x + 2 + wpx, y + h - 16, 7, 15, fg);
	}
}

const char *nbterm_cwd(void) { return cwd; }
const char *nbterm_prompt(void) { return term_prompt(); }
int nbterm_repl(void) { return lua_repl; }
