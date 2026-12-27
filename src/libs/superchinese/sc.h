/* sc.h -- SuperChinese pinyin input-method engine (stable module API).
 *
 * The dictionary is loaded once by the caller (the whole dict.bin into memory)
 * and handed to sc_open(); queries are then pure in-memory lookups.  All
 * output is caller-provided; the module allocates nothing.
 *
 * Entry order is the ABI (toolchain/abi/superchinese.json):
 *   0 sc_version  1 sc_open  2 sc_close  3 sc_query  4 sc_error
 */
#ifndef SC_H
#define SC_H

#define SC_ABI_MAJOR 1u
#define SC_ABI_MINOR 1u
#define SC_VER(maj, min) ((((unsigned)(maj)) << 16) | ((unsigned)(min) & 0xFFFFu))

#define SC_MAX_WORD 7          /* longest word in dict.bin */

typedef struct sc_cand {
    unsigned cp[SC_MAX_WORD + 1];   /* UTF-32 codepoints, 0-terminated */
    unsigned char len;              /* number of characters               */
    unsigned char consumed;         /* pinyin chars this candidate eats   */
} sc_cand;

/* Entry 0.  Returns (major << 16) | minor. */
unsigned sc_version(void);

/* Entry 1.  Validate dict.bin and remember it.  The buffer must stay valid
 * until sc_close().  Returns 0 on success, negative on failure. */
int sc_open(const void *dict, unsigned size);

/* Entry 2.  Drop the dictionary reference. */
void sc_close(void);

/* Entry 3.  Query `pinyin` (lowercase letters, optional spaces).  Writes up to
 * `max` candidates and returns how many were written.  Spaces force syllable
 * boundaries; every token must then be a complete syllable. */
int sc_query(const char *pinyin, sc_cand *out, int max);

/* Entry 4.  Last error text ("" when there is none). */
const char *sc_error(void);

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

/* Entry 5.  全排列 + 真分词查询。返回写进 out 的候选数（<= max）。 */
int  sc_query_ctx(const char *pinyin, const sc_ctx *ctx, sc_hit *out, int max);

/* Entry 6.  记下用户这次选了哪个候选（更新学习表 / 联想表）。 */
void sc_commit(sc_ctx *ctx, const char *pinyin, int consumed, unsigned bound,
               const char *text);

/* Entry 7.  输完词后的联想：填 out 里的 UTF-8 串，返回条数。 */
int  sc_predict(const sc_ctx *ctx, const char *prev, char out[][24], int max);

/* Entry 8/9.  用户词库的增删。返回下标，-1 = 失败。 */
int  sc_user_add(sc_ctx *ctx, const char *key, const char *text);
int  sc_user_del(sc_ctx *ctx, const char *text);

#endif
