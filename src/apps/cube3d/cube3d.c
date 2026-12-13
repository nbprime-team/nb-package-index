/*
 * cube3d —— HP Prime 上的 3D 线框演示
 *
 * 3D 管线移植自 legacy/prime-mc 的 KM3D.py（CubeGame 的渲染核心），用软浮点
 * 重写（ARM926 无 FPU）。下面是**业务逻辑**：数学、投影、裁剪、画线。
 *
 * 系统侧一律由 nbapp 提供：帧缓冲、上屏、触摸、按键、计时、退出。
 * 这个文件里没有入口点、没有装载器、没有事件钩子、没有 LCD 结构体——
 * 那 130 行样板以前占了这个示例的四成。
 *
 * 交互：拖动旋转视角，任意键退出。
 */
#include <nbapp.h>

#define LCD_W 320
#define LCD_H 240

/* ARGB8888 */
#define C_BG    0xff0a0f14u
#define C_EDGE  0xff39c5bbu
#define C_VERT  0xffffc857u
#define C_FLOOR 0xff2a3a4au
#define C_HUD   0xffb8c7d9u

static void app_put_px(uint32_t *fb, int w, int h, int x, int y, uint32_t c);
static void app_clear_fb(uint32_t *fb, uint32_t npix, uint32_t c);

/* ---- KM3D 的软浮点三角函数（无 libm） ---- */

#define PI_F      3.14159265f
#define TWO_PI_F  6.28318531f
#define DEG2RAD   0.01745329252f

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

/* ---- KM3D 的 3D 基础 ---- */

typedef struct { float x, y, z; } vec3;

#define V(x_, y_, z_) ((vec3){ (x_), (y_), (z_) })

/* KM3D 常量：方块边长 40，投影 fov 130，屏幕中心 (160,120) */
#define KM_UNIT 40.0f
#define KM_FOV  130.0f
#define KM_CX   160.0f
#define KM_CY   120.0f

/* 相机：位置 + 朝向（dt = 水平/竖直角度，单位度） */
static vec3  g_cam = { 100.0f, 150.0f, 300.0f };
static float g_dt_h = 0.0f;
static float g_dt_v = 20.0f;

/* turn()：绕 Y 再绕 X（KM3D 的 turn） */
static vec3 km_turn(vec3 p, float cy, float sy, float cx, float sx)
{
    float x2 = p.x * cy - p.z * sy;
    float z2 = p.x * sy + p.z * cy;
    float y3 = p.y * cx - z2 * sx;
    float z3 = p.y * sx + z2 * cx;

    return V(x2, y3, z3);
}

/* dtcs(dt)：KM3D 把角度换成 cos/sin（取负角） */
static void km_dtcs(float dh, float dv, float *cy, float *sy, float *cx, float *sx)
{
    *cy = fcos(-dh * DEG2RAD);
    *sy = fsin(-dh * DEG2RAD);
    *cx = fcos(-dv * DEG2RAD);
    *sx = fsin(-dv * DEG2RAD);
}

/* to3D()：先减去相机位置，再旋转 */
static vec3 km_to3d(vec3 p, float cy, float sy, float cx, float sx)
{
    p.x -= g_cam.x;
    p.y -= g_cam.y;
    p.z -= g_cam.z;
    return km_turn(p, cy, sy, cx, sx);
}

/* to2D()：透视投影 */
static void km_to2d(vec3 p, int *px, int *py)
{
    float fac = KM_FOV / p.z;

    *px = (int)(KM_CX + fac * p.x);
    *py = (int)(KM_CY - fac * p.y);
}

/* back()：把线段裁到近平面 z=1（KM3D 的 back） */
static vec3 km_back(vec3 a, vec3 b)
{
    float t = (1.0f - a.z) / (b.z - a.z);

    return V(a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), 1.0f);
}

/* Bresenham（2D 帧缓冲，带裁剪） */
static void line(uint32_t *fb, int x0, int y0, int x1, int y1, uint32_t color)
{
    int dx = x1 - x0, dy = y1 - y0;
    int sx = dx < 0 ? -1 : 1;
    int sy = dy < 0 ? -1 : 1;
    int err;

    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    err = dx - dy;

    for (;;) {
        int e2;
        app_put_px(fb, LCD_W, LCD_H, x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 <  dx) { err += dx; y0 += sy; }
    }
}

/* line3D()：相机变换 + 近平面裁剪 + 投影后画线 */
static void line3d(uint32_t *fb, vec3 p1, vec3 p2, uint32_t color,
                   float cy, float sy, float cx, float sx)
{
    vec3 a = km_to3d(p1, cy, sy, cx, sx);
    vec3 b = km_to3d(p2, cy, sy, cx, sx);
    int x1, y1, x2, y2;
    vec3 t;

    if (b.z < a.z) { t = a; a = b; b = t; }     /* 近端在前 */
    if (b.z <= 1.0f) return;                    /* 整段在近平面之后 */
    if (a.z < 1.0f) a = km_back(a, b);          /* 裁剪近端 */

    km_to2d(a, &x1, &y1);
    km_to2d(b, &x2, &y2);
    line(fb, x1, y1, x2, y2, color);
}

/* ---- 世界（KM3D 的 MAP：g_map[y][z][x]；y=0 为地面层，不放方块） ---- */

#define WX 5
#define WY 4
#define WZ 5

static const uint8_t g_map[WY][WZ][WX] = {
    /* y=0：地面层（地面网格单独绘制） */
    { {0,0,0,0,0}, {0,0,0,0,0}, {0,0,0,0,0}, {0,0,0,0,0}, {0,0,0,0,0} },
    /* y=1：一圈围墙 */
    { {1,1,1,1,1}, {1,0,0,0,1}, {1,0,0,0,1}, {1,0,0,0,1}, {1,1,1,1,1} },
    /* y=2：中心柱 */
    { {0,0,0,0,0}, {0,0,0,0,0}, {0,0,1,0,0}, {0,0,0,0,0}, {0,0,0,0,0} },
    /* y=3：空 */
    { {0,0,0,0,0}, {0,0,0,0,0}, {0,0,0,0,0}, {0,0,0,0,0}, {0,0,0,0,0} },
};

/* show_floor()：KM3D 的地面网格（y = 一个方块高，格距 40） */
/* 两个像素级小工具（原 app_common 的 app_put_px / app_clear_fb） */
static void app_put_px(uint32_t *fb, int w, int h, int x, int y, uint32_t c)
{
    if ((unsigned)x < (unsigned)w && (unsigned)y < (unsigned)h)
        fb[(unsigned)y * (unsigned)w + (unsigned)x] = c;
}

static void app_clear_fb(uint32_t *fb, uint32_t npix, uint32_t c)
{
    while (npix--)
        *fb++ = c;
}

static void show_floor(uint32_t *fb, float cy, float sy, float cx, float sx)
{
    int i;
    float y = KM_UNIT;

    for (i = 0; i <= WX; ++i) {
        float x = i * KM_UNIT;
        line3d(fb, V(x, y, 0.0f), V(x, y, WZ * KM_UNIT), C_FLOOR, cy, sy, cx, sx);
    }
    for (i = 0; i <= WZ; ++i) {
        float z = i * KM_UNIT;
        line3d(fb, V(0.0f, y, z), V(WX * KM_UNIT, y, z), C_FLOOR, cy, sy, cx, sx);
    }
}

/* cube()：KM3D 的方块（顶点 (x,y,z)，向下延伸 40，共 12 条边） */
static void draw_cube(uint32_t *fb, float x, float y, float z,
                      uint32_t color, float cy, float sy, float cx, float sx)
{
    float s = KM_UNIT;

    /* 顶面 */
    line3d(fb, V(x, y, z),        V(x, y, z + s),        color, cy, sy, cx, sx);
    line3d(fb, V(x, y, z + s),    V(x + s, y, z + s),    color, cy, sy, cx, sx);
    line3d(fb, V(x + s, y, z + s),V(x + s, y, z),        color, cy, sy, cx, sx);
    line3d(fb, V(x + s, y, z),    V(x, y, z),            color, cy, sy, cx, sx);
    /* 竖边 */
    line3d(fb, V(x, y, z),        V(x, y - s, z),        color, cy, sy, cx, sx);
    line3d(fb, V(x, y, z + s),    V(x, y - s, z + s),    color, cy, sy, cx, sx);
    line3d(fb, V(x + s, y, z + s),V(x + s, y - s, z + s),color, cy, sy, cx, sx);
    line3d(fb, V(x + s, y, z),    V(x + s, y - s, z),    color, cy, sy, cx, sx);
    /* 底面 */
    line3d(fb, V(x, y - s, z),        V(x, y - s, z + s),        color, cy, sy, cx, sx);
    line3d(fb, V(x, y - s, z + s),    V(x + s, y - s, z + s),    color, cy, sy, cx, sx);
    line3d(fb, V(x + s, y - s, z + s),V(x + s, y - s, z),        color, cy, sy, cx, sx);
    line3d(fb, V(x + s, y - s, z),    V(x, y - s, z),            color, cy, sy, cx, sx);
}

/* 场景：遍历 MAP 画方块（KM3D 的 cube([x*40, y*40+40, z*40])） */
static void render(uint32_t *fb)
{
    float cy, sy, cx, sx;
    int x, y, z;

    km_dtcs(g_dt_h, g_dt_v, &cy, &sy, &cx, &sx);

    app_clear_fb(fb, LCD_W * LCD_H, C_BG);
    show_floor(fb, cy, sy, cx, sx);

    for (y = 1; y < WY; ++y)
        for (z = 0; z < WZ; ++z)
            for (x = 0; x < WX; ++x)
                if (g_map[y][z][x])
                    draw_cube(fb, x * KM_UNIT, y * KM_UNIT + KM_UNIT,
                              z * KM_UNIT, C_EDGE, cy, sy, cx, sx);

}


/* ---- 主循环：业务逻辑之外的每一行都由 SDK 负责 ---- */

void nb_main(void)
{
    nb_color *fb = nb_fb();          /* 320x240 ARGB，来自本应用的 arena */

    float dx, dy;
    int n, i;
    int lx = 0, ly = 0, dragging = 0;

    if (!fb) {
        nb_cls(NB_RED);
        nb_text(8, 8, "no framebuffer", NB_WHITE);
        nb_delay(2000);
        return;
    }

    for (;;) {
        /* 触摸拖动 -> 视角增量（竖直钳制到 +-85 度） */
        /* nb_key() 每帧泵一次事件；触摸点由同一个泵填好 */
        int key = nb_key();
        dx = dy = 0.0f;
        (void)n;

        for (i = 0; i < 8; ++i) {
            int x, y, kind;
            if (!nb_touch_at(i, &x, &y, &kind))
                continue;
            if (kind == NB_TOUCH_DOWN) { lx = x; ly = y; dragging = 1; }
            else if (kind == NB_TOUCH_MOVE && dragging) {
                dx += (float)(x - lx);
                dy += (float)(y - ly);
                lx = x; ly = y;
            } else if (kind == NB_TOUCH_UP) dragging = 0;
        }

        if (dx != 0.0f || dy != 0.0f) {
            g_dt_h += dx * 0.3f;
            g_dt_v -= dy * 0.3f;
            if (g_dt_v >  85.0f) g_dt_v =  85.0f;
            if (g_dt_v < -85.0f) g_dt_v = -85.0f;
        }

        render((uint32_t *)fb);
        nb_present();

        nb_text(8, 8, "CUBE3D", (nb_color)C_HUD);
        nb_text(8, LCD_H - 32, "DRAG TO ROTATE", (nb_color)C_HUD);
        nb_text(8, LCD_H - 16, "ESC / ON EXIT", (nb_color)C_HUD);

        /* 只认退出键：以前是"任意键退出"，按一下方向键就把演示关掉了。
         * 同时留一条自我超时（GUIDE 硬规则 2）：钩子万一没装上，应用仍然
         * 会自己结束，而不是等人去按复位。 */
        if (NB_KEY_IS_EXIT(key))
            break;
        if (nb_millis() > 600000u)      /* 10 分钟 */
            break;
        nb_delay(20);
    }
}
