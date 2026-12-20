# scdemo -- example entry for the superchinese input-method library.
#
# Loads dict.bin from the sc-dict resource package, opens superchinese.nbl,
# runs a few queries, and writes the candidates and timing to result.txt.

APP     := scdemo
SDK     ?= ../../../../toolchain
MODULES := ../../libs/superchinese/build/superchinese.nbl
EXTRA_CFLAGS := -I../../libs/superchinese
ARENA   := 458752
include $(SDK)/templates/nbapp.mk
