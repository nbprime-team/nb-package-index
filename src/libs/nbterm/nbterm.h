/* nbterm.h -- 终端（类 bash）的独立模块。
 *
 * 屏幕缓冲 + 命令行 + 内置命令（ls/cd/pwd/cat/echo/clear/help/exit）都在
 * 模块里；「怎么画」「怎么列目录」「怎么跑 lua/tcc/elf」由宿主回调给。
 * 入口按序号调用（toolchain/abi/nbterm.json）：
 *   0 nbterm_version  1 nbterm_bind  2 nbterm_reset  3 nbterm_set_dir
 *   4 nbterm_key      5 nbterm_exec  6 nbterm_draw   7 nbterm_cwd
 *   8 nbterm_prompt   9 nbterm_repl
 */
#ifndef NBTERM_H
#define NBTERM_H

#define NBTERM_ABI_MAJOR 1u
#define NBTERM_ABI_MINOR 0u
#define NBTERM_VER(maj, min) ((((unsigned)(maj)) << 16) | ((unsigned)(min) & 0xFFFFu))

/* 按键码：和宿主的 NB_KEY_* 同号（见 nb-code/src/nb_ui.h） */
#define NBT_KEY_CHAR		1
#define NBT_KEY_UP		2
#define NBT_KEY_DOWN		3
#define NBT_KEY_LEFT		4
#define NBT_KEY_RIGHT		5
#define NBT_KEY_PGUP		8
#define NBT_KEY_PGDN		9
#define NBT_KEY_ENTER		10
#define NBT_KEY_BACKSPACE	11
#define NBT_KEY_TAB		13
#define NBT_KEY_ESC		14
#define NBT_KEY_ON		23

#define NBTERM_HOST_ABI 1u

typedef struct nbterm_host {
	unsigned abi;
	void *ctx;

	/* 画：像素坐标；text 的 y 是行顶，字高 16 */
	void (*fill)(void *ctx, int x, int y, int w, int h, unsigned colour);
	void (*text)(void *ctx, int x, int y, const char *utf8, unsigned colour);
	int  (*text_w)(void *ctx, const char *utf8);

	/* 文件：list 把目录列表写成文本（一行一条），slurp 读整个文件 */
	int   (*list)(void *ctx, const char *path, char *out, unsigned cap);
	char *(*slurp)(void *ctx, const char *path, int *len);
	void  (*release)(void *ctx, void *p);

	/* 三条「跑」的钩子：lua / tcc / run(elf) */
	int  (*lua)(void *ctx, const char *src, int is_expr, char *out, unsigned cap);
	void (*lua_close)(void *ctx);
	int  (*tcc)(void *ctx, const char *src, const char *out,
		    const char *entry, char *msg, unsigned cap);
	void (*tcc_close)(void *ctx);
	int  (*elf)(void *ctx, const char *path, char *out, unsigned cap);

	/* 用户敲了 exit / esc：请宿主离开终端页 */
	void (*leave)(void *ctx);
} nbterm_host;

unsigned nbterm_version(void);
int  nbterm_bind(const nbterm_host *host);
void nbterm_reset(void);			/* 清屏、回到初始状态 */
void nbterm_set_dir(const char *path);		/* 设 cwd（也会打第一句欢迎） */
void nbterm_key(int what, int ch);
void nbterm_exec(const char *cmd);		/* 像用户敲的那样跑一行 */
void nbterm_draw(int x, int y, int w, int h, unsigned fg, unsigned bg);
const char *nbterm_cwd(void);
const char *nbterm_prompt(void);		/* "> " 或 "lua> " */
int  nbterm_repl(void);				/* 1 = 在 Lua REPL 里 */

#endif /* NBTERM_H */
