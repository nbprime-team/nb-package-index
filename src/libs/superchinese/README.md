# superchinese — 拼音输入法引擎（库）

> ⚠️ **AI 生成 / 辅助创作：DeepSeek V4.1 Flash（已人工审查）**

NBL2 模块：词典由调用方整块读入后交给 `sc_open()`，查询是纯内存查表——不分配、不读文件。
API 版本：1.0（入口 0..4）、1.1（追加 5..9：整句、学习、联想、用户词库）。

| 路径 | 内容 |
|---|---|
| `include/superchinese/1.0/superchinese.h` | 冻结的 1.0 消费头：`SC_LIB` 描述符 + 具名 wrapper |
| `include/superchinese/1.1/superchinese.h` | 冻结的 1.1 消费头（追加 `sc_query_ctx` / `sc_commit` / `sc_predict` / `sc_user_add` / `sc_user_del`） |
| `sc.h` | 模块实现侧头（1.1 类型与入口声明） |
| `sc.c` | 引擎：音节二分、贪心切分、词/字候选、排序 |
| `test_host.c` | 宿主自测（与 Python 参考实现对拍） |
| `Makefile` | 构建 → `build/superchinese.nbl` |

## 用法

```c
#include <superchinese/1.1/superchinese.h>

nb_lib_ctx *lib = nb_open_lib(SC_LIB);   /* 打开 + 版本闸门 */
if (!lib) { /* nb_lib_last_error() */ }
rc = sc_open(lib, dict, size);
n  = sc_query(lib, "nihao", out, 8);
/* 1.1：sc_query_ctx / sc_commit / sc_predict / sc_user_add / sc_user_del */
sc_close(lib);
nb_close_lib(lib);                       /* 可省：退出时 SDK 兜底关闭 */
```

应用只包含版本化头，不写模块名、版本号或入口下标。一个编译单元只能用其中一个
minor 版本的头（类型与宏名相同）。

`sc_open(dict, size)` 校验 `dict.bin`（magic `DICT`，v1.0.2）并记住表指针；
`sc_query("nihao", out, 8)` 写入候选（UTF-32 码点 + 长度 + 消费的拼音字符数），
返回候选数。空格强制音节边界；无空格走贪心 LCP 切分。

## 构建与验证

```bash
make                          # -> build/superchinese.nbl（约 11 KB）
gcc -O2 -o /tmp/sctest test_host.c sc.c
/tmp/sctest dict.bin nihao zhongguo xian
```

## 约定

- 候选排序：长词优先，同长按词频，单字按全局字频；消费长度用于保留未消费的拼音后缀；
- 入口顺序是 ABI（`toolchain/abi/superchinese.json`）：只在末尾追加，追加抬 minor，
  改语义抬 major；新增入口时补一个版本化头目录。
