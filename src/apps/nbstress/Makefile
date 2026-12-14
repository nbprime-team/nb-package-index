# nbstress -- the stability proof.  It writes its own verdict to log.txt:
#
#     make && deploy, run it, then read <app>/log.txt -- "RESULT pass N fail 0"
#     is the claim; every "ok"/"FAIL" line above it is the evidence.
APP     := nbstress
ARENA   := 458752
LOG     := 0          # 1 会从原生应用里写文件：真机上可能阻塞，默认关
SDK     ?= ../../../../toolchain
MODULES := ../../../../nb-freetype/build/nb-freetype.nbl
EXTRA_CFLAGS := -I../../../../nb-freetype/include
include $(SDK)/templates/nbapp.mk
