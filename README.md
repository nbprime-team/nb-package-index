# nb-package-index

> ⚠️ **DeepSeek V4.1 Flash AI 生成 / 辅助创作（LCD 已人工审查）**。审查清单见 `UNAUDITED.md`

分发的包与小应用源码。**分发物和源码分开**：`packages/` 是能直接装进计算器的
东西，`src/` 是构建出它们的东西。

## 目录

| 路径 | 是什么 |
|---|---|
| `packages/apps/` | 应用包：`<name>-<ver>/payload/<name>.hpappdir/` |
| `packages/libs/` | 库包：`<name>-<ver>/payload/<name>.nbl` |
| `src/apps/` | 小应用源码，每个目录 `make` 出一个 `.hpappdir` |
| `src/libs/` | 库源码（目前为空：模块源码都在各自仓库） |
| `scripts/` | 索引维护脚本（图标、示例同步） |
| `experiments/` | 不稳定实验，**不要装** |
| `resources/` | 运行时资源（如 Prime Sans 参考副本） |

包模型、`pkg.cfg` 字段、校验规则见 **[PACKAGES.md](PACKAGES.md)**；
仓库职责划分见 **[REPO_LAYOUT.md](REPO_LAYOUT.md)**。

## 现在有什么

| 包 | 版本 | 依赖 | 说明 |
|---|---|---|---|
| `nb-markdown` | 0.1 | `nmd-1.0` | Markdown 阅读器（源码在 `nb-markdown` 仓库） |
| `cube3d` | 1.0 | — | 3D 线框立方体，触摸拖动旋转 |
| `graph` | 1.0 | — | 函数绘图 |
| `paint` | 1.0 | — | 触摸绘图板 |
| `suika` | 1.0 | — | 合成大西瓜 |
| `keymon` | 1.0 | — | 键码标定 |
| `nmd` | 1.0 | — | nmarkdown 引擎（库） |
| `nb-freetype` | 1.0 | — | FreeType 渲染器（库） |
| `nbui` | 1.0 | — | 控件库（库） |
| `nblua` | 1.0 | — | Lua 5.4.7 解释器（库） |
| `libmath` | 0.1 | — | 零重定位样板（库） |

## 从源码到包

```bash
cd src/apps/cube3d && make            # -> build/cube3d.hpappdir/
# 复制到 packages/apps/cube3d-1.0/payload/cube3d.hpappdir/
cd ../../.. && ../nb-pkg/nb-pkg hash . --write     # 重算哈希
../nb-pkg/nb-pkg verify .                          # 校验
```

## 部署

```bash
../nb-pkg/nb-pkg deploy . nb-markdown     # 自动带上 nmd
```

应用 → `C:\DATA\<name>.hpappdir\`；库 → `C:\nblibs\<name>.nbl`（DATA 之外，
系统"清内存"不会删）。
