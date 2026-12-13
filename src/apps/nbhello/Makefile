# nbhello -- nb-freetype as a loaded module, used directly by an application.
#
# MODULES copies nb-freetype.nbl into the app folder: it is NOT linked in, it is
# opened at run time by nb_lib_open("nb-freetype.nbl").
#
# ARENA is the number that matters.  Add up:
#   ~171 KB  the nb-freetype image itself, which the loader copies into the arena
#   ~100 KB  Prime Sans Bold, read out of armfir.dat by this app
#    ~90 KB  the module's own working set (FreeType objects + glyph cache),
#            bounded by the budget passed to nb-freetype_bind()
#   ---------
#  ~360 KB, rounded up to 448 KB so a larger face or a bigger cache still fits.
APP     := nbhello
ARENA   := 458752
LOG     := 0          # 1 会从原生应用里写文件：真机上可能阻塞，默认关
SDK     ?= ../../../../toolchain
MODULES := ../../../../nb-freetype/build/nb-freetype.nbl
EXTRA_CFLAGS := -I../../../../nb-freetype/include
include $(SDK)/templates/nbapp.mk
