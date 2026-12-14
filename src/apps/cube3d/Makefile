# cube3d —— 3D 线框演示
#
#   make                     编译 -> build/cube3d.hpappdir/
#   make deploy CALC=<C/DATA>
#
# 系统侧（装载器、入口点、元数据、输入钩子、帧缓冲上屏）全部由 SDK 负责。
APP   := cube3d
ICON    := icon.png
ARENA := 49152
HOOK  := 1                # 触摸需要完整事件，因此装钩子
SDK   ?= ../../../../toolchain
include $(SDK)/templates/nbapp.mk
