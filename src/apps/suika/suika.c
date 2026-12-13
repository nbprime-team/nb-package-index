/* suika -- 水果合成（旧版 legacy/suika 的 nbapp 迁移）。
 *
 * 规则与原版一致：左右移动、落下一个水果；两个同级水果相碰合成上一级，
 * 超过第 9 级得 100 分。容器是底部的一个矩形，水果有重力与堆叠。
 *
 * 与旧版的差别只在系统层：旧版自己装钩子 + 自带 Unifont 位图，这里用
 * nbapp 的帧缓冲/按键/退出（Esc 或 ON）。物理与颜色表保持不变。
 */
#include <nbapp.h>

#define NF      9
#define MAXF    40
#define BOX_L   40
#define BOX_R   280
#define BOX_BOT 226
#define LIMIT_MS 600000

static const int  radius[NF] = { 8, 11, 14, 18, 22, 27, 32, 38, 44 };
static const int  value[NF]  = { 1, 3, 6, 10, 15, 21, 28, 36, 45 };
static const nb_color colour[NF] = {
    0xFF4F81, 0xFF6B5A, 0x7D45D8, 0xFFA62B, 0xE83B30,
    0xFFC845, 0x8CC63E, 0x9B5B2C, 0xFFD94A
};

typedef struct { int on, type, x, y, vx, vy; } fruit;   /* x/y 为像素 */
static fruit f[MAXF];
static int score, cur_type, cur_x, game_over, drop_lock, frames;
static nb_color *fb;
static unsigned rng = 0x4D455247u;

static unsigned rnd(void) { rng = rng * 1103515245u + 12345u; return (rng >> 16) & 0x7FFF; }

static void disc(int cx, int cy, int r, nb_color c)
{
    int y, x, r2 = r * r;
    for (y = -r; y <= r; ++y) {
        int yy = cy + y;
        if ((unsigned)yy >= 240u) continue;
        for (x = -r; x <= r; ++x) {
            int xx = cx + x;
            if ((unsigned)xx >= 320u) continue;
            if (x * x + y * y <= r2) fb[yy * 320 + xx] = c;
        }
    }
}

static void spawn(void)
{
    int i;
    for (i = 0; i < MAXF; ++i)
        if (!f[i].on) {
            f[i].on = 1; f[i].type = cur_type; f[i].x = cur_x;
            f[i].y = 40; f[i].vx = 0; f[i].vy = 30;
            return;
        }
}

static void merge(int a, int b)
{
    int t = f[a].type, x = (f[a].x + f[b].x) / 2, y = (f[a].y + f[b].y) / 2, i;
    f[a].on = f[b].on = 0;
    score += value[t];
    if (t >= NF - 1) { score += 100; return; }
    for (i = 0; i < MAXF; ++i)
        if (!f[i].on) {
            f[i].on = 1; f[i].type = t + 1; f[i].x = x; f[i].y = y;
            f[i].vx = 0; f[i].vy = -20;
            return;
        }
}

static void step(void)
{
    int i, j;
    for (i = 0; i < MAXF; ++i) {
        if (!f[i].on) continue;
        f[i].vy += 6;
        f[i].y += f[i].vy / 8;
        f[i].x += f[i].vx / 8;
        if (f[i].vx) f[i].vx = f[i].vx * 7 / 8;
        if (f[i].x < BOX_L + radius[f[i].type]) { f[i].x = BOX_L + radius[f[i].type]; f[i].vx = -f[i].vx / 2; }
        if (f[i].x > BOX_R - radius[f[i].type]) { f[i].x = BOX_R - radius[f[i].type]; f[i].vx = -f[i].vx / 2; }
        if (f[i].y > BOX_BOT - radius[f[i].type]) {
            f[i].y = BOX_BOT - radius[f[i].type];
            f[i].vy = -f[i].vy / 3;
            if (f[i].vy > -8) f[i].vy = 0;
        }
        for (j = i + 1; j < MAXF; ++j) {
            int dx, dy, rr;
            if (!f[j].on) continue;
            dx = f[i].x - f[j].x; dy = f[i].y - f[j].y;
            rr = radius[f[i].type] + radius[f[j].type];
            if (dx * dx + dy * dy < rr * rr) {
                if (f[i].type == f[j].type) { merge(i, j); break; }
            }
        }
    }
    /* 堆到顶 = 结束 */
    for (i = 0; i < MAXF; ++i)
        if (f[i].on && f[i].y - radius[f[i].type] < 28 && f[i].vy == 0) game_over = 1;
}

static void draw(void)
{
    int k, i;
    for (k = 0; k < 320 * 240; ++k) fb[k] = 0x14181F;
    /* 容器 */
    nb_fill(BOX_L, 28, BOX_R - BOX_L, 2, 0x3A4350);
    nb_fill(BOX_L, 28, 2, BOX_BOT - 28, 0x3A4350);
    nb_fill(BOX_R - 2, 28, 2, BOX_BOT - 28, 0x3A4350);
    nb_fill(BOX_L, BOX_BOT - 2, BOX_R - BOX_L, 2, 0x3A4350);
    nb_printf_at(4, 4, 0xFFFFFF, "SCORE %d", score);
    nb_printf_at(200, 4, 0x8B949E, "left/right");
    for (i = 0; i < MAXF; ++i)
        if (f[i].on) disc(f[i].x, f[i].y, radius[f[i].type], colour[f[i].type]);
    /* 待落水果 */
    if (!game_over) disc(cur_x, 16, radius[cur_type], colour[cur_type]);
    /* HUD 必须画在 present 之前：present 之后画的会留在缓冲里，
     * 下一帧一清屏就没了（之前 SCORE 完全不显示就是这个原因）。 */

    if (game_over) {
        nb_fill(60, 96, 200, 44, 0x000000);
        nb_frame(60, 96, 200, 44, 0xFFFFFF);
        nb_text(78, 104, "GAME OVER", NB_WHITE);
        nb_printf_at(78, 122, 0xFFFFD94A, "score %d", score);
    }
    nb_present();
}

void nb_main(void)
{
    fb = (nb_color *)nb_fb();
    if (!fb) { nb_cls(NB_RED); nb_text(8, 8, "no framebuffer", NB_WHITE); nb_delay(2000); return; }
    cur_type = 1; cur_x = 160;
    for (;;) {
        int k = nb_key();
        if (k != NB_KEY_NONE) {
            if (NB_KEY_IS_EXIT(k)) break;
            if (k == NB_KEY_LEFT)  cur_x -= 12;
            if (k == NB_KEY_RIGHT) cur_x += 12;
            if (k == NB_KEY_SPACE || k == NB_KEY_ENTER) {
                if (game_over) { int i; for (i = 0; i < MAXF; ++i) f[i].on = 0; score = 0; game_over = 0; cur_type = 1; }
                else if (!drop_lock) { spawn(); drop_lock = 8; cur_type = 1 + (int)(rnd() % 4); }
            }
        }
        {   int r = radius[cur_type];
            if (cur_x < BOX_L + r) cur_x = BOX_L + r;
            if (cur_x > BOX_R - r) cur_x = BOX_R - r;
        }
        if (drop_lock > 0) --drop_lock;
        step();
        draw();
        ++frames;
        if (nb_millis() > LIMIT_MS) break;
        nb_delay(20);
    }
}
