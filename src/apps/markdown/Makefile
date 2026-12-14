APP     := markdown
ARENA   := 1048576
LOG     := 0          # 1 会从原生应用里写文件：真机上可能阻塞，默认关
ICON    := icon.png
HOOK    := 1          # 读键盘必须装钩子（轮询在真机上恒为 0）
SDK     ?= ../../../../toolchain
MODULES := ../../../../nb-freetype/build/nb-freetype.nbl
EXTRA_CFLAGS := -I../../../../nb-freetype/include
include $(SDK)/templates/nbapp.mk
