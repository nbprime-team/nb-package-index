# scdemo — 拼音输入法库的示例入口

演示库依赖式设计：应用不内含引擎和词典，而是通过 `requires` 声明：

```
scdemo (app)
 ├─ superchinese-1.0   引擎模块（C:\nblibs\superchinese\1.0\superchinese.nbl）
 └─ sc-dict-1.0        词典资源（C:\nbres\sc-dict\1.0\dict.bin）
```

流程：`nb_res_open("sc-dict", …)` 读词典到 arena → `nb_lib_open_req("superchinese.nbl")`
→ 对若干拼音查询，把候选（UTF-8）与消费长度写入 `result.txt`，并跑 1000 次
`zhongguo` 查询（标记 `m0`/`m1` 供宿主计时）。

```bash
make            # -> build/scdemo.hpappdir/
nb-pkg deploy .. scdemo --device <盘>   # 自动装上两个依赖
```
