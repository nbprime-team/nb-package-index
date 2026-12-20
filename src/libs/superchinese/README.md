# superchinese — 拼音输入法引擎（库）

`SuperChinese` 的查询引擎，从原项目的 PPL/MicroPython 实现移植为 NBL2 模块。
词典由调用方整块读入后交给 `sc_open()`，查询是纯内存查表：不分配、不读文件。

| 文件 | 作用 |
|---|---|
| `sc.h` | 稳定 API（5 个入口：`sc_version/open/close/query/error`） |
| `sc.c` | 引擎：音节二分、贪心切分、词/字候选、排序 |
| `test_host.c` | 宿主自测（与 Python 参考实现对拍） |
| `Makefile` | 构建 → `build/superchinese.nbl` |

## 构建与验证

```bash
make                          # -> build/superchinese.nbl（约 4 KB）
gcc -O2 -o /tmp/sctest test_host.c sc.c
/tmp/sctest dict.bin nihao zhongguo xian
```

## API

```c
nb_lib lib;
nb_lib_open_req(&lib, "superchinese.nbl", NBL_VER(1, 0));
int (*open)(const void *, unsigned)   = nb_lib_entry(&lib, 1);
int (*query)(const char *, sc_cand *, int) = nb_lib_entry(&lib, 3);
```

`sc_open(dict, size)` 校验 `dict.bin`（magic `DICT`，v1.0.2）并记住表指针；
`sc_query("nihao", out, 8)` 写入候选（UTF-32 码点 + 长度 + 消费的拼音字符数），
返回候选数。空格强制音节边界；无空格走贪心 LCP 切分。

## 约定

- 候选排序：长词优先，同长按词频，单字按全局字频；
- 消费长度用于"选词后保留未消费的拼音后缀"；
- 入口顺序是 ABI（`toolchain/abi/superchinese.json`）。
