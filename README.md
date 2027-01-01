# nb-package-index

> ⚠️ **DeepSeek V4.1 Flash AI 生成 / 辅助创作（已人工审查）**。审查清单见 `UNAUDITED.md`

分发的包与小应用源码。**分发物和源码分开**：`packages/` 是能直接装进计算器的
东西，`src/` 是构建出它们的东西。

## 从这里开始

1. 先读 **[PACKAGES.md](PACKAGES.md)**：包模型（`app` / `lib` / `res`）、`pkg.cfg`
   字段、校验规则；
2. 想装包：`../nb-pkg/nb-pkg list .` 看清单，`../nb-pkg/nb-pkg deploy . <name>`
   装机（见「部署」）；
3. 想加 / 改包：先看「从源码到包」，再对照 `REPO_LAYOUT.md` 决定放
   `src/apps` 还是 `src/libs`；
4. 提交前：`../toolchain/tools/nb pkg-check`（`nb-pkg verify` + 索引与源码是否一致）。

## 目录

| 路径 | 是什么 |
|---|---|
| `packages/apps/<name>/<version>/` | 应用包：`payload/<name>.hpappdir/` |
| `packages/libs/<name>/<version>/` | 库包：`payload/<name>.nbl` |
| `packages/res/<name>/<version>/` | 资源包：原生格式文件（字体、图像、数据） |
| `src/apps/` | 小应用源码，每个目录 `make` 出一个 `.hpappdir` |
| `src/libs/` | 库源码（`superchinese`：拼音输入法引擎） |
| `scripts/` | 索引维护脚本（图标、示例同步） |
| `experiments/` | 不稳定实验，**不要装** |
| `resources/` | 运行时资源（如 Prime Sans 参考副本） |

包模型、`pkg.cfg` 字段、校验规则见 **[PACKAGES.md](PACKAGES.md)**；
仓库职责划分见 **[REPO_LAYOUT.md](REPO_LAYOUT.md)**。

## 现在有什么

| 包 | 版本 | 依赖 | 说明 |
|---|---|---|---|
| `sanguosha` | 1.0.0 | `nblua-1.4`, `nbfont-1.0`, `prime-sans-1.0` | 三国杀（**GPL-3.0**，源码在 `nb-sanguosha` 仓库）。索引里只有清单 + `hashes.txt`，载荷从该仓库的 GitHub Releases 下载（`payload_url`） |
| `nbcode` | 1.0.0 | `nblua-1.0`, `nbtcc-1.0`, `tcc-rt-1.0`, `superchinese-1.1`, `sc-dict-1.0`, `nbfont-1.0`, `sc-font-1.0`, `nbterm-1.0` | nbCode：C 代码编辑器（源码在 `nb-code` 仓库） |
| `nb-markdown` | 0.1.0 | `nmd-1.0` | Markdown 阅读器（源码在 `nb-markdown` 仓库） |
| `cube3d` | 1.0.0 | — | 3D 线框立方体，触摸拖动旋转 |
| `graph` | 1.0.0 | — | 函数绘图 |
| `paint` | 1.0.0 | — | 触摸绘图板 |
| `suika` | 1.0.0 | — | 合成大西瓜 |
| `keymon` | 1.0.0 | — | 键码标定 |
| `nmd` | 1.0.0 | — | nmarkdown 引擎（库） |
| `nb-freetype` | 1.0.0 | — | FreeType 渲染器（库） |
| `nbui` | 1.0.0 | — | 控件库（库） |
| `nblua` | 1.0.0 / 1.3.0 / 1.4.0 | — | Lua 5.4.7 解释器（库） |
| `nbfont` | 1.0.0 | `nb-freetype-1.0` | 统一字体服务（库） |
| `nbtcc` | 1.0.0 | — | TCC 0.9.28 编译器（库） |
| `nbterm` | 1.0.0 | — | 终端（类 bash）模块（库） |
| `libmath` | 0.1.0 | — | 零重定位样板（库） |
| `prime-sans` | 1.0.0 | — | Prime Sans 字体（资源，`C:\nbres\`） |
| `sc-dict` | 1.0.0 | — | SuperChinese 词典（资源） |
| `sc-font` | 1.0.0 | — | SuperChinese 字形表（资源） |
| `tcc-rt` | 1.0.0 | — | TCC 运行时目标文件（资源） |
| `superchinese` | 1.0.0 / 1.1.0 | — | 拼音输入法引擎（库） |
| `scdemo` | 1.0.0 | `superchinese-1.0`, `sc-dict-1.0` | 拼音输入法库的示例入口 |
| `scgui` | 1.0.0 | `superchinese-1.0`, `sc-dict-1.0`, `sc-font-1.0`, `nbfont-1.0` | 拼音输入法 GUI（触摸） |
| `tccdemo` | 1.0.0 | `nbtcc-1.0`, `tcc-rt-1.0` | TCC 演示（编译并执行） |
| `luademo` | 1.0.0 | `nblua-1.0` | Lua 演示（写脚本并运行） |

同名包可以多个版本并存（`packages/<kind>/<name>/<MAJ.MIN.PATCH>/`），上表只列包名；
权威清单以 `../nb-pkg/nb-pkg list .` 为准。**包版本一律写三段 MAJ.MIN.PATCH**：
`MAJ.MIN` 是 API 版本（版本化头文件与 ABI ledger 按它冻结），`PATCH` 是包修订号
（完全兼容的 bugfix/体积优化/哈希更新）。升级规则：`PATCH` 自动取最高、`MIN`
要 `deploy --allow-minor` 显式放行、`MAJ` 永不跨越；已发布版本不可变、默认多版本
共存（详见 `../nb-pkg/README.md`）。

## 从源码到包

```bash
cd src/apps/cube3d && make            # -> build/cube3d.hpappdir/
# 复制到 packages/apps/cube3d/1.0.0/payload/cube3d.hpappdir/
cd ../../.. && ../nb-pkg/nb-pkg hash . --write     # 重算哈希
../nb-pkg/nb-pkg verify .                          # 校验
```

源码在**别的仓库**里的应用（如 nbcode）用 `scripts/sync_payload.py`，一步完成
"构建 → 整目录替换 payload → 重算哈希 → 校验"：

```bash
python3 scripts/sync_payload.py            # 默认 nbcode：从 ../nb-code/build 同步
python3 scripts/sync_payload.py --check    # 只比较不写（CI / 提交前用，不一致则退出 1）
python3 scripts/sync_payload.py <name> <ver> <src_dir> [appdir]   # 其它应用
```

`../toolchain/tools/nb pkg-check` 会把 `--check` 跑在索引里的所有应用上，再跑
`nb-pkg verify`。**提交源码改动后、部署前先跑它**：`verify` 0 error 只说明索引
没被改坏，不说明索引 == 源码。

## 部署

```bash
../nb-pkg/nb-pkg deploy . nb-markdown     # 自动带上 nmd
```

应用 → `C:\DATA\<name>.hpappdir\`；库 → `C:\nblibs\<name>\<version>\`；资源 →
`C:\nbres\<name>\<version>\`（后两者在 DATA 之外，系统"清内存"不会删）。

## 许可

本仓库 `LICENSE` 是 MIT（`Copyright (c) 2026 Nbprime`）。索引里的包**各自随源码的
许可**：例如 `nblua`（Lua 5.4.7，MIT）、`nbtcc`（TCC 0.9.28，LGPL-2.1）、
`nb-freetype`（FreeType，FTL）、`nmd`（md4c MIT + HarfBuzz "Old MIT"），
详见对应源码仓库的 `LICENSE`。

**GPLv3 的 `sanguosha` 只以链接形式出现**：源码与载荷在 `nb-sanguosha` 仓库，
本索引里的 `packages/apps/sanguosha/1.0.0/` 只有 `pkg.cfg`（`license = GPL-3.0`）和
`hashes.txt`，`payload_url` 指向那个仓库的 release 资产——MIT 的索引不收录、也不
分发 GPL 内容，但 `nb-pkg deploy . sanguosha` 照样能装（下载 → 校验 → 安装）。
详见 `LICENSE-POLICY.md` 与 `PACKAGES.md`「大应用与远端载荷」。另注意 `packages/res/prime-sans` 的字体是从 HP 固件中
提取的（见 `resources/prime-sans/readme.md`），再分发前需确认固件许可。
