/* graph -- 函数绘图器：键盘 + 数学 + 坐标变换。
 *
 * 保留的是**业务逻辑**：软浮点三角函数、世界坐标<->像素映射、逐列采样绘制。
 * 去掉的是系统样板：入口点、装载器、钩子装配、LCD 结构体、事件解析、元数据。
 *
 * 操作：左/右平移，上/下缩放，Enter 切换函数，Esc 退出。
 */
#include <nbapp.h>

#define LCD_W 320
#define LCD_H 240
#define HUD_H 20
#define Q_LABEL_X (LCD_W - 22)

static void put_px(uint32_t *fb, int w, int h, int x, int y, uint32_t c)
{
    if ((unsigned)x < (unsigned)w && (unsigned)y < (unsigned)h)
        fb[(unsigned)y * (unsigned)w + (unsigned)x] = c;
}

#define PLOT_TOP HUD_H
#define MID_X (LCD_W / 2)                   /* 画面中心 x = 160 */
#define MID_Y (PLOT_TOP + (LCD_H - PLOT_TOP) / 2)   /* 画面中心 y = 128 */

#define C_BG    0xff0d1117u
#define C_GRID  0xff1b222cu
#define C_AXIS  0xff3b4252u
#define C_CURVE 0xff7ee787u
#define C_TEXT  0xffe6edf3u
#define C_ACC   0xffffc857u

/* ---- 视图状态（回调里改，主循环读取） ---- */
static volatile int   g_quit;
static volatile int   g_fn;                 /* 当前函数下标 */
static volatile int   g_dirty = 1;          /* 需要重画 */
static volatile float g_scale = 24.0f;      /* 每世界单位多少像素 */
static volatile float g_wx0;                /* 视图中心的世界 x */
static volatile float g_wy0;                /* 视图中心的世界 y */

static const char *const g_fn_names[] = { "sin(x)", "cos(x)", "x*x/4", "1/x" };
#define FN_COUNT ((int)(sizeof(g_fn_names) / sizeof(g_fn_names[0])))

/* ------------------------------------------------------------ 软浮点数学 ---- */

#define PI_F     3.14159265f
#define TWO_PI_F 6.28318531f

static float fsin(float x)
{
    float x2, x3, x5, x7;

    while (x >  PI_F) x -= TWO_PI_F;
    while (x < -PI_F) x += TWO_PI_F;
    x2 = x * x;
    x3 = x2 * x;
    x5 = x3 * x2;
    x7 = x5 * x2;
    return x - x3 / 6.0f + x5 / 120.0f - x7 / 5040.0f;
}

static float fcos(float x) { return fsin(x + PI_F / 2.0f); }

/* 返回 1 表示该点可用；0 表示奇点/无定义（曲线在此断开） */
static int eval(int idx, float x, float *out)
{
    switch (idx) {
    case 0: *out = fsin(x); break;
    case 1: *out = fcos(x); break;
    case 2: *out = x * x * 0.25f; break;             /* 缩小 4 倍，视野内更好看 */
    case 3:
        if (x > -0.02f && x < 0.02f) return 0;       /* 1/x 的奇点附近 */
        *out = 1.0f / x;
        break;
    default: *out = 0.0f; break;
    }
    /* 放大后数值可能很大，先挡住，避免 (int) 转换溢出 */
    if (*out > 1.0e6f || *out < -1.0e6f) return 0;
    return 1;
}

/* ---------------------------------------------------------------- 绘图 ---- */

static int world_to_sy(float wy)
{
    return MID_Y - (int)((wy - g_wy0) * g_scale);
}

static void hline(uint32_t *fb, int y, uint32_t c)
{
    int x;

    if (y < PLOT_TOP || y >= LCD_H) return;
    for (x = 0; x < LCD_W; ++x)
        put_px(fb, LCD_W, LCD_H, x, y, c);
}

static void vline(uint32_t *fb, int x, uint32_t c)
{
    int y;

    if (x < 0 || x >= LCD_W) return;
    for (y = PLOT_TOP; y < LCD_H; ++y)
        put_px(fb, LCD_W, LCD_H, x, y, c);
}

/* 世界整数格的网格线（太密就不画） */
static void draw_grid(uint32_t *fb)
{
    int i;

    if (g_scale < 12.0f) return;
    for (i = -64; i <= 64; ++i) {
        int gx = MID_X + (int)(((float)i - g_wx0) * g_scale);
        int gy = MID_Y - (int)(((float)i - g_wy0) * g_scale);

        if (i != 0) {                       /* 0 留给坐标轴 */
            vline(fb, gx, C_GRID);
            hline(fb, gy, C_GRID);
        }
    }
}

static void draw_axes(uint32_t *fb)
{
    vline(fb, MID_X + (int)((0.0f - g_wx0) * g_scale), C_AXIS);
    hline(fb, MID_Y - (int)((0.0f - g_wy0) * g_scale), C_AXIS);
}

static void draw_curve(uint32_t *fb)
{
    int sx, prev_sy = 0, prev_ok = 0;

    for (sx = 0; sx < LCD_W; ++sx) {
        float wx = g_wx0 + (float)(sx - MID_X) / g_scale;
        float wy;
        int sy;

        if (!eval(g_fn, wx, &wy)) { prev_ok = 0; continue; }

        sy = world_to_sy(wy);
        if (sy < PLOT_TOP || sy >= LCD_H) { prev_ok = 0; continue; }

        if (prev_ok && sy - prev_sy < 60 && prev_sy - sy < 60) {
            int a = sy < prev_sy ? sy : prev_sy;
            int b = sy < prev_sy ? prev_sy : sy;
            int y;

            for (y = a; y <= b; ++y)          /* 相邻列差 1，竖直填充即可 */
                put_px(fb, LCD_W, LCD_H, sx, y, C_CURVE);
        } else {
            put_px(fb, LCD_W, LCD_H, sx, sy, C_CURVE);
        }
        prev_sy = sy;
        prev_ok = 1;
    }
}

/* 把浮点缩放值写成 "NN.N"（不依赖 libc） */
static char *fmt_scale(char *p, float s)
{
    int iv = (int)s;
    int fv = (int)((s - (float)iv) * 10.0f + 0.5f);
    char tmp[12];
    int n = 0;

    if (fv >= 10) { iv += 1; fv = 0; }
    if (iv == 0) {
        *p++ = '0';
    } else {
        while (iv > 0) { tmp[n++] = (char)('0' + iv % 10); iv /= 10; }
        while (n > 0) *p++ = tmp[--n];
    }
    *p++ = '.';
    *p++ = (char)('0' + fv);
    return p;
}

static int put_num(char *p, int o, int v)
{
    char t[12];
    int n = 0, i;
    if (v < 0) { p[o++] = '-'; v = -v; }
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    for (i = n - 1; i >= 0; --i) p[o++] = t[i];
    return o;
}

static void draw_hud(void)
{
    /* 直接画在屏幕上（不走 fb），这样上屏后 HUD 不被下一帧覆盖 */
    nb_fill(0, 0, LCD_W, HUD_H, C_BG);
    nb_text(4, 3, g_fn_names[g_fn], C_TEXT);
    nb_printf_at(LCD_W - 60, 3, C_TEXT, "x%d", (int)g_scale);
    nb_text(Q_LABEL_X, 3, "Esc", C_ACC);
}

/* 设置持久化：一个数字一行，缺行用默认值。坏文件 = 默认值，不报错。 */
#define CFG "settings.txt"

static void load_cfg(void)
{
    void *f = nb_open(CFG, "rb");
    char b[128];
    int n, i, k = 0;
    long v[3];

    for (i = 0; i < 3; ++i) v[i] = 0;
    if (!f) return;
    n = nb_read(f, b, (int)sizeof b - 1);
    nb_close(f);
    b[n > 0 ? n : 0] = 0;
    for (i = 0; i < n && k < 3; ++i) {
        if (b[i] >= '0' && b[i] <= '9') {
            v[k] = v[k] * 10 + (b[i] - '0');
        } else if (b[i] == '\n' && v[k] || b[i] == '\n' && v[k] == 0) {
            k++;
        }
    }
    if (v[0] > 0 && v[0] < 400) g_fn = (int)v[0] & 3;
    if (v[1] > 0 && v[1] < 1000000) g_scale = (float)v[1];
    if (v[2] >= 0 && v[2] < 1000000) g_wx0 = (float)v[2] / 1000.0f;
}

static void save_cfg(void)
{
    void *f = nb_open(CFG, "wb");
    char b[96];
    int o = 0;

    if (!f) return;                       /* 保存失败不致命 */
    o = put_num(b, o, g_fn);
    b[o++] = '\n';
    o = put_num(b, o, (int)g_scale);
    b[o++] = '\n';
    o = put_num(b, o, (int)(g_wx0 * 1000.0f));
    b[o++] = '\n';
    nb_write(f, b, o);
    nb_close(f);
}

void nb_main(void)
{
    uint32_t *fb = (uint32_t *)nb_fb();
    int key, dirty = 1, last_key = NB_KEY_NONE;

    load_cfg();

    if (!fb) {
        nb_cls(NB_RED);
        nb_text(8, 8, "no framebuffer", NB_WHITE);
        nb_delay(2000);
        return;
    }

    for (;;) {
        key = nb_key();
        if (key != NB_KEY_NONE) {
            last_key = key;
            /* Esc/On 被固件消费（应用看不到），所以不设"按键退出"：
             * 方向键改视图、Enter 换函数、Backspace 复位；离开交给系统键或超时。 */
            if (NB_KEY_IS_EXIT(key)) goto out;
            switch (key) {
            case NB_KEY_LEFT:  g_wx0 -= 8.0f / g_scale; dirty = 1; break;
            case NB_KEY_RIGHT: g_wx0 += 8.0f / g_scale; dirty = 1; break;
            case NB_KEY_UP:    g_scale *= 1.25f;        dirty = 1; break;
            case NB_KEY_DOWN:  g_scale /= 1.25f;        dirty = 1; break;
            case NB_KEY_ENTER: g_fn = (g_fn + 1) & 3;   dirty = 1; break;
            case NB_KEY_BACKSPACE: g_fn = 0; g_scale = 24.0f; g_wx0 = 0.0f; dirty = 1; break;
            default: break;
            }
        }

        if (dirty) {
            dirty = 0;
            /* redraw */
            {
                int i, n = LCD_W * LCD_H;
                for (i = 0; i < n; ++i) fb[i] = C_BG;
            }
            draw_grid(fb);
            draw_axes(fb);
            draw_curve(fb);
            draw_hud();
            nb_text(6, LCD_H - 14, "arrows pan/zoom  Enter fn  Bksp reset  ESC exit", 0xff8b949e);
            nb_present();
        }

        (void)last_key;
        if (nb_millis() > 600000)     /* ten minutes, then leave by itself */
            break;
        nb_delay(20);
    }
out:
    save_cfg();                        /* 状态持久化；退出路径不 free */
}
