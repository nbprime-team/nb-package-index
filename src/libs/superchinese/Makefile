# superchinese -- pinyin input-method engine as a loadable module (NBL2).
#
#   make          -> build/superchinese.nbl
#   make size
#   make clean
#
# The dictionary is handed to sc_open() by the caller; the module allocates
# nothing and does no file I/O.  Entry order is the ABI
# (toolchain/abi/superchinese.json).

MODULE  := superchinese
ENTRIES := sc_version sc_open sc_close sc_query sc_error sc_query_ctx sc_commit sc_predict sc_user_add sc_user_del
API_VERSION := 0x10001
SRCS    := sc.c

include ../../../../toolchain/templates/module.mk
