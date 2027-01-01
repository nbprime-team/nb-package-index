#!/usr/bin/env python3
# AI 生成 / 辅助创作：DeepSeek V4.1 Flash（未人工审查）
"""sync_payload.py -- 把源码仓库的构建产物同步进包索引的 payload/。

为什么要有这个脚本
------------------
索引里的 `packages/apps/<name>/<ver>/payload/` 是**构建产物的拷贝**。
以前是手工 copy：改了源码却忘了同步索引，`nb-pkg deploy` 装到真机上的还是
旧构建，而且 `verify` 一样 0 error（哈希只保证"索引没被改动"，不保证
"索引 == 源码"）。这个脚本把"拷贝 + 重算哈希 + 校验"做成一步，并在拷贝前
**先确保源码已构建**。

用法（在 nb-package-index/ 里）：
    python3 scripts/sync_payload.py              # 默认：nbcode（从 ../nb-code）
    python3 scripts/sync_payload.py --build      # 同上，且先 make 源码
    python3 scripts/sync_payload.py name ver src_dir appdir_name
        例：python3 scripts/sync_payload.py cube3d 1.0.0 ../toolchain/examples/cube3d cube3d

参数（可选，按位置）：
    name        包名（packages/apps/<name>/）
    ver         版本目录（packages/apps/<name>/<ver>/）
    src_dir     源码仓库/目录，其 build/<appdir_name>.hpappdir/ 是来源
    appdir_name .hpappdir 的基名（默认 = name）

选项：
    --build     同步前先在 src_dir 里 `make -f Makefile.nbapp LOG=1`
                （缺 Makefile.nbapp 就退回普通 `make`）
    --check     只比较不写入：内容有差异时退出码 1（给 CI 用）

默认 nbcode 的构建命令是 nb-code 仓库的 `make -f Makefile.nbapp`；没有 build/
目录时脚本会**自动**先构建一次（和 nb-code 的约定一致），所以日常只需要
`python3 scripts/sync_payload.py`。
"""
import argparse
import filecmp
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NBPkg = os.path.join(ROOT, "..", "nb-pkg", "nb-pkg")

# 已知的外部应用：name -> (version, src_dir, appdir)
KNOWN = {
    "nbcode": ("1.0.0", os.path.join(ROOT, "..", "nb-code"), "nbcode"),
    "nb-markdown": ("0.1", os.path.join(ROOT, "..", "nb-markdown"), "nb-markdown"),
}
# nb-markdown 的产物在 build/<app>.hpappdir 但应用名是 nmarkdown，先不默认支持
KNOWN.pop("nb-markdown", None)


def run(cmd, cwd):
    print("+", " ".join(cmd), "  (in %s)" % cwd)
    return subprocess.call(cmd, cwd=cwd)


def build_src(src_dir, appdir):
    if os.path.isfile(os.path.join(src_dir, "Makefile.nbapp")):
        return run(["make", "-f", "Makefile.nbapp", "LOG=1"], src_dir)
    return run(["make"], src_dir)


def tree_equal(a, b):
    """逐字节比较两棵目录；返回 (相同?, 差异描述列表)。"""
    diffs = []
    cmp = filecmp.dircmp(a, b)
    for f in cmp.left_only + cmp.right_only:
        diffs.append(f)
    for f in cmp.funny_files:
        diffs.append(f)
    match, mismatch, errors = filecmp.cmpfiles(
        a, b, cmp.common_files, shallow=False)
    diffs += mismatch + errors
    for d in cmp.subdirs.values():
        same, sub = tree_equal(d.left, d.right)
        if not same:
            diffs += [os.path.join(d.left.replace(a, "").lstrip("/"), x)
                      for x in sub]
    return (not diffs), diffs


def hashes_match(build_root, hashes_path):
    """payload_url 包没有本地 payload/：拿 build/ 和 hashes.txt 比。

    hashes.txt 里的路径相对载荷根（`<name>.hpappdir/...`），而 build_root 是
    那个 .hpappdir 的父目录 —— 所以直接 join 就是文件。返回 (相同?, 差异列表)。
    """
    import hashlib
    diffs = []
    if not os.path.isfile(hashes_path):
        return False, ["(缺 hashes.txt)"]
    for ln in open(hashes_path, encoding="utf-8"):
        ln = ln.strip()
        if not ln:
            continue
        h, rel = ln.split(None, 1)
        f = os.path.join(build_root, rel)
        if not os.path.isfile(f):
            diffs.append("缺 " + rel)
            continue
        if hashlib.sha256(open(f, "rb").read()).hexdigest() != h:
            diffs.append("不一致 " + rel)
    return (not diffs), diffs


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("name", nargs="?", default="nbcode")
    ap.add_argument("ver", nargs="?")
    ap.add_argument("src_dir", nargs="?")
    ap.add_argument("appdir_name", nargs="?")
    ap.add_argument("--build", action="store_true", help="同步前先构建源码")
    ap.add_argument("--check", action="store_true", help="只比较，不写入")
    a = ap.parse_args()

    known = KNOWN.get(a.name)
    ver = a.ver or (known[0] if known else None)
    src_dir = a.src_dir or (known[1] if known else None)
    appdir = a.appdir_name or (known[2] if known else a.name)
    if not (ver and src_dir):
        if a.check:
            print("sync_payload: skip %s（源码不在本工作区，脚本不认识）" % a.name)
            return 2
        sys.exit("sync_payload: 未知包 '%s'，请给 ver 与 src_dir" % a.name)
    src_dir = os.path.normpath(src_dir)

    build = os.path.join(src_dir, "build", appdir + ".hpappdir")
    pkg_dir = os.path.join(ROOT, "packages", "apps", a.name, ver)
    dst = os.path.join(pkg_dir, "payload", appdir + ".hpappdir")
    if not os.path.isfile(os.path.join(pkg_dir, "pkg.cfg")):
        sys.exit("sync_payload: 索引里没有 %s" % pkg_dir)

    if a.check and not os.path.isdir(build):
        # CI 里源码可能没构建：没有 build/ 就没法比，不算失败，但要说出来
        print("sync_payload: skip %s（%s 未构建）" % (a.name, build))
        return 2

    if (a.build or not os.path.isdir(build)) and not a.check:
        if build_src(src_dir, appdir) != 0:
            sys.exit("sync_payload: 源码构建失败")
    if not os.path.isdir(build):
        sys.exit("sync_payload: 没有 %s（先构建源码）" % build)
    if not os.path.isfile(os.path.join(build, appdir + ".hpapp")):
        sys.exit("sync_payload: %s 里没有 %s.hpapp" % (build, appdir))

    cfg = open(os.path.join(pkg_dir, "pkg.cfg"), encoding="utf-8").read()
    remote = "payload_url" in cfg and not os.path.isdir(dst)
    if remote:
        # 远端载荷包（payload_url）：索引里没有 payload/，拿 build/ 和 hashes.txt 比
        same, diffs = hashes_match(os.path.dirname(build),
                                   os.path.join(pkg_dir, "hashes.txt"))
        if same:
            print("sync_payload: %s-%s 与 hashes.txt 一致（远端载荷）" % (a.name, ver))
            return 0
        if a.check:
            for d in diffs[:20]:
                print("  DIFF", d)
            print("sync_payload: 远端包的 hashes.txt 与源码构建不一致")
            return 1
        sys.exit("sync_payload: %s 是远端载荷包，hashes.txt 与构建不一致；"
                 "改了源码要发新 release 并更新 hashes.txt" % a.name)

    same, diffs = tree_equal(build, dst) if os.path.isdir(dst) else (False, ["(payload 不存在)"])
    if same:
        print("sync_payload: %s-%s payload 与 %s 一致，无需改动" % (a.name, ver, build))
    elif a.check:
        for d in diffs:
            print("  DIFF", d)
        print("sync_payload: payload 与源码构建不一致")
        return 1
    else:
        # 整目录替换：先拷到临时名再换，避免拷到一半留下半个 payload
        tmp = dst + ".sync-tmp"
        shutil.rmtree(tmp, ignore_errors=True)
        shutil.copytree(build, tmp, symlinks=True)
        shutil.rmtree(dst, ignore_errors=True)
        os.rename(tmp, dst)
        print("sync_payload: %s -> %s" % (build, os.path.relpath(dst, ROOT)))
        for d in diffs[:20]:
            print("  changed", d)
        if len(diffs) > 20:
            print("  ... 共 %d 处" % len(diffs))

    if a.check:
        return 0
    if run([NBPkg, "hash", ".", "--write"], ROOT) != 0:
        return 1
    return run([NBPkg, "verify", "."], ROOT)


if __name__ == "__main__":
    sys.exit(main())
