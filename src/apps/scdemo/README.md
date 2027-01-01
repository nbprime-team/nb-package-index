# scdemo — 拼音输入法库的示例入口

演示库依赖式设计：应用不内含引擎和词典，而是通过 `requires` 声明：

```
scdemo (app)
 ├─ superchinese-1.0   引擎模块（C:\nblibs\superchinese\1.0.0\superchinese.nbl）
 └─ sc-dict-1.0        词典资源（C:\nbres\sc-dict\1.0.0\dict.bin）
```

应用源码只包含**精确 minor 的版本化头** `<superchinese/1.0/superchinese.h>`，
不再手写模块文件名、`NBL_VER(...)` 或入口下标：

```c
#include <superchinese/1.0/superchinese.h>

nb_lib_ctx *lib = nb_open_lib(SC_LIB);      /* 打开 + 版本闸门 */
rc = sc_open(lib, dict, size);              /* 具名导出函数 */
n  = sc_query(lib, "nihao", out, 8);
sc_close(lib);
nb_close_lib(lib);                          /* 可省：退出时 SDK 兜底关闭 */
```

流程：`nb_res_open("sc-dict", …)` 读词典到 arena → `nb_open_lib(SC_LIB)`
→ 对若干拼音查询，把候选（UTF-8）与消费长度写入 `result.txt`，并跑 1000 次
`zhongguo` 查询（标记 `m0`/`m1` 供宿主计时）。

生命周期：`nb_open_lib` 返回的 `nb_lib_ctx *` 是所有具名函数的第一个参数——
忘记 open 过不了编译；`nb_close_lib` 之后旧句柄立即失效（checked wrapper
返回错误，不会跳到已释放内存）；忘记 close 时 `nb_main` 返回后 SDK 按打开
逆序自动释放。

```bash
make            # -> build/scdemo.hpappdir/
nb-pkg deploy .. scdemo --device <盘>   # 自动装上两个依赖
```
