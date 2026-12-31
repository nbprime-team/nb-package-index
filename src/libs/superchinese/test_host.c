/* Host self-test for the superchinese engine (dict.bin).
 *
 *   gcc -O2 -o /tmp/sctest test_host.c sc.c
 *   /tmp/sctest <dict.bin>              -> run the checks
 *   /tmp/sctest <dict.bin> <pinyin>...  -> print candidates (ad-hoc)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sc.h"

static int checks, fails;

static void check(const char *name, int ok)
{
    ++checks;
    if (!ok) { ++fails; printf("FAIL  %s\n", name); }
}

static void put_cp(unsigned c)
{
    if (c < 0x80) putchar((int)c);
    else if (c < 0x800) { putchar((int)(0xC0 | (c >> 6))); putchar((int)(0x80 | (c & 0x3F))); }
    else { putchar((int)(0xE0 | (c >> 12))); putchar((int)(0x80 | ((c >> 6) & 0x3F))); putchar((int)(0x80 | (c & 0x3F))); }
}

static void cp_to_utf8(const unsigned *cp, int len, char *out)
{
    int i, n = 0;
    for (i = 0; i < len; ++i) {
        unsigned c = cp[i];
        if (c < 0x80) out[n++] = (char)c;
        else if (c < 0x800) { out[n++] = (char)(0xC0 | (c >> 6)); out[n++] = (char)(0x80 | (c & 63)); }
        else { out[n++] = (char)(0xE0 | (c >> 12)); out[n++] = (char)(0x80 | ((c >> 6) & 63)); out[n++] = (char)(0x80 | (c & 63)); }
    }
    out[n] = 0;
}

static int hit_is(const sc_hit *h, const char *utf8)
{
    char b[64];
    cp_to_utf8(h->cp, h->len, b);
    return strcmp(b, utf8) == 0;
}

static int find_hit(const sc_hit *out, int n, const char *utf8)
{
    int i;
    for (i = 0; i < n; ++i) if (hit_is(&out[i], utf8)) return i;
    return -1;
}

static int cand_is(const sc_cand *c, const char *utf8)
{
    char b[64];
    cp_to_utf8(c->cp, c->len, b);
    return strcmp(b, utf8) == 0;
}

static void run_checks(void)
{
    static sc_learn learn[SC_LEARN_MAX];
    static sc_next nxt[SC_NEXT_MAX];
    static sc_userword user[SC_USER_MAX];
    sc_ctx ctx;
    sc_hit out[64];
    sc_cand cand[64];
    char pred[8][24];
    int n, i, p;

    memset(&ctx, 0, sizeof ctx);
    ctx.learn = learn; ctx.nlearn = SC_LEARN_MAX;
    ctx.next = nxt;   ctx.nnext = SC_NEXT_MAX;
    ctx.user = user;  ctx.nuser = SC_USER_MAX;

    /* ---- 1.0 的 sc_query 不变 ---- */
    n = sc_query("nihao", cand, 64);
    check("sc_query nihao -> 你好", n > 0 && cand_is(&cand[0], "你好"));
    n = sc_query("zhongguo", cand, 64);
    check("sc_query zhongguo -> 中国", n > 0 && cand_is(&cand[0], "中国"));
    n = sc_query("ni hao", cand, 64);
    check("sc_query 'ni hao' -> 你好", n > 0 && cand_is(&cand[0], "你好"));

    /* ---- 全排列：xian 的两种切分在同一个表里 ---- */
    ctx.flags = 0;
    n = sc_query_ctx("xian", &ctx, out, 64);
    i = find_hit(out, n, "现");   check("xian: 现 (xian) 在候选里", i >= 0);
    check("xian: 现 是字边、consumed 4", i >= 0 && out[i].src == SC_SRC_CHAR && out[i].consumed == 4);
    p = find_hit(out, n, "西安");
    check("xian: 西安 (xi'an) 也在候选里", p >= 0);
    check("xian: 西安 是词边、consumed 4", p >= 0 && out[p].src == SC_SRC_WORD && out[p].consumed == 4);
    check("xian: 西安 的切分边界 = bit1", p >= 0 && out[p].bound == 2);
    check("xian: 现 的切分边界 = 0", i >= 0 && out[i].bound == 0);
    {
        int q = find_hit(out, n, "下");
        check("xian: 下 (xia) 也在（第三种切分）", q >= 0 && out[q].consumed == 3);
    }
    check("xian: 两种切分在同一张表里排序（西安 第 1、现 第 2）",
          n > 1 && hit_is(&out[0], "西安") && hit_is(&out[1], "现"));
    check("xian: 候选按 score 升序", n > 1 && out[0].score <= out[1].score && out[1].score <= out[2].score);

    /* 强制边界：xi'an 只剩 西安，没有 现 */
    n = sc_query_ctx("xi'an", &ctx, out, 64);
    check("xi'an: 西安 在", find_hit(out, n, "西安") >= 0);
    check("xi'an: 现 不在（边界挡掉了 xian 整音节）", find_hit(out, n, "现") < 0);
    n = sc_query_ctx("xi an", &ctx, out, 64);
    check("'xi an': 西安 在、现 不在",
          find_hit(out, n, "西安") >= 0 && find_hit(out, n, "现") < 0);

    /* ---- 真分词 / 整句 ---- */
    ctx.flags = SC_F_SENTENCE;
    n = sc_query_ctx("jintiantianqi", &ctx, out, 64);
    check("jintiantianqi: 整句候选 今天天气 排第一",
          n > 0 && hit_is(&out[0], "今天天气") && out[0].src == SC_SRC_SENT);
    check("jintiantianqi: 今天 也在", find_hit(out, n, "今天") >= 0);
    ctx.flags = 0;
    n = sc_query_ctx("jintiantianqi", &ctx, out, 64);
    check("jintiantianqi: 不开 SC_F_SENTENCE 就没有整句", find_hit(out, n, "今天天气") < 0);

    ctx.flags = 0;
    n = sc_query_ctx("zhonghuarenmingongheguo", &ctx, out, 64);
    check("长词: 中华人民共和国 排第一", n > 0 && hit_is(&out[0], "中华人民共和国"));
    n = sc_query_ctx("zhongguo", &ctx, out, 64);
    check("zhongguo: 中国 排第一", n > 0 && hit_is(&out[0], "中国"));
    n = sc_query_ctx("shijian", &ctx, out, 64);
    check("shijian: 时间 排第一、实践 也在",
          n > 0 && hit_is(&out[0], "时间") && find_hit(out, n, "实践") >= 0);

    /* 全拼打一半（末音节前缀） */
    n = sc_query_ctx("zhongg", &ctx, out, 64);
    check("zhongg: 中国 还在（末音节前缀）", find_hit(out, n, "中国") >= 0);

    /* ---- 简拼 ---- */
    ctx.flags = SC_F_ABBREV;
    n = sc_query_ctx("nh", &ctx, out, 64);
    check("nh (简拼): 你好 在候选里", find_hit(out, n, "你好") >= 0);
    check("nh (简拼): 你好 在前 3", find_hit(out, n, "你好") >= 0 && find_hit(out, n, "你好") < 3);
    n = sc_query_ctx("zhg", &ctx, out, 64);
    check("zhg (简拼): 中国 在候选里", find_hit(out, n, "中国") >= 0);
    ctx.flags = 0;
    n = sc_query_ctx("nh", &ctx, out, 64);
    check("nh 不开简拼: 没有 你好", find_hit(out, n, "你好") < 0);

    /* ---- 学习用户输入模式 ---- */
    ctx.flags = 0;
    n = sc_query_ctx("xian", &ctx, out, 64);
    check("学习前: 西安 第 1（词优先）、现 第 2", n > 1 && hit_is(&out[0], "西安") && hit_is(&out[1], "现"));
    /* 用户这次选了单字「现」（切分边界 = 0） */
    sc_commit(&ctx, "xian", 4, 0u, "现");
    ctx.flags = SC_F_LEARN;
    n = sc_query_ctx("xian", &ctx, out, 64);
    check("学过之后: 现 排第一", n > 0 && hit_is(&out[0], "现"));
    check("学过之后: 现 分数比 西安 低", n > 1 && out[0].score < out[1].score);
    ctx.flags = 0;
    n = sc_query_ctx("xian", &ctx, out, 64);
    check("不开 SC_F_LEARN: 学习不影响排序", n > 0 && hit_is(&out[0], "西安"));
    {
        unsigned c0 = learn[0].count;
        sc_commit(&ctx, "xian", 4, 0u, "现");
        check("重复选择: 计数增加", learn[0].count == c0 + 1);
    }
    /* 另一个例子：shijian 里 实践 本来第 2，学过之后变第 1 */
    ctx.flags = 0;
    n = sc_query_ctx("shijian", &ctx, out, 64);
    p = find_hit(out, n, "实践");
    check("shijian: 时间 第 1、实践 第 2", n > 1 && hit_is(&out[0], "时间") && p == 1);
    if (p >= 0)
        sc_commit(&ctx, "shijian", out[p].consumed, out[p].bound, "实践");
    ctx.flags = SC_F_LEARN;
    n = sc_query_ctx("shijian", &ctx, out, 64);
    check("学过之后: 实践 排第一", n > 0 && hit_is(&out[0], "实践"));

    /* ---- 用户词库 ---- */
    ctx.flags = 0;
    check("user_add zgrm -> 中国人", sc_user_add(&ctx, "zgrm", "中国人") >= 0);
    n = sc_query_ctx("zgrm", &ctx, out, 64);
    check("用户词: 中国人 排第一", n > 0 && hit_is(&out[0], "中国人") && out[0].src == SC_SRC_USER);
    check("user_add nihao -> 您号", sc_user_add(&ctx, "nihao", "您号") >= 0);
    n = sc_query_ctx("nihao", &ctx, out, 64);
    check("用户词: 排在词典候选之前（您号 在 你好 前）",
          n > 1 && hit_is(&out[0], "您号") && out[0].score < out[1].score);
    check("user_del", sc_user_del(&ctx, "中国人") >= 0);
    n = sc_query_ctx("zgrm", &ctx, out, 64);
    check("用户词删掉后不在", find_hit(out, n, "中国人") < 0);
    sc_user_del(&ctx, "您号");

    /* ---- 联想 ---- */
    ctx.prev = "我";
    sc_commit(&ctx, "nihao", 5, 0u, "你好");
    p = sc_predict(&ctx, "我", pred, 8);
    check("联想(我): 有学到的 你好", p > 0 && strcmp(pred[0], "你好") == 0);
    p = sc_predict(&ctx, "你", pred, 8);
    check("联想(你): 同音 你好/你们", p > 0 && (strcmp(pred[0], "你们") == 0 || strcmp(pred[0], "你好") == 0));
    check("联想(''): 0", sc_predict(&ctx, "", pred, 8) == 0);
}

int main(int argc, char **argv)
{
    FILE *f;
    unsigned char *buf;
    long sz;
    int i;

    if (argc < 2) { fprintf(stderr, "usage: %s dict.bin [pinyin...]\n", argv[0]); return 2; }
    f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    buf = malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) { fprintf(stderr, "read failed\n"); return 2; }
    fclose(f);
    if (sc_open(buf, (unsigned)sz) != 0) { fprintf(stderr, "open: %s\n", sc_error()); return 1; }

    if (argc == 2) {
        run_checks();
        printf("%d checks, %d failure(s)\n", checks, fails);
        sc_close();
        free(buf);
        return fails ? 1 : 0;
    }

    for (i = 2; i < argc; ++i) {
        sc_cand out[64];
        int n = sc_query(argv[i], out, 64), k, j;
        printf("%s:", argv[i]);
        for (k = 0; k < n; ++k) {
            printf(" ");
            for (j = 0; out[k].cp[j]; ++j) put_cp(out[k].cp[j]);
            printf("/%d", out[k].consumed);
        }
        printf("\n");
    }
    sc_close();
    free(buf);
    return 0;
}
