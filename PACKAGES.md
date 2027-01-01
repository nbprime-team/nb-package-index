# 包模型（nb-package-index）

> ⚠️ AI 生成 / 辅助创作：DeepSeek V4.1 Flash（已人工审查）

本仓库分两部分：**分发的包**（`packages/`）与**源码**（`src/`）。

包目录的形状就是设备上的寻址单位：`packages/<kind>/<name>/<version>/`。

## 三种包

| kind | 载荷 | 部署到 | 说明 |
|---|---|---|---|
| `app` | `payload/<name>.hpappdir/`（单个目录）：`main.py` + `<name>.nbe` + 资源。**不含库** | `C:\DATA\<name>.hpappdir\` | 应用。依赖写在 `requires` 里，部署时解析 |
| `lib` | `payload/<name>.nbl`（可带私有文件） | `C:\nblibs\<name>\<version>\` | 共享库。放在 **DATA 之外**——DATA 会被系统"清内存"清掉 |
| `res` | 原生格式的资源文件（字体、图像、数据） | `C:\nbres\<name>\<version>\` | 共享资源。格式不重编码，由读它的库按内容嗅探 |

**payload 里只放单一产物**：应用是一个 `<name>.hpappdir/` 目录，库是一个
`.nbl` 文件，资源是原文件。运行时不用的东西（`deps.txt`、`src/`、说明）放在
payload 外面。

**版本可共存**：`<name>/<version>/` 是设备上的目录形状，同一库的不同版本可以
并存。**包版本一律三段 `MAJ.MIN.PATCH`**：`MAJ.MIN` 是 API 版本（版本化头文件
`include/<lib>/<M>.<m>/` 与 ABI ledger 按精确 minor 冻结），`PATCH` 是完全兼容的
包修订。调用方写 `requires = nmd-1.0`（API 版本；也可写 `nmd-1.0.2` 表示要求
PATCH ≥ 2）：默认取同 `MAJ.MIN` 最高的 PATCH，`MIN` 要 `--allow-minor` 显式
放行，`MAJ` 永不跨越。装好的版本列表由部署工具写在 `<name>/versions`，装载器
读它来选（同 MAJ.MIN 的 PATCH 取最高；精确族不在时才回退到更高 MIN），不需要
枚举目录。

**两种后缀，不再混用**：应用映像 `.nbe`（nb executable），模块 `.nbl`（nb
library）。`.nso` 是历史后缀，装载器仍然认，但新构建不产出。

**应用里不打包库**。`MODULES :=` 只用来生成 `deps.txt`：应用包含的版本化头
`<lib/M.m/...>` 决定 required API（精确 minor），并与构建用的模块二进制交叉
校验；没有版本化头的老应用退回模块容器头里的 `api_version`。要发私有库（只给一个应用用）时
`BUNDLE_MODULES=1`，模块会拷进应用目录——装载器先找应用目录，所以私有库
优先于同名共享库。

旧模型（`sys/` 核心区 + 薄入口 + legacy 树 + `pyapp`/`upsilon`）已删除：那是为
"应用是一个裸 `.elf`、模块要共享"的格式设计的；现在的应用自包含，再拆成
"核心区 + 入口"只会把一份东西拆成两处，并让"拷一个目录就能跑"失效。

## pkg.cfg

```ini
name = nb-markdown
version = 0.1
kind = app               # app | lib | res
license = MIT            # **必填**：原创 MIT；移植/嵌入资源见 LICENSE-POLICY.md
payload = payload        # 载荷目录（相对包根）
entry = nb-markdown.nbe  # app：入口映像，必须在 payload 里
lib = nmd.nbl            # lib：模块文件，必须在 payload 里
provides = nb-markdown
requires = nmd-1.0       # 依赖的库，**必须带版本**，可多个（空格或逗号分隔）
source = https://github.com/nbprime-team/nb-markdown   # 大应用指向源码仓库
description = …
```

校验规则（`nb-pkg verify`）：

- `name` 小写字母/数字/连字符，`version` 为 `MAJ.MIN`；
- `app` 载荷必须有 `main.py`，`entry` 以 `.nbe` 结尾；`lib` 的 `lib` 以 `.nbl`
  结尾；`res` 的 `payload/` 非空；
- 目录名必须就是 `<name>/<version>/`（与清单一致）；
- `requires` 的每一项必须是 `<name>-<version>`，且**能在索引里解析到**（同 major、
  minor ≥ required 的版本存在）——写错版本或指向不存在的库会直接报错；
- `license` 必填，逗号分隔，token 必须在白名单里（见 `LICENSE-POLICY.md`：
  原创 MIT；移植作品用兼容许可证；Unifont 等嵌入资源用其专用许可证）；
- `hashes.txt` 里每个文件都必须存在且哈希相符。

**依赖是显式的**：`nb-pkg deploy` 会自动把 `requires` 里的库/资源一并装上（即使
没有选中它），所以"只装应用"不会得到"图标在、打不开"。

## 现在有什么（22 个包）

**应用（10）**

| 包 | 说明 |
|---|---|
| `nb-markdown` | Markdown 阅读器。依赖 `nmd-1.0`；源码在 `nb-markdown` 仓库（`source` 字段） |
| `cube3d` | 3D 线框立方体，触摸拖动旋转 |
| `graph` | 函数绘图 |
| `paint` | 触摸绘图板 |
| `suika` | 合成大西瓜 |
| `keymon` | 键码标定：按几个键即可确认 `NB_KEY_*` 的实测值 |
| `scdemo` | 拼音输入法库的示例入口：依赖 `superchinese-1.0` 与 `sc-dict-1.0`；应用源码只包含版本化头 `<superchinese/1.0/superchinese.h>` |
| `scgui` | 拼音输入法 GUI（原版触摸输入逻辑：虚拟键盘/候选/输入框/下拉/符号面板） |
| `tccdemo` | TCC 演示：编译 C 程序并链接运行时，然后装载执行 |
| `luademo` | Lua 演示：写脚本文件并运行，显示脚本输出 |

**共享资源（4）**

| 包 | 说明 |
|---|---|
| `prime-sans` | Prime Sans 字体（Regular/Bold/Mono，从固件提取的 TrueType）。部署到 `C:\nbres\prime-sans\1.0\` |
| `sc-dict` | SuperChinese 词典（`dict.bin` v1.0.2，222 KB）。部署到 `C:\nbres\sc-dict\1.0\` |
| `sc-font` | SuperChinese 字形表（unifont 16x16 点阵，5909 字，236 KB） |
| `tcc-rt` | TCC 编译程序的运行时目标文件（rt_core/rt_svc/rt_aeabi/rt_math） |

**共享库（8）**

| 库 | 说明 |
|---|---|
| `nmd` | nmarkdown 引擎（`nb-markdown` 的依赖） |
| `nb-freetype` | FreeType 2.14 裁剪版渲染器 |
| `nbfont` | 统一字体服务：同一接口服务 SCF1 点阵与 TTF（TTF 走 nb-freetype） |
| `nbui` | 控件库（不含 FreeType） |
| `nblua` | Lua 5.4.7 解释器（模块形态） |
| `nbtcc` | TCC 0.9.28 编译器（模块形态）：`compile()` 把 C 源码编译为 ELF |
| `libmath` | 零重定位样板（容器与装载的最小形态） |
| `superchinese` | SuperChinese 拼音输入法引擎（模块形态）：`sc_query()` 返回候选与消费长度 |

## 生成器（`nb-pkg` 仓库）

```bash
git clone https://github.com/nbprime-team/nb-pkg.git
cd nb-pkg
./nb-pkg verify  ../nb-package-index              # 校验清单/哈希/载荷形态
./nb-pkg list    ../nb-package-index
./nb-pkg install ../nb-package-index out          # out/apps/*.hpappdir + out/nblibs/*.nbl
./nb-pkg bundle  ../nb-package-index nmd out/nmd.nbl
./nb-pkg deploy  ../nb-package-index --all        # 写到计算器盘
./nb-pkg status  ../nb-package-index
```

## 安装 / 更新 / 卸载

部署是**整目录替换**，不是逐文件合并：

1. 先落到 `<DATA>\.nb-pkg-staging\`；
2. 库先搬（应用可能依赖它）：`<DATA>\nblibs\<name>.nbl`；
3. 应用整目录替换：`<DATA>\<name>.hpappdir\`（先删旧目录，避免残留旧文件）；
4. 删 staging。

- **更新**：换版本 = 重发同名目录；`nb-pkg.txt` 记录 name/version，`status` 据此判断。
- **卸载**：删 `<name>.hpappdir` 或 `nblibs\<name>.nbl` 即可，没有注册表要改。
- **为什么整目录替换**：`.hpappdir` 少一个文件在设备上就是"图标在、打不开"；
  合并式更新会留下上一版的旧模块，而旧模块可能和新应用版本不匹配。

## 兼容性

- `src/apps/` 下的源码目录保留，可直接 `make` 出 `.hpappdir`；
  包里的载荷就是从这些构建产物复制来的。
- 包管理器不再区分"核心区/入口"：一个应用就是一个目录，库在 `C:\nblibs`。
- **小应用**（`cube3d`/`graph`/`paint`/`suika`/`keymon`）源码就在本仓库的
  `src/apps/` 下，包直接放这里；**大应用**（`nb-markdown` 等）源码在
  独立仓库，包里用 `source = <仓库地址>` 指过去，索引里只放载荷。
- **远端载荷**：包可以只放清单，`payload_url` 指向 zip；`nb-pkg fetch` 下载后用
  `hashes.txt` 校验。也可以不写 `payload_url`，改用索引根的 `base.txt`
  （一行前缀），地址按 `<base>/<name>-<version>.zip` 拼出来。

### 大应用与远端载荷（`payload_url`）

"所有应用都必须能包管理安装"，包括两类不能/不宜把载荷放在本索引里的包：

| 类型 | 例 | 索引里有什么 | 安装时发生什么 |
|---|---|---|---|
| **许可证不兼容**（GPL 等） | `sanguosha`（GPL-3.0） | `pkg.cfg`（`license = GPL-3.0`、`payload_url`）+ `hashes.txt`，**无 `payload/`** | `nb-pkg deploy . sanguosha` → 从 `payload_url` 下载 zip → 解到 `~/.cache/nb-pkg/payloads/sanguosha-1.0/` → 逐文件比 `hashes.txt` → 当普通 app 装上（连同 `requires` 的依赖） |
| **大型独立仓库应用** | `nbcode`（已转 `payload_url` → nb-code 的 Release `v1.0`） | 同左：`pkg.cfg`（`payload_url`）+ `hashes.txt`，**无 `payload/`** | 同左（下载 → 校验 → 安装） |
| **大型独立仓库应用（尚未发 release）** | `nb-markdown` | 本地 `payload/` + `hashes.txt` | 本地安装；源码仓库发 release 后按 `nbcode` 的样子改 `payload_url` 并删掉 `payload/` |

`nb pkg-check`（`sync_payload.py --check`）对两种形态都管：本地 payload 逐字节比 `build/`；
`payload_url` 包拿 `build/` 比 `hashes.txt`（改了源码就得发新 release 并更新 `hashes.txt`）。

规则：

- `payload_url` 的 zip 内路径**相对载荷根**（`<name>.hpappdir/...` 或 `<name>.nbl`），
  与本地 `payload/` 的形状一致；`hashes.txt` 必须随清单一起提交，它是下载后唯一的校验依据，
  **没有 `hashes.txt` 的 `payload_url` 包 `verify` 直接报错**。
- 下载后哈希不符 → `nb-pkg` 拒绝安装，**一个字节都不写**到设备（`deploy` 先把所有远端包
  下载 + 校验完，再动设备）。
- `--offline`（`deploy` / `install` / `bundle`）禁止联网，本地没缓存的远端包直接报错。
- `verify` 默认不联网，对远端包只报 `WARN`；`verify --fetch` 会真的下载并校验一遍（发布前 / CI 用）。
- release 资产不存在时地址就是 404：`nb-pkg deploy` 会明确报"下载失败"，不会装错东西。
  **发 release 是人要做的事**：给 `<name>-<ver>.zip` 打 tag `v<ver>` 并上传到对应仓库。
## 命名与去重规则

**1. 受 nb-pkg 管理的包一律以 `nb-` 开头。** 目录名 = `<name>-<version>`，
`pkg.cfg` 的 `name` 必须与目录前缀一致。

| 现状 | 规范名 |
|---|---|
| `cube3d` `graph` `paint` `suika` `keymon` | `nb-cube3d` `nb-graph` `nb-paint` `nb-suika` `nb-keymon` |
| `nmd` `nb-freetype` `nbui` `nblua` `libmath` | `nb-nmd` `nb-freetype` `nb-nbui` `nb-lua` `nb-libmath` |

> **迁移未做**：改名会同时改动 `main.py` 里烧进去的 `APP` 名、载荷内部的文件名
> 和 `requires`，而 `verify` 只校验哈希、发现不了这种不一致。必须一次性改完并
> 上机验证。在那之前，**新包必须用 `nb-`**。

**2. 每类应用只保留最新、最标准的一份。** 旧版本不进 `legacy/`（那里只放
未移植的候选应用），直接删除；需要历史就查包的 git 历史。

包里的载荷必须能由本仓库的源码或 `source` 指向的仓库重新构建出来；构建不出来
的包不要留在索引里。
