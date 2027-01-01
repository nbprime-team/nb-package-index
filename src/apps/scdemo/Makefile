# scdemo -- superchinese 1.0 API 的示例入口（头文件调用）。
#
# 应用只包含版本化头 <superchinese/1.0/superchinese.h>：模块文件名、API 版本
# 和入口下标都在头里；生命周期是 nb_open_lib(SC_LIB) / nb_close_lib()。
# 读 sc-dict 的 dict.bin，跑几次拼音查询，把候选和计时写进 result.txt。

APP     := scdemo
SDK     ?= ../../../../toolchain
MODULES := ../../libs/superchinese/build/superchinese.nbl
EXTRA_CFLAGS := -I../../libs/superchinese/include
ARENA   := 458752
include $(SDK)/templates/nbapp.mk
