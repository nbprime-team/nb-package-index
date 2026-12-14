# src —— 小应用源码

这里放**源码**，产物在 `../packages/apps/`。分界很简单：

| 目录 | 是什么 |
|---|---|
| `apps/` | 用户会真正用的应用（完整功能、错误处理、自我退出），每个目录 `make` 出一个 `.hpappdir` |
| `libs/` | 库的源码（目前为空：模块源码都在各自仓库，如 `nb-freetype/`、`nb-markdown/`） |

单类 API 示例在 `toolchain/examples/`；索引维护脚本在 `../scripts/`；
不稳定实验在 `../experiments/`（**不要装**）。

## 从源码到包

```bash
cd apps/cube3d && make            # -> build/cube3d.hpappdir/
# 把 build/cube3d.hpappdir/ 复制成 ../packages/apps/cube3d-<ver>/payload/
cd ../../.. && ./nb-pkg hash nb-package-index --write
```
