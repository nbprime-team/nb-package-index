/* superchinese/1.1/superchinese.h -- SuperChinese 引擎的 1.1 API（冻结）。
 *
 * 精确到 minor 的消费头文件：包含它就选择 `superchinese` 的 1.1 API
 * （`SC_ABI_MINOR 1`、描述符 `NBL_VER(1, 1)`）。1.1 在 1.0 的入口 0..4
 * 之后**只追加**了 5..9（整句/学习/联想/用户词库），0..4 的签名与顺序不变。
 *
 *     #include <superchinese/1.1/superchinese.h>
 *
 *     nb_lib_ctx *lib = nb_open_lib(SC_LIB);
 *     rc = sc_open(lib, dict, size);
 *     n  = sc_query_ctx(lib, "zhongguo", &ctx, hits, 8);
 *     nb_close_lib(lib);
 *
 * wrapper 约定同 1.0：句柄无效/已关闭时 int 返回 SC_E_CLOSED、指针返回 0、
 * void 无操作，绝不调用已释放的模块内存。
 *
 * 约束：一个编译单元只能包含一个 minor 版本的 superchinese 头。
 */
#ifndef SUPERCHINESE_1_1_H
#define SUPERCHINESE_1_1_H

#include <nbapp.h>

#define SC_ABI_MAJOR 1u
#define SC_ABI_MINOR 1u

/* 库描述符：模块文件名 + 精确 API 版本 + 生命周期（应用随退出自动释放）。 */
#define SC_LIB (&(const nb_lib_desc){ "superchinese.nbl", NBL_VER(1, 1), \
                                       NB_LIB_APP_SCOPED })

#define SC_MAX_WORD 7          /* longest word in dict.bin */

#define SC_E_CLOSED (-100)     /* ctx 无效/已关闭：wrapper 没有调用模块 */

typedef struct sc_cand {
    unsigned cp[SC_MAX_WORD + 1];   /* UTF-32 codepoints, 0-terminated */
    unsigned char len;              /* number of characters               */
    unsigned char consumed;         /* pinyin chars this candidate eats   */
} sc_cand;

/* ---------------------------------------------------------------------
 * 1.1: 全排列匹配 / 真分词 / 学习 / 联想 / 用户词库
 *
 * 新增的表（学习、用户词、二元组）都在调用方的 sc_ctx 里；模块自己不
 * 分配内存、不碰文件，和 1.0 一样。
 * --------------------------------------------------------------------- */

#define SC_HIT_MAXCP	16	/* 一个候选最多多少字（整句可到 2 个词） */
#define SC_LEARN_MAX	128	/* 学习表建议容量 */
#define SC_USER_MAX	64	/* 用户词库建议容量 */
#define SC_NEXT_MAX	64	/* 联想（二元组）表建议容量 */

/* 学习表一项：同一个 (输入字母, 切分边界) 记住了选中的文本 */
typedef struct sc_learn {
    unsigned int  h;        /* sc_hash(字母) */
    unsigned char keylen;
    unsigned char bound;    /* 切分边界位图（bit i = 第 i 个字母后断开，不含末尾） */
    unsigned char textlen;
    unsigned char count;    /* 选中次数，饱和 255 */
    char          text[20]; /* UTF-8 */
} sc_learn;

/* 联想表一项：上一词 h -> 本词 text */
typedef struct sc_next {
    unsigned int  h;        /* sc_hash(上一词 UTF-8) */
    unsigned char len;
    unsigned char count;
    char          text[20];
} sc_next;

/* 用户词库一项 */
typedef struct sc_userword {
    char          key[32];  /* 拼音（小写字母，可含 '） */
    unsigned char bound;
    unsigned char weight;
    char          text[24]; /* UTF-8，<= 23 字节 */
} sc_userword;

/* 一次会话的上下文：全由调用方提供（可以为 NULL = 不用这些功能） */
typedef struct sc_ctx {
    sc_learn    *learn;  unsigned nlearn;
    sc_next     *next;   unsigned nnext;
    sc_userword *user;   unsigned nuser;
    const char  *prev;      /* 上一词文本（sc_commit 时用它记二元组） */
    unsigned     flags;     /* SC_F_* */
} sc_ctx;

#define SC_F_ABBREV   1u   /* 允许音节前缀（简拼） */
#define SC_F_LEARN    2u   /* 应用学习表的折扣 */
#define SC_F_PREDICT  4u   /* 预留（联想走 sc_predict） */
#define SC_F_SENTENCE 8u   /* 给出整句候选 */

enum { SC_SRC_WORD = 0, SC_SRC_CHAR = 1, SC_SRC_USER = 2, SC_SRC_SENT = 3 };

/* 候选（比 sc_cand 多：分数、切分边界、来源） */
typedef struct sc_hit {
    unsigned cp[SC_HIT_MAXCP + 1];
    unsigned char len;
    unsigned char consumed;
    unsigned char bound;   /* 切分边界位图（不含末尾） */
    unsigned char src;     /* SC_SRC_* */
    short score;           /* 越小越好 */
} sc_hit;

/* Entry 0.  Returns (major << 16) | minor. */
static inline unsigned sc_version(nb_lib_ctx *c)
{
    unsigned (*fn)(void) =
        (unsigned (*)(void))nb_lib_entry_checked(c, 0);
    return fn ? fn() : 0u;
}

/* Entry 1.  Validate dict.bin and remember it.  The buffer must stay valid
 * until sc_close().  Returns 0 on success, negative on failure. */
static inline int sc_open(nb_lib_ctx *c, const void *dict, unsigned size)
{
    int (*fn)(const void *, unsigned) =
        (int (*)(const void *, unsigned))nb_lib_entry_checked(c, 1);
    return fn ? fn(dict, size) : SC_E_CLOSED;
}

/* Entry 2.  Drop the dictionary reference. */
static inline void sc_close(nb_lib_ctx *c)
{
    void (*fn)(void) = (void (*)(void))nb_lib_entry_checked(c, 2);
    if (fn) fn();
}

/* Entry 3.  Query `pinyin` (lowercase letters, optional spaces).  Writes up to
 * `max` candidates and returns how many were written.  Spaces force syllable
 * boundaries; every token must then be a complete syllable. */
static inline int sc_query(nb_lib_ctx *c, const char *pinyin,
                           sc_cand *out, int max)
{
    int (*fn)(const char *, sc_cand *, int) =
        (int (*)(const char *, sc_cand *, int))nb_lib_entry_checked(c, 3);
    return fn ? fn(pinyin, out, max) : SC_E_CLOSED;
}

/* Entry 4.  Last error text ("" when there is none). */
static inline const char *sc_error(nb_lib_ctx *c)
{
    const char *(*fn)(void) =
        (const char *(*)(void))nb_lib_entry_checked(c, 4);
    return fn ? fn() : "";
}

/* Entry 5.  全排列 + 真分词查询。返回写进 out 的候选数（<= max）。 */
static inline int sc_query_ctx(nb_lib_ctx *c, const char *pinyin,
                               const sc_ctx *ctx, sc_hit *out, int max)
{
    int (*fn)(const char *, const sc_ctx *, sc_hit *, int) =
        (int (*)(const char *, const sc_ctx *, sc_hit *, int))
        nb_lib_entry_checked(c, 5);
    return fn ? fn(pinyin, ctx, out, max) : SC_E_CLOSED;
}

/* Entry 6.  记下用户这次选了哪个候选（更新学习表 / 联想表）。 */
static inline void sc_commit(nb_lib_ctx *c, sc_ctx *ctx, const char *pinyin,
                             int consumed, unsigned bound, const char *text)
{
    void (*fn)(sc_ctx *, const char *, int, unsigned, const char *) =
        (void (*)(sc_ctx *, const char *, int, unsigned, const char *))
        nb_lib_entry_checked(c, 6);
    if (fn) fn(ctx, pinyin, consumed, bound, text);
}

/* Entry 7.  输完词后的联想：填 out 里的 UTF-8 串，返回条数。 */
static inline int sc_predict(nb_lib_ctx *c, const sc_ctx *ctx, const char *prev,
                             char out[][24], int max)
{
    int (*fn)(const sc_ctx *, const char *, char (*)[24], int) =
        (int (*)(const sc_ctx *, const char *, char (*)[24], int))
        nb_lib_entry_checked(c, 7);
    return fn ? fn(ctx, prev, out, max) : SC_E_CLOSED;
}

/* Entry 8/9.  用户词库的增删。返回下标，-1 = 失败。 */
static inline int sc_user_add(nb_lib_ctx *c, sc_ctx *ctx, const char *key,
                              const char *text)
{
    int (*fn)(sc_ctx *, const char *, const char *) =
        (int (*)(sc_ctx *, const char *, const char *))
        nb_lib_entry_checked(c, 8);
    return fn ? fn(ctx, key, text) : SC_E_CLOSED;
}

static inline int sc_user_del(nb_lib_ctx *c, sc_ctx *ctx, const char *text)
{
    int (*fn)(sc_ctx *, const char *) =
        (int (*)(sc_ctx *, const char *))nb_lib_entry_checked(c, 9);
    return fn ? fn(ctx, text) : SC_E_CLOSED;
}

#endif
