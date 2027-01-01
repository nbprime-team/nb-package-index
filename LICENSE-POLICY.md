# 许可政策（1.0）

> AI 生成 / 辅助创作：DeepSeek V4.1 Flash（未人工审查）

三条硬规则，包索引、各源码仓库、嵌入资源都按这个来：

1. **原创作品 → MIT。**
   各仓库里我们自己写的代码 / 文档默认 MIT（见仓库根的 `LICENSE`，版权 `Nbprime`）。

2. **移植作品 → 必须使用兼容的许可证。**
   移植 / 引入的第三方代码用它自己的许可证（必须与 MIT 兼容），并在仓库的
   `LICENSE` / `NOTICE` 里写明。已确认的：

   | 来源 | 许可 |
   |---|---|
   | TinyCC（`nb-lang/tcc`、`prime-tcc`，`nbtcc`、`tcc-rt`） | LGPL-2.1 |
   | FreeType（`nb-freetype`） | FTL（或 GPL-2.0） |
   | Lua 5.4、openlibm（`nblua`） | MIT |
   | md4c、HarfBuzz（`nmd`） | MIT / Old MIT |

   **GPL 代码不进 MIT 仓库**：三国杀（GPLv3）单独仓库 `nb-sanguosha`。
   它在索引里**只以链接形式出现**：`packages/apps/sanguosha/1.0.0/` 只有
   `pkg.cfg`（`license = GPL-3.0`）+ `hashes.txt`，**没有本地 `payload/`**，
   `payload_url` 指向 `nb-sanguosha` 的 GitHub Releases 资产。`nb-pkg deploy . sanguosha`
   会从那里下载、按 `hashes.txt` 校验后安装；索引仓库本身不分发任何 GPL 内容。
   这个规则对所有"许可证与 MIT 不兼容"的包一样适用：**清单 + 哈希在索引，载荷在
   它自己的仓库的 release**。

3. **嵌入资源 → 用其专用许可证。**
   Unifont 之类的资源不能只写 MIT，要写它们自己的：

   | 资源 | 许可 token |
   |---|---|
   | GNU Unifont 位图（`nbcode` 字模、`sc-font`） | `OFL-1.1`（SIL Open Font License 1.1） |
   | HP Prime 固件里提取的字体（`prime-sans`） | `HP-Prime`（专有；再分发需确认） |

## 版本规则（1.0）

详见 `nb-pkg/README.md`：「PATCH 自动取最高、MIN 用 `--allow-minor` 显式放行、
MAJ 永不跨越」；每个 `MAJ.MIN` 有资源阈值，PATCH 不超阈值，超阈值但 API 不变升 MIN，
改 API 升 MAJ。`pkg.cfg` 的版本写三段 `MAJ.MIN.PATCH`，已发布版本不可变、打 tag 可追溯。

## 包清单里的 `license` 字段

`pkg.cfg` 的 **`license` 必填**，逗号分隔可写多个（原创 + 嵌入资源）：

```ini
license = MIT, OFL-1.1                 # 例：nbcode = 自有 MIT + 嵌入 Unifont（OFL）
```

白名单在 `nb-pkg` 的 `nb_pkg/manifest.py`（`LICENSES`）：`MIT`、`LGPL-2.1`、`FTL`、
`GPL-2.0`、`GPL-3.0`、`OFL-1.1`、`GPL-2.0+font-exception`、`HP-Prime`。
（Unifont 用 `OFL-1.1`。）
`nb-pkg verify` 会在缺字段或 token 不在白名单时直接报错；`nb-pkg list` 会显示它。
