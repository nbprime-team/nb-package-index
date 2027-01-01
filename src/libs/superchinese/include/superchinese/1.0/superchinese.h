/* superchinese/1.0/superchinese.h -- SuperChinese 引擎的 1.0 API（冻结）。
 *
 * 这是**精确到 minor** 的消费头文件：应用包含它，就选择了 `superchinese`
 * 的 1.0 API 契约（`SC_ABI_MINOR 0`、描述符 `NBL_VER(1, 0)`）。1.1 追加了
 * 整句/学习/联想/用户词库（见 ../1.1/superchinese.h），1.0 的头原样冻结，
 * 老代码继续包含它编译、行为不变。
 *
 * 应用不再写模块文件名、版本号或入口下标：
 *
 *     nb_lib_ctx *lib = nb_open_lib(SC_LIB);   // 打开 + 版本闸门
 *     if (!lib) { ... nb_lib_last_error() ... }
 *     rc = sc_open(lib, dict, size);           // 具名 wrapper
 *     n  = sc_query(lib, "nihao", out, 8);
 *     sc_close(lib);
 *     nb_close_lib(lib);                       // 可省：nb_main 返回时 SDK 兜底
 *
 * 每个 wrapper 先过 nb_lib_entry_checked()（ctx 有效且未关闭、入口在模块
 * 声明范围内），再调用 open 时解析好的绝对地址；句柄无效时 int 函数返回
 * SC_E_CLOSED，指针函数返回 0，void 无操作。
 *
 * 约束：一个编译单元只能包含一个 minor 版本的 superchinese 头（类型与
 * 宏名相同，属于同一个库的不同 API 快照）。
 */
#ifndef SUPERCHINESE_1_0_H
#define SUPERCHINESE_1_0_H

#include <nbapp.h>

#define SC_ABI_MAJOR 1u
#define SC_ABI_MINOR 0u

/* 库描述符：模块文件名 + 精确 API 版本 + 生命周期（应用随退出自动释放）。 */
#define SC_LIB (&(const nb_lib_desc){ "superchinese.nbl", NBL_VER(1, 0), \
                                       NB_LIB_APP_SCOPED })

#define SC_MAX_WORD 7          /* longest word in dict.bin */

#define SC_E_CLOSED (-100)     /* ctx 无效/已关闭：wrapper 没有调用模块 */

typedef struct sc_cand {
    unsigned cp[SC_MAX_WORD + 1];   /* UTF-32 codepoints, 0-terminated */
    unsigned char len;              /* number of characters               */
    unsigned char consumed;         /* pinyin chars this candidate eats   */
} sc_cand;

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

#endif
