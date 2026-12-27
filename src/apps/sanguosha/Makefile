# sanguosha -- TI-Lua 三国杀 Expansion 移植（nblua + TI-Lua shim）
APP     := sanguosha
SDK     ?= ../../../../toolchain
ARENA   := 3145728
EXTRA_CFLAGS := -I../../libs/nbfont -I../../../../nb-lang/lua
SRCS    := main.c
include $(SDK)/templates/nbapp.mk

all: copy_game
copy_game: | dir
	cp -a game/. $(DIR)/game/
	cp ti_shim.lua $(DIR)/ti_shim.lua
