# 包模型（nb-package-index）

> ⚠️ AI 生成 / 辅助创作：DeepSeek V4.1 Flash（未人工审查）

本仓库以**包**为基本单位；`examples/` 仍保留 `.hpappdir` 作为教学示例。

## 三层

| 层 | 位置 | 谁用 | 形态 |
|---|---|---|---|
| 核心区 | 计算器 `C:\DATA\sys\` | 所有入口共享 | `<bin|lib>/<name>-<ver>/` + `core.db` |
| 包入口 | `C:\DATA\<name>.hpappdir\` | 包管理器 / 命令行 | 只有 `main.py` + 元数据/图标 |
| 自包含包 | `C:\DATA\<name>.hpappdir\` | 直接拷给别人 | 入口 + payload |
| 源 | 本仓库 `packages/<name>-<ver>/` | 开发者 | `pkg.cfg` + payload（`src/` 不发布） |

## pkg.cfg

```ini
name = lua
version = 0.1
kind = lib            # app | tool | lib | pyapp
abi = hpconfig        # shell | hpconfig | plua
entry = lib/lua.elf   # app/tool 的入口（相对包根）
lib = lib/lua.elf     # lib 的载荷
exports = lua,plua    # lib 允许导出的符号前缀
provides = lua        # 命令名（可被 shell 直接调用）
requires = lua-0.1
payload_url = https://…   # 大载荷不入库时指向 release
```

- `kind=pyapp`：payload 是 MicroPython 应用（`main.py`/`*.py` + 元数据），由 Python 启动器运行；包管理器只负责存放/安装。
- `payload_url`：仓库不放的大二进制（tcc/lua）从这里取。

## 生成器（`nb-pkg` 仓库）

```bash
git clone https://github.com/nbprime-team/nb-pkg.git
./nb-pkg install ../nb-package-index out     # sys + 全部入口
./nb-pkg bundle  ../nb-package-index hello out/hello.hpappdir
./nb-pkg verify  ../nb-package-index         # CI 同款校验
```

薄入口的 `main.py` 指向 `C:\DATA\sys\bin\<name>-<ver>\<elf>`；自包含形态的
`main.py` 指向同目录的 ELF。两者都复用 `packages/sh-0.2/main.py` 的加载器，
所以入口行为与终端一致。

## 安装 / 更新 / 回滚 / 卸载

1. 解包到 `sys\.staging\<name>-<ver>\`，逐文件校验；
2. 复制到 `sys\<bin|lib>\<name>-<ver>\`；
3. 写 `core.db`（写临时文件后整体覆盖，失败回滚）；
4. 生成/更新入口壳；
5. 删除 staging（启动时清理残留）。

- **更新**：新旧版本目录并存，改 `core.db` 指针即可；保留上一版用于回滚。
- **回滚**：把 `core.db` 指回旧版本，重启入口。
- **卸载**：删入口 → 引用计数减一 → 为 0 才删核心目录。
- **没有 `rename`**：所有"原子"都靠"临时文件 + 校验 + 覆盖 + 启动清理"模拟。

## 兼容性

- `examples/` 不动，仍然是可以直接拷进计算器的 `.hpappdir`。
- 任何包都能用 `pack.py bundle` 导出为自包含 `.hpappdir`；releases 可只发这个。
- 旧的 `staging/` 已迁入 `packages/`；`prime-code` / `prime-file-manager` 为 `kind=pyapp`，
  `prime-markdown` / `runelf` 为 `kind=app`（载荷在包内 `payload/` 或根目录）。

## 命名与去重规则

**1. 受 nb-pkg 管理的包一律以 `nb-` 开头。** 目录名 = `<name>-<version>`，
`pkg.cfg` 的 `name` 必须与目录前缀一致。

| 现在的名字 | 规范名 |
|---|---|
| `cube3d` `graph` `paint` `suika` `hello` `demo` | `nb-cube3d` `nb-graph` `nb-paint` `nb-suika` `nb-hello` `nb-demo` |
| `keymon` `echotool` `logtool` `fwfont` `libdemo` | `nb-keymon` `nb-echotool` `nb-logtool` `nb-fwfont` `nb-libdemo` |
| `nbcode` `runelf` `sh` | `nb-code` `nb-runelf` `nb-sh` |
| `prime-code` `prime-file-manager` `prime-markdown` `primetex` `primetex-diag` | `nb-code` `nb-manager` `nb-markdown` `nb-tex` `nb-tex-diag` |
| `lua` `luahr` `tcc` | `nb-lua` `nb-lua-hr` `nb-tcc` |

> **迁移未做，且不能分两次做**：改名同时改动 `main.py` 里烧进去的 `APP` 名、
> 载荷内部的文件名和 5 处 `requires`，而 `verify` 只校验哈希、发现不了这种
> 不一致。必须一次性改完并上机验证。在那之前，**新包必须用 `nb-`**。

**2. 每类应用只保留最新、最标准的一份。** 旧版本不进 `legacy/`（那里只放被推翻
的方案），直接删除；需要历史就查包的 git 历史。

| 类别 | 保留 | 已删除 |
|---|---|---|
| Markdown | `nb-markdown/`（源码仓库）+ `primemarkdown-upsilon-1.0`（Upsilon 形态） | `prime-markdown-0.1`（25 MB 陈旧快照，源码已分叉，无法刷新） |
| 代码编辑器 | `nbcode-1.0` | `prime-code-0.2`（待迁移，迁移前不要同时装） |
