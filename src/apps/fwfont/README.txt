fwfont —— 用固件自带的字体画字（app-collection 工程示例）
==========================================================

用途：证明"固件里真的有字体，而且原生应用可以直接用"。

固件镜像 armfir.elf（链接在 0x30600000）里带了一套 BDF 点阵字体，
是纯文本，就在镜像里：

    0x30C0A3F4   "STARTFONT 2.1 / FONT HP_mini / SIZE 8 75 75 /
                  FONTBOUNDINGBOX 6 8 0 -1 ... CHARS 228"
    0x30C0FDC8   "ENDFONT"        （共 22996 字节，226 个字形）

本示例**不复制、不内嵌**任何字形数据：运行时直接在固件只读镜像里
解析这段 BDF（机器没有 MMU，地址就是链接地址，永远可读），再按
standard BDF 的 BBX/DWIDTH 把每个字形画到 LCD 帧缓冲里。

帧缓冲的取法和 SDK 一样：get_lcd (svc 0x1008d) → LCD 信息结构体 →
`*(u32*)(info+16)`，像素是 u32 0x00RRGGBB。

屏幕内容
--------
  第 1 组   SDK 自带 5x8 字体（编进本应用的，用来对比）
  第 2 组   固件 HP_mini，1:1（6x8 单元）+ 一整行 ASCII 标点
  第 3 组   同一份字形数据放大 3 倍

操作
----
  任意键 / 10 秒后自动退出

构建 / 部署
-----------
  make                 # -> build/fwfont.hpappdir/
  make deploy CALC=/path/to/C/DATA

实测：primeshim 里画面正确（1:1 与 x3 两处都可读）。真机未测。

关于固件 UI 字体（Prime Sans）
-------------------------------
固件 UI 用的是另一套：TrueType 的 PrimeSansFull/Bold/Mono，装在
A:\programs\misc\armfir.dat 里（"Prime Sans" 1.00），由固件内置的
FreeType 抗锯齿光栅化。那套字形**没有**可从应用调用的入口，原因见
toolchain/sdk/NOTES-firmware-fonts.md。
