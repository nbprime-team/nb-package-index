# usbprobe —— 读插在 Prime 上的 USB 设备（连接器）信息

纯 Python 应用（无 native 镜像）。**只读内存**（不调用固件函数、不写任何寄存器），
把「USB 主机口上插着什么」写成一份日志，方便发回来分析。

## 它读什么（依据 20250915 固件反汇编）

1. **S3C2416 OHCI 主机控制器**（`0x49000000`）
   - `HcRevision`、`HcControl`、`HcCommandStatus`、`HcInterruptStatus`、`HcHCCA`、
     `HcControlHeadED`、`HcBulkHeadED`、`HcFmInterval`、`HcFmNumber`、
     `HcRhDescriptorA/B`、`HcRhStatus`、`HcRhPortStatus1/2`。
   - `HcRhPortStatus`：bit0 = CCS（有设备连接）、bit1 = PES（端口已使能）、
     bit2 = PSS、bit4 = PRS、bit8 = PPS、bit9 = LSDA、bit10/11/12/14 = 状态改变位。
2. **固件自己的 USB 描述符结构**
   - ROM `0x30018D74` 处是一个 32 位指针，指向 RAM 里的描述符结构：
     设备描述符在 `+0`，配置描述符在 `+18`。
     依据是固件里自带的打印例程（ROM `0x300191C8` 起）会打
     `*Device Descriptor`、`>>idVendor: 0x%04x`、`*Configuration Descriptor`、
     `*Interface Descriptor`、`*Endpoint Descriptor`，它就是从这个结构读的。
   - 本工具照同样的布局解析：设备描述符（VID/PID/class/bcdUSB/iManufacturer…）、
     配置描述符（wTotalLength、bNumInterfaces…）、接口描述符、HID 描述符、端点描述符；
     并把原始 320 字节以十六进制写进日志。
3. **主机上下文/全局量**（`0x30018654`、`0x30014DC8` 指向的结构 + 3 个全局量），
   用来判断固件主机栈有没有起来；原始字节一并进日志。

## 怎么装、怎么跑

把本目录（`main.py`、`usbprobe.py`）拷到计算器：

```
C:\DATA\usbprobe.hpappdir\
    main.py
    usbprobe.py
```

1. **先插上连接器**（插在计算器 USB 口上），再运行应用。
2. 屏幕会打印摘要；同内容写进 `usbprobe.log`（在应用目录下）。
3. 按任意键退出（或按 ON）。
4. 把 `C:\DATA\usbprobe.hpappdir\usbprobe.log` 拷出来发回来。

> 日志很小（约 40 行：OHCI 寄存器 + 描述符解析 + 原始十六进制）。
> 把整个文件发回来就行，不要剪。

## 主机侧测试

```bash
cd experiments/usbprobe
python3 test_usbprobe.py
```

5 项：设备描述符解码/合法性、配置+接口+HID+端点遍历、`collect()` 汇总、
没插/没枚举时的提示、OHCI 端口状态位解码。

## 已知限制

- 地址是针对 **20250915 固件**的；换固件要重新对。
- 如果固件还没有枚举该设备（描述符结构里是垃圾/零），日志会写
  `[!] 这里不是有效的设备描述符`，并会把 OHCI 端口状态一起记下——
  这时就看 `HcRhPortStatus1` 的 CCS 位判断“到底有没有插上”。
- 读的是 `0x49000000` 的 MMIO 和若干 RAM 地址，均无副作用（OHCI 这些寄存器
  都是写 1 清除，读不会清）。若某个地址读失败，日志里会写 `读失败: …`。
