# scgui -- SuperChinese 拼音输入法 GUI（原生应用）
#
# 触摸输入逻辑照原版；查询引擎与词典来自依赖包（superchinese / sc-dict）。

APP     := scgui
SDK     ?= ../../../../toolchain
MODULES := ../../libs/superchinese/build/superchinese.nbl
EXTRA_CFLAGS := -I../../libs/superchinese -I../../libs/nbfont
ARENA   := 524288
HOOK    := 1          # 触摸必须走事件钩子
SRCS    := scgui.c
include $(SDK)/templates/nbapp.mk
