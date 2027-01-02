# usbprobe 应用入口（HP Prime 的 .hpappdir 约定从 main.py 启动）
import usbprobe

try:
    usbprobe.main()
except KeyboardInterrupt:
    # ON 在任意位置都可能中断 Python：顶层兜底，别把 traceback 留在屏幕上。
    pass
