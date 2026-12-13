# 仓库划分

> ⚠️ **DeepSeek V4.1 Flash AI 生成 / 辅助创作（LCD 已人工审查）**

## 决定

- **小应用**（源码在本仓库 `src/apps/` 下）：包直接放本仓库 `packages/apps/`，
  与源码同一套构建/发布流程，单独开仓库只会增加维护面。
- **大应用**（源码在独立仓库）：本仓库只放载荷与清单，`pkg.cfg` 用
  `source = <仓库地址>` 指过去。

## 归属

| 仓库 | 负责 | 不负责 |
|---|---|---|
| `nb-package-index`（本仓库） | 分发的包（`packages/apps`、`packages/libs`）、小应用源码（`src/`）、索引脚本 | 工具代码、SDK、大应用源码 |
| `nb-pkg` | 校验 / 生成 / 下载 / 部署 / 诊断工具 | 任何应用或载荷 |
| `toolchain` | 交叉工具链、SDK、构建模板、ABI ledger、构建门禁、`nb` 入口 | 应用、包清单 |
| `nb-lang` | Lua 模块、Lua/TCC 的收拢点 | 其他应用的包 |
| `nb-markdown` / `nb-code` / `nb-manager` / `nb-freetype` | 各自源码与发布 | 索引里的其他包 |

## 应用清单（自成一体，改动前先看各自 README）

| 应用 | 位置 | 入口 | 输入 | 内存 | 状态 |
|---|---|---|---|---|---|
| nbCode 编辑器 | `nb-code/` | `nb_entry`→`nb_run` | 自带 `nb-code/port/nb_input_fw.c` | 自带 arena | 可用 |
| Lua 5.4.7 | `nb-lang/prime-lua/` | `plua_entry` | 自带 `nb-lang/prime-lua/port/plua_input.c` | 固件堆 | 可用 |
| TCC 0.9.27 | `nb-lang/prime-tcc/` | `_start` | `hp_input_svc` | 固件堆 | 可用 |
| 文件管理器 | `nb-manager/` | `AppMain`（外部 g1sdk） | 自带 | newlib-nano | **不可构建**：`../g1sdk` 缺失 |
| FreeType 渲染器 | `nb-freetype/` | 模块 `nbfreetype_*` | 宿主注入 | 宿主 arena | 可用 |
| nmarkdown 引擎 | `nb-markdown/` | 模块 `nmd_run` | 宿主表 | 宿主 arena | 可用 |

这六个都**早于** `nbapp` 规范（无 `nb_main`，部分直接用固件堆）。新应用一律走
`nbapp`，不再增加这一类。
