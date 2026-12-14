# nbdash -- a dependent application: nb-freetype + nbui, both loaded at run time.
#
# Two module files go into the app folder; neither is linked in.
APP     := nbdash
ARENA   := 458752
LOG     := 0          # 1 会从原生应用里写文件：真机上可能阻塞，默认关
SDK     ?= ../../../../toolchain
MODULES := ../../../../nb-freetype/build/nb-freetype.nbl ../../../../toolchain/examples/modules/nbui/build/nbui.nbl
EXTRA_CFLAGS := -I../../../../nb-freetype/include -I../../../../toolchain/examples/modules/nbui
include $(SDK)/templates/nbapp.mk
