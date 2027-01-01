# 包模型（nb-package-index）

> ⚠️ **AI 生成 / 辅助创作：DeepSeek V4.1 Flash（已人工审查）**

仓库分两部分：**分发的包**（`packages/`）与**源码**（`src/`）。
包目录的形状就是设备上的寻址单位：`packages/<kind>/<name>/<MAJ.MIN.PATCH>/`。

## 三种包

| kind | 载荷 | 部署到 | 说明 |
|---|---|---|---|
| `app` | `payload/<name>.hpappdir/`（`main.py` + `<name>.nbe` + 元数据/图标，**不含库**） | `C:\DATA\<name>.hpappdir\` | 应用。依赖写在 `requires`，部署时解析 |
| `lib` | `payload/<name>.nbl` | `C:\nblibs\<name>\<version>\` | 共享库（DATA 之外，系统“清内存”不会删） |
| `res` | 原生格式文件（字体、图像、数据） | `C:\nbres\<name>\<version>\` | 共享资源，格式不重编码 |

payload 里只放运行时产物；`deps.txt`、源码、说明放在 payload 外。
应用映像后缀 `.nbe`，模块 `.nbl`；`lib` 里若需要应用私有文件，可随模块一起放在 `payload/`。
私有库用 `BUNDLE_MODULES=1` 拷进应用目录——装载器先找应用目录，所以私有库优先于同名共享库。

## 版本与依赖

- **包版本一律三段 `MAJ.MIN.PATCH`**：`MAJ.MIN` 是 API 版本（版本化头
  `include/<lib>/<M>.<m>/` 与 `toolchain/abi/<module>.json` 按精确 minor 冻结，
  入口只追加）；`PATCH` 是完全兼容修订（bugfix / 体积优化 / 哈希）。
- `requires = <name>-<MAJ.MIN>`，可带 PATCH 下限（如 `nmd-1.4.2`）。默认取同
  `MAJ.MIN` 最高 PATCH；MIN 用 `deploy --allow-minor` 显式放行；MAJ 永不跨越。
- `MODULES :=` 只用于生成 `deps.txt`：应用包含的版本化头 `<lib/M.m/...>` 决定
  required API（精确 minor），并与构建用的模块二进制交叉校验。
- 已装版本默认多版本共存、不自动删除；`deploy --prune` 才清理同 `MAJ.MIN` 的更旧
  PATCH。已发布版本不可变，修复发新 PATCH/MIN/MAJ。
- 完整规则见 `../nb-pkg/README.md` 与 `../toolchain/sdk/docs/VERSIONING.md`。

## pkg.cfg

```ini
name = nb-markdown
version = 0.2.0
kind = app               # app | lib | res
license = MIT            # 必填；移植/嵌入资源见 LICENSE-POLICY.md
payload = payload        # 载荷目录（相对包根）
entry = nb-markdown.nbe  # app：入口映像，必须在 payload 里
lib = nmd.nbl            # lib：模块文件，必须在 payload 里（app 不写）
provides = nb-markdown
requires = nmd-1.1       # 依赖的库/资源，必须带版本，可多个（空格或逗号分隔）
source = https://github.com/nbprime-team/nb-markdown   # 大应用指向源码仓库
description = …
```

校验规则（`nb-pkg verify`）：

- `name`：小写字母 / 数字 / `-`；`version`：`MAJ.MIN.PATCH`；`kind`：`app|lib|res`；
- `license` 必填，逗号分隔，token 在白名单（MIT / LGPL-2.1 / FTL / GPL-2.0 /
  GPL-3.0 / OFL-1.1 / GPL-2.0+font-exception / HP-Prime）；
- `app` 需要 `entry`（`.nbe`）且载荷为 `<name>.hpappdir/`（含 `main.py`）；
  `lib` 需要 `lib`（`.nbl`）；`res` 的 `payload/` 非空；路径必须相对包根；
- 目录名必须等于 `<name>/<version>/`；
- `requires` 每项为 `<name>-<version>`，且能在索引里解析到；
- `hashes.txt` 里每个文件必须存在且哈希相符。

依赖是显式的：`deploy` 自动把 `requires` 里的库/资源一并装上。

## 生成、部署与卸载

| 命令 | 作用 |
|---|---|
| `../nb-pkg/nb-pkg verify .` | 校验清单 / 哈希 / 载荷 / 依赖 |
| `../nb-pkg/nb-pkg list .` | 列出包 |
| `../nb-pkg/nb-pkg deploy . <name>` | 安装到设备（自动补齐依赖） |
| `../nb-pkg/nb-pkg deploy . <name> --dry-run` | 只算计划 |
| `../nb-pkg/nb-pkg install . out` | 离线产物：`out/apps/`、`out/nblibs/`、`out/nbres/` |
| `../nb-pkg/nb-pkg hash . --write` | 重算 hashes.txt（远端包跳过） |

部署是**整目录替换**，不是逐文件合并：

1. 先落到 `<DATA>\.nb-pkg-staging\`；
2. 应用 → `C:\DATA\<name>.hpappdir\`；库 → `C:\nblibs\<name>\<version>\`；
   资源 → `C:\nbres\<name>\<version>\`；已装版本写进 `<name>/versions`；
3. 应用目录写入 `nb-pkg.txt`（name / version），`status` 据此判断“已最新”。

更新 = 装新版本（默认保留旧版本）；卸载 = 删除应用目录，或删掉库/资源的版本目录并
从 `<name>/versions` 去掉该行。

## 远端载荷（`payload_url`）

许可证不兼容（如 GPL 的 `sanguosha`）或源码在独立仓库的大应用（如 `nbcode`）：
索引里只放 `pkg.cfg`（`payload_url`）+ `hashes.txt`，没有本地 `payload/`。

- zip 内路径相对载荷根（`<name>.hpappdir/...` 或 `<name>.nbl`）；
- release：仓库 tag `v<version>`，资产 `<name>-<version>.zip`；资产变了要发新版本；
- `hashes.txt` 必须随清单提交，是下载后唯一的校验依据；
- `deploy` 先下载并校验全部远端包，再动设备；哈希不符一个字节都不写；
- `--offline` 禁止联网；`verify --fetch` 会下载远端包并校验；
- 也可用索引根的 `base.txt`（一行前缀）代替 `payload_url`，地址按
  `<base>/<name>-<version>.zip` 拼出。

## 许可与命名

- 本索引 MIT；各包随源码许可证分发，规则见 `LICENSE-POLICY.md`；
- 包名：小写字母 / 数字 / `-`（新包建议 `nb-` 前缀）；
- 包里的载荷必须能由本仓库源码或 `source` 指向的仓库重新构建；构建不出来的不要留。
