"""usbprobe —— 读 HP Prime 的 USB 主机口：插在计算器上的连接器（USB 设备）是什么。

只做**只读内存访问**（不调用固件函数、不写任何硬件寄存器），把看到的都写成日志，
拿去发回来分析。

依据（20250915 固件反汇编）：

  * S3C2416 的 USB 主机控制器是 OHCI，基址 0x49000000：
      HcRevision 0x00 … HcRhDescriptorA 0x48、HcRhStatus 0x50、
      HcRhPortStatus[1] 0x54、HcRhPortStatus[2] 0x58。
      端口状态 bit0 CCS = 有设备接着；bit1 PES = 端口已使能。
  * 固件自己有一份“打印 USB 描述符”的例程（ROM 0x300191C8 起，会打
    `*Device Descriptor` / `>>idVendor: 0x%04x` …），它读的结构指针来自
    ROM 地址 0x30018D74 处的 32 位字。结构里：设备描述符在 +0，配置描述符在 +18。
    也就是说：固件枚举完设备后，描述符就躺在那里，我们照着读就行。
  * 主机栈的上下文结构指针在 ROM 0x30018654（0x30018ED4 那个枚举函数里用来读状态），
    以及几个从反汇编里认出来的全局量，一并原样记下（十六进制），留作分析。

用法：把本目录拷到计算器的 C:\\DATA\\usbprobe.hpappdir\\，插上连接器，运行应用。
      屏幕会打印摘要，同内容写到 usbprobe.log（在应用目录下）——把这个文件发回来。
"""
try:                                    # 设备上是 ustruct/uio，主机上是 struct/io
    import ustruct as struct
except ImportError:
    import struct
try:
    import uio
except ImportError:
    import io as uio

# ---------------------------------------------------------------------------
# 固件地址（20250915 固件，见上面的依据）

OHCI_BASE = 0x49000000

# ROM 里的指针槽：解引用后得到 RAM 里的结构
ROM_DESC_PTR = 0x30018D74      # → USB 描述符结构（设备描述符在 +0，配置描述符在 +18）
ROM_HOST_CTX_PTR = 0x30018654  # → USB 主机上下文（枚举函数 0x30018ED4 读写它）
ROM_HOST_STATE_PTR = 0x30014DC8  # → 另一个主机状态（0x30015000 一带用）

# 反汇编里看到的主机全局量（名字来自固件自己的日志字符串，地址为字长）
HOST_GLOBALS = (
    ("g_hUsbHostTranFlag?", 0x300C4678),
    ("g_hUsbHostCableFlag?", 0x300C467C),
    ("unknown_300c4544", 0x300C4544),
)

# OHCI 寄存器（偏移, 名字）
OHCI_REGS = (
    (0x00, "HcRevision"),
    (0x04, "HcControl"),
    (0x08, "HcCommandStatus"),
    (0x0C, "HcInterruptStatus"),
    (0x10, "HcInterruptEnable"),
    (0x18, "HcHCCA"),
    (0x20, "HcControlHeadED"),
    (0x28, "HcBulkHeadED"),
    (0x34, "HcFmInterval"),
    (0x3C, "HcFmNumber"),
    (0x48, "HcRhDescriptorA"),
    (0x4C, "HcRhDescriptorB"),
    (0x50, "HcRhStatus"),
    (0x54, "HcRhPortStatus1"),
    (0x58, "HcRhPortStatus2"),
)

DESC_READ_BYTES = 320           # 描述符结构读多少字节（够设备+配置+接口+端点+HID）
CTX_READ_BYTES = 64             # 主机上下文读多少字节（进日志，仅供分析）
CHUNK = 64                      # debug 设备单次读的块大小

LOG_NAME = "usbprobe.log"


# ---------------------------------------------------------------------------
# debug 设备（与 msdtool 相同的 12 字节包协议）

class PrimeDebug:
    def __init__(self):
        self.f = uio.FileIO("debug")
        self.closed = False

    def close(self):
        if not self.closed:
            self.closed = True
            try:
                self.f.close()
            except Exception:
                pass

    def read_mem(self, addr, size):
        self.f.write(struct.pack("<III", 0, addr & 0xFFFFFFFF, 0))
        data = self.f.read(size)
        if len(data) != size:
            raise IOError("debug read_mem short: %d/%d at 0x%08X"
                          % (len(data), size, addr))
        return data


def read_bytes(dbg, addr, size):
    """分块读（debug 接口一次读太大不稳）。失败抛异常。"""
    out = bytearray()
    left = size
    a = addr
    while left > 0:
        n = CHUNK if left > CHUNK else left
        out += dbg.read_mem(a, n)
        a += n
        left -= n
    return bytes(out)


def read_u32(dbg, addr):
    return struct.unpack("<I", read_bytes(dbg, addr, 4))[0]


# ---------------------------------------------------------------------------
# 描述符解析

def _le16(b, i):
    return b[i] | (b[i + 1] << 8)


def decode_device_descriptor(b):
    """标准 18 字节设备描述符；不合法返回 None。"""
    if len(b) < 18 or b[0] != 18 or b[1] != 1:
        return None
    return {
        "bcdUSB": _le16(b, 2),
        "bDeviceClass": b[4],
        "bDeviceSubClass": b[5],
        "bDeviceProtocol": b[6],
        "bMaxPacketSize0": b[7],
        "idVendor": _le16(b, 8),
        "idProduct": _le16(b, 10),
        "bcdDevice": _le16(b, 12),
        "iManufacturer": b[14],
        "iProduct": b[15],
        "iSerialNumber": b[16],
        "bNumConfigurations": b[17],
    }


def decode_config_descriptor(b, off=18):
    """配置描述符（9 字节）在 off 处；不合法返回 None。"""
    if len(b) < off + 9 or b[off] != 9 or b[off + 1] != 2:
        return None
    return {
        "wTotalLength": _le16(b, off + 2),
        "bNumInterfaces": b[off + 4],
        "bConfigurationValue": b[off + 5],
        "iConfiguration": b[off + 6],
        "bmAttributes": b[off + 7],
        "bMaxPower": b[off + 8],
        "off": off,
    }


def walk_descriptors(b, start):
    """从 start 起按 bLength 走配置描述符树，返回 [(type, dict)]。

    只解析标准/常见类型：2=配置 4=接口 5=端点 0x21=HID，
    其余（类特定、HID report 等）记长度与类型即可。
    """
    out = []
    pos = start
    n = len(b)
    while pos + 2 <= n:
        bl = b[pos]
        bt = b[pos + 1]
        if bl < 2 or pos + bl > n:
            break
        if bt == 4:                     # interface
            out.append(("interface", {
                "bInterfaceNumber": b[pos + 2],
                "bAlternateSetting": b[pos + 3],
                "bNumEndpoints": b[pos + 4],
                "bInterfaceClass": b[pos + 5],
                "bInterfaceSubClass": b[pos + 6],
                "bInterfaceProtocol": b[pos + 7],
                "iInterface": b[pos + 8],
            }))
        elif bt == 5:                   # endpoint
            out.append(("endpoint", {
                "bEndpointAddress": b[pos + 2],
                "bmAttributes": b[pos + 3],
                "wMaxPacketSize": _le16(b, pos + 4),
                "bInterval": b[pos + 6],
            }))
        elif bt == 0x21:                # HID descriptor
            d = {"bcdHID": _le16(b, pos + 2), "bCountryCode": b[pos + 4],
                 "bNumDescriptors": b[pos + 5]}
            if pos + 9 <= n:
                d["bReportDescriptorType"] = b[pos + 6]
                d["wReportDescriptorLength"] = _le16(b, pos + 7)
            out.append(("hid", d))
        else:
            out.append(("type_0x%02X" % bt, {"bLength": bl}))
        pos += bl
    return out


# ---------------------------------------------------------------------------
# OHCI 端口状态解码

PORT_BITS = (
    (0, "CCS(设备已连接)"),
    (1, "PES(端口已使能)"),
    (2, "PSS(端口挂起)"),
    (3, "POCI(过流)"),
    (4, "PRS(复位完成)"),
    (8, "PPS(端口供电)"),
    (9, "LSDA(低速设备)"),
    (10, "CSC(连接改变)"),
    (11, "PESC(使能改变)"),
    (12, "PSSC(挂起改变)"),
    (13, "OCIC(过流改变)"),
    (14, "PRSC(复位改变)"),
)


def decode_port_status(v):
    names = [n for bit, n in PORT_BITS if v & (1 << bit)]
    return ",".join(names) if names else "(空)"


def decode_rh_desc_a(v):
    return "NDP=%d PSM=%d NPS=%d DT=%d OCPM=%d NOCP=%d" % (
        v & 0xFF, (v >> 8) & 1, (v >> 9) & 1, (v >> 10) & 1,
        (v >> 11) & 1, (v >> 12) & 1)


# ---------------------------------------------------------------------------
# 采集

def collect(dbg):
    """采集全部信息，返回 list[str]（与写进日志的内容相同）。"""
    lines = []
    add = lines.append
    add("== usbprobe (HP Prime G1 / 20250915 firmware) ==")

    # --- 1) OHCI ---------------------------------------------------------
    add("[1] OHCI 主机控制器 @ 0x%08X" % OHCI_BASE)
    ohci = {}
    for off, name in OHCI_REGS:
        try:
            ohci[off] = read_u32(dbg, OHCI_BASE + off)
        except Exception as e:
            add("    %-20s 读失败: %s" % (name, e))
            continue
        extra = ""
        if off == 0x48:
            extra = "  (" + decode_rh_desc_a(ohci[off]) + ")"
        elif off in (0x54, 0x58):
            extra = "  (" + decode_port_status(ohci[off]) + ")"
        add("    %-20s = 0x%08X%s" % (name, ohci[off], extra))

    # 端口 1/2 是否存在看 HcRhDescriptorA 的 NDP
    ndp = ohci.get(0x48, 0) & 0xFF
    if ndp == 0:
        add("    [!] HcRhDescriptorA.NDP=0 或读不到：主机控制器可能没被初始化")
    else:
        connected = bool((ohci.get(0x54) or 0) & 1) or bool((ohci.get(0x58) or 0) & 1)
        add("    => 端口数 NDP=%d，有设备连接: %s"
            % (ndp, "是" if connected else "否"))

    # --- 2) 描述符结构 ---------------------------------------------------
    add("[2] 固件 USB 描述符结构（ROM 0x%08X 的指针）" % ROM_DESC_PTR)
    p = None
    try:
        p = read_u32(dbg, ROM_DESC_PTR)
        add("    指针 = 0x%08X" % p)
    except Exception as e:
        add("    读指针失败: %s" % e)

    if p:
        try:
            raw = read_bytes(dbg, p, DESC_READ_BYTES)
            dev = decode_device_descriptor(raw)
            if dev is None:
                add("    [!] 这里不是有效的设备描述符（前 8 字节: %s）——"
                    "固件可能还没枚举该设备/还没插" % " ".join(
                        "%02X" % x for x in raw[:8]))
            else:
                add("    * Device Descriptor")
                add("      bLength=%d bDescriptorType=%d" % (raw[0], raw[1]))
                add("      bcdUSB=0x%04X  class=0x%02X sub=0x%02X proto=0x%02X"
                    % (dev["bcdUSB"], dev["bDeviceClass"],
                       dev["bDeviceSubClass"], dev["bDeviceProtocol"]))
                add("      bMaxPacketSize0=0x%02X" % dev["bMaxPacketSize0"])
                add("      idVendor=0x%04X  idProduct=0x%04X  bcdDevice=0x%04X"
                    % (dev["idVendor"], dev["idProduct"], dev["bcdDevice"]))
                add("      iManufacturer=%d iProduct=%d iSerialNumber=%d"
                    % (dev["iManufacturer"], dev["iProduct"],
                       dev["iSerialNumber"]))
                add("      bNumConfigurations=%d" % dev["bNumConfigurations"])

                cfg = decode_config_descriptor(raw, 18)
                if cfg is None:
                    add("    [!] 配置描述符无效（+18 处不是 9/type=2）")
                else:
                    add("    * Configuration Descriptor")
                    add("      wTotalLength=%d bNumInterfaces=%d "
                        "bConfigurationValue=%d iConfiguration=%d"
                        % (cfg["wTotalLength"], cfg["bNumInterfaces"],
                           cfg["bConfigurationValue"], cfg["iConfiguration"]))
                    add("      bmAttributes=0x%02X bMaxPower=0x%02X"
                        % (cfg["bmAttributes"], cfg["bMaxPower"]))
                    for kind, d in walk_descriptors(raw, 18 + 9):
                        if kind == "interface":
                            add("      * Interface %d alt=%d eps=%d "
                                "class=0x%02X sub=0x%02X proto=0x%02X i=%d"
                                % (d["bInterfaceNumber"],
                                   d["bAlternateSetting"], d["bNumEndpoints"],
                                   d["bInterfaceClass"],
                                   d["bInterfaceSubClass"],
                                   d["bInterfaceProtocol"], d["iInterface"]))
                        elif kind == "endpoint":
                            add("      * Endpoint 0x%02X attr=0x%02X "
                                "wMaxPacketSize=0x%04X interval=0x%02X"
                                % (d["bEndpointAddress"], d["bmAttributes"],
                                   d["wMaxPacketSize"], d["bInterval"]))
                        elif kind == "hid":
                            add("      * HID bcdHID=0x%04X country=%d "
                                "numDesc=%d reportLen=%d"
                                % (d["bcdHID"], d["bCountryCode"],
                                   d["bNumDescriptors"],
                                   d.get("wReportDescriptorLength", -1)))
                        else:
                            add("      * Descriptor %s bLength=%d"
                                % (kind, d["bLength"]))
            add("    [raw] " + " ".join("%02X" % x for x in raw))
        except Exception as e:
            add("    读描述符失败: %s" % e)

    # --- 3) 主机上下文/全局量 -------------------------------------------
    add("[3] 主机上下文与全局量")
    for name, rom_slot in (("host_ctx", ROM_HOST_CTX_PTR),
                           ("host_state", ROM_HOST_STATE_PTR)):
        try:
            q = read_u32(dbg, rom_slot)
            add("    %-10s: ROM 0x%08X -> 0x%08X" % (name, rom_slot, q))
            if q:
                try:
                    ctx = read_bytes(dbg, q, CTX_READ_BYTES)
                    add("    [raw] " + " ".join("%02X" % x for x in ctx))
                except Exception as e:
                    add("    ctx 读失败: %s" % e)
        except Exception as e:
            add("    %-10s: 读指针失败: %s" % (name, e))

    for name, addr in HOST_GLOBALS:
        try:
            add("    %-22s @0x%08X = 0x%08X" % (name, addr, read_u32(dbg, addr)))
        except Exception as e:
            add("    %-22s @0x%08X 读失败: %s" % (name, addr, e))

    return lines


def main():
    dbg = None
    rc = 0
    try:
        dbg = PrimeDebug()
    except Exception as e:
        print("[-] 打不开 debug 设备：%s" % e)
        return 1

    try:
        lines = collect(dbg)
    except KeyboardInterrupt:
        print("[*] 收到 ON（中断），退出。")
        dbg.close()
        return 0
    except Exception as e:
        print("[-] 探测出错：%s" % e)
        lines = []
        rc = 1
    finally:
        dbg.close()

    # 屏幕：逐行打印（终端会滚，但最后的会留在屏上）
    for ln in lines:
        print(ln)
    print("[*] 共 %d 行；已写入 %s" % (len(lines), LOG_NAME))
    print("[*] 请把这个日志文件发回来。按任意键退出...")

    # 写文件（uio 写文件；失败不影响屏幕结果）
    try:
        with uio.FileIO(LOG_NAME, "wb") as f:
            f.write(("\n".join(lines) + "\n").encode("utf-8"))
    except Exception as e:
        print("[-] 写 %s 失败：%s" % (LOG_NAME, e))

    _wait_any_key()
    return rc


def _wait_any_key(timeout_s=120):
    """等一个按键再退出（屏幕上的内容好抄/拍照）。失败/没 hpprime 就直接返回。"""
    try:
        import hpprime
    except Exception:
        return
    try:
        t0 = hpprime.ticks()
        while hpprime.ticks() - t0 < timeout_s * 1000:
            if hpprime.keyboard():
                return
    except KeyboardInterrupt:
        raise
    except Exception:
        return


if __name__ == "__main__":
    main()
