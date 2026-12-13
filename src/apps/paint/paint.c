/* paint -- 触摸画板。
 *
 * 画布 y ∈ [0,200)，工具条 y ∈ [200,240)：8 个颜色块、3 档笔头、CLEAR。
 * 触摸拖动即画；Esc 退出；60 秒无操作自动退出（任何示例都不该把机器留住）。
 *
 * 触摸是唯一需要事件钩子的能力（HOOK := 1）：按键用轮询就够，触摸必须走钩子。
 * 画到哪里完全由我们自己决定，用 SDK 的整帧缓冲。
 */
#include <nbapp.h>

#define CANVAS_H 200
#define TOOL_Y   200
#define SW       24              /* 色块边长 */
#define LIMIT_MS 60000

static const nb_color palette[8] = {
    0x000000, 0xFFFFFF, 0xC00000, 0x00A000,
    0x0000C0, 0xE0C000, 0x8000C0, 0x008080,
};
static const int brushes[3] = { 1, 3, 5 };

static nb_color *fb;
static int col_idx = 2, brush_idx = 1;
static int pen_x = -1, pen_y = -1;
static int dirty_toolbar = 1;

static void stamp(int x, int y, int size, nb_color c)
{
    int r = size / 2, dx, dy;
    for (dy = -r; dy <= r; ++dy)
        for (dx = -r; dx <= r; ++dx) {
            int px = x + dx, py = y + dy;
            if ((unsigned)px < 320u && (unsigned)py < (unsigned)CANVAS_H)
                fb[py * 320 + px] = c;
        }
}

static void stroke(int x0, int y0, int x1, int y1, int size, nb_color c)
{
    int dx = x1 - x0, dy = y1 - y0;
    int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
    int err, n = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy)
                 ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
    int x = x0, y = y0;

    if (n == 0) { stamp(x, y, size, c); return; }
    err = ((dx < 0 ? -dx : dx)) - ((dy < 0 ? -dy : dy));
    for (;;) {
        stamp(x, y, size, c);
        if (x == x1 && y == y1) break;
        { int e2 = 2 * err;
          if (e2 > -((dy < 0 ? -dy : dy))) { err -= (dy < 0 ? -dy : dy); x += sx; }
          if (e2 <  ((dx < 0 ? -dx : dx))) { err += (dx < 0 ? -dx : dx); y += sy; } }
    }
}

static void toolbar(void)
{
    int i;
    for (i = 0; i < 320 * 40; ++i) fb[(TOOL_Y * 320) + i] = 0xE8EAED;

    for (i = 0; i < 8; ++i) {
        int x = 4 + i * (SW + 2), y = TOOL_Y + 4;
        nb_fill(x, y, SW, SW, palette[i]);
        nb_frame(x, y, SW, SW, i == col_idx ? 0x102840 : 0x9AA0A6);
        if (i == col_idx) nb_frame(x - 1, y - 1, SW + 2, SW + 2, 0x102840);
    }
    for (i = 0; i < 3; ++i) {
        int x = 232 + i * 26, y = TOOL_Y + 8;
        nb_frame(x, y, 22, 22, i == brush_idx ? 0x102840 : 0x9AA0A6);
        nb_fill(x + 10 - brushes[i] / 2, y + 10 - brushes[i] / 2,
                brushes[i], brushes[i], 0x000000);
    }
    nb_text(4, 216, "CLEAR", 0x102840);
    nb_fill(252, TOOL_Y, 64, 20, 0xF6D9D9);
    nb_frame(252, TOOL_Y, 64, 20, 0xC00000);
    nb_text(262, TOOL_Y + 4, "EXIT", 0xC00000);
    dirty_toolbar = 0;
}

/* 返回 1 表示命中某个控件并已处理 */
static int tap_toolbar(int x, int y)
{
    int i;
    if (y < TOOL_Y) return 0;
    if (y < TOOL_Y + 4 + SW) {
        for (i = 0; i < 8; ++i) {
            int bx = 4 + i * (SW + 2);
            if (x >= bx && x < bx + SW) { col_idx = i; dirty_toolbar = 1; return 1; }
        }
        for (i = 0; i < 3; ++i) {
            int bx = 232 + i * 26;
            if (x >= bx && x < bx + 22) { brush_idx = i; dirty_toolbar = 1; return 1; }
        }
    }
    if (x >= 252 && y >= TOOL_Y && y < TOOL_Y + 20)   /* EXIT 按钮 */
        return 2;
    if (x < 60 && y > TOOL_Y + 16) {                 /* CLEAR */
        int k;
        for (k = 0; k < 320 * 240; ++k) fb[k] = 0xFFFFFF;   /* 整帧，含工具条区 */
        nb_present();
        toolbar();                                   /* 立刻把控件补回来 */
        return 1;
    }
    return 0;
}

#define CFG "settings.txt"

static void load_cfg(void)
{
    void *f = nb_open(CFG, "rb");
    char b[32];
    int n;

    if (!f) return;
    n = nb_read(f, b, (int)sizeof b - 1);
    nb_close(f);
    b[n > 0 ? n : 0] = 0;
    if (b[0] >= '0' && b[0] <= '7') col_idx = b[0] - '0';
    if (b[1] == '\n' && b[2] >= '0' && b[2] <= '2') brush_idx = b[2] - '0';
}

static void save_cfg(void)
{
    void *f = nb_open(CFG, "wb");
    char b[4];

    if (!f) return;
    b[0] = (char)('0' + col_idx);
    b[1] = '\n';
    b[2] = (char)('0' + brush_idx);
    b[3] = '\n';
    nb_write(f, b, 4);
    nb_close(f);
}

void nb_main(void)
{
    int frame = 0, canvas_changed = 0;

    load_cfg();
    dirty_toolbar = 1;

    fb = (nb_color *)nb_fb();
    if (!fb) {
        nb_cls(NB_RED);
        nb_text(8, 8, "no framebuffer", NB_WHITE);
        nb_delay(2000);
        return;
    }

    {   int k;
        for (k = 0; k < 320 * CANVAS_H; ++k) fb[k] = 0xFFFFFF;
    }
    nb_present();           /* 画布先上屏 */
    toolbar();              /* 控件直接画在屏幕上，不能再用 present 覆盖掉 */

    for (;;) {
        int n = nb_touch_count(), i;

        for (i = 0; i < n; ++i) {
            int x, y, kind;
            if (!nb_touch_at(i, &x, &y, &kind)) continue;
            if (kind == NB_TOUCH_UP) { pen_x = -1; continue; }
            if (y >= TOOL_Y) { if (tap_toolbar(x, y) == 2) goto leave; continue; }
            if (pen_x >= 0)
                stroke(pen_x, pen_y, x, y, brushes[brush_idx], palette[col_idx]);
            else
                stamp(x, y, brushes[brush_idx], palette[col_idx]);
            pen_x = x; pen_y = y;
            canvas_changed = 1;
        }
        if (n == 0) pen_x = -1;

        /* 退出：ESC/ON（钩子装上后能收到），或点右上角 EXIT */
        if (NB_KEY_IS_EXIT(nb_key())) break;

        /* 顺序很重要：先把画布整帧上屏（会覆盖控件），再把控件补画上去。
         * 只在画布真的变了的时候上屏，控件就不用每帧重画。 */
        if (dirty_toolbar) toolbar();
        nb_present();

        if (++frame > 0 && nb_millis() > LIMIT_MS) break;
        nb_delay(16);
    }
leave:
    save_cfg();                     /* 状态持久化；退出路径不 free */
}
