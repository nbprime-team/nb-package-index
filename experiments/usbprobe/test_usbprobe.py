"""主机上验证 usbprobe 的解析与采集逻辑（不碰 USB 硬件）。"""
import struct
import sys

import usbprobe as U


class FakeDebug:
    def __init__(self):
        self.mem = {}
        self.reads = []

    def put(self, addr, data):
        for i, b in enumerate(data):
            self.mem[addr + i] = b

    def put32(self, addr, v):
        self.put(addr, struct.pack("<I", v))

    def read_mem(self, addr, size):
        self.reads.append((addr, size))
        out = bytearray()
        for i in range(size):
            if addr + i not in self.mem:
                raise IOError("unmapped 0x%08X" % (addr + i))
            out.append(self.mem[addr + i])
        return bytes(out)


def device_desc(vendor=0x046D, product=0xC52B):
    return bytes([
        18, 1,              # bLength, bDescriptorType
        0x00, 0x02,         # bcdUSB 0x0200
        0x00, 0x00, 0x00,  # class/sub/proto
        64,                 # bMaxPacketSize0
        vendor & 0xFF, vendor >> 8,
        product & 0xFF, product >> 8,
        0x03, 0x12,         # bcdDevice
        1, 2, 0,            # iManufacturer, iProduct, iSerialNumber
        1,                  # bNumConfigurations
    ])


def config_tree():
    cfg = bytes([9, 2, 0x22, 0x00, 1, 1, 0, 0x80, 0x32])
    itf = bytes([9, 4, 0, 0, 1, 3, 0, 0, 0])           # HID 接口
    hid = bytes([9, 0x21, 0x11, 0x01, 0, 1, 0x22, 0x3F, 0])
    ep = bytes([7, 5, 0x81, 3, 8, 0, 10])
    return cfg + itf + hid + ep


def full_debug(desc_addr=0x300C9000, port1=0x00010301):
    dbg = FakeDebug()
    # OHCI
    dbg.put32(U.OHCI_BASE + 0x00, 0x10)
    dbg.put32(U.OHCI_BASE + 0x48, 0x00000202)     # NDP=2
    dbg.put32(U.OHCI_BASE + 0x54, port1)
    dbg.put32(U.OHCI_BASE + 0x58, 0)
    # 描述符结构指针
    dbg.put32(U.ROM_DESC_PTR, desc_addr)
    dbg.put(desc_addr, device_desc() + config_tree() + bytes(320 - 52))
    # host ctx / state 指针与全局量
    dbg.put32(U.ROM_HOST_CTX_PTR, 0x300C4610)
    dbg.put(0x300C4610, bytes(64))
    dbg.put32(U.ROM_HOST_STATE_PTR, 0x300C4604)
    dbg.put(0x300C4604, bytes(64))
    for _n, a in U.HOST_GLOBALS:
        dbg.put32(a, 0)
    return dbg


def test_device_descriptor_fields():
    d = U.decode_device_descriptor(device_desc())
    assert d, d
    assert d["idVendor"] == 0x046D and d["idProduct"] == 0xC52B, d
    assert d["bMaxPacketSize0"] == 64 and d["bNumConfigurations"] == 1, d
    assert d["iManufacturer"] == 1 and d["iProduct"] == 2, d
    assert U.decode_device_descriptor(b"\x00" * 18) is None
    assert U.decode_device_descriptor(device_desc()[:10]) is None
    print("ok  设备描述符字段解码与合法性判断")


def test_config_and_tree():
    raw = device_desc() + config_tree()
    cfg = U.decode_config_descriptor(raw, 18)
    assert cfg and cfg["wTotalLength"] == 0x22, cfg
    assert cfg["bNumInterfaces"] == 1 and cfg["bMaxPower"] == 0x32, cfg
    tree = U.walk_descriptors(raw, 18 + 9)
    kinds = [k for k, _ in tree]
    assert kinds == ["interface", "hid", "endpoint"], kinds
    itf = tree[0][1]
    assert itf["bInterfaceClass"] == 3 and itf["bNumEndpoints"] == 1, itf
    hid = tree[1][1]
    assert hid["wReportDescriptorLength"] == 0x3F, hid
    ep = tree[2][1]
    assert ep["bEndpointAddress"] == 0x81 and ep["wMaxPacketSize"] == 8, ep
    assert U.decode_config_descriptor(raw, 19) is None
    print("ok  配置/接口/HID/端点描述符遍历")


def test_collect_report():
    dbg = full_debug()
    lines = U.collect(dbg)
    text = "\n".join(lines)
    assert "idVendor=0x046D" in text, text
    assert "idProduct=0xC52B" in text, text
    assert "bInterfaceClass" not in text or "class=0x03" in text, text
    assert "class=0x03 sub=0x00 proto=0x00" in text, text
    assert "wMaxPacketSize=0x0008" in text, text
    assert "HID bcdHID=0x0111" in text, text
    assert "CCS(设备已连接)" in text, text
    assert "有设备连接: 是" in text, text
    assert "NDP=2" in text, text
    assert any(l.startswith("    [raw]") for l in lines), lines
    print("ok  collect() 汇总出 OHCI/描述符/上下文")


def test_collect_no_descriptor():
    dbg = FakeDebug()
    for off, _n in U.OHCI_REGS:
        dbg.put32(U.OHCI_BASE + off, 0)
    dbg.put32(U.ROM_DESC_PTR, 0x300C9000)
    dbg.put(0x300C9000, bytes(320))
    lines = U.collect(dbg)
    text = "\n".join(lines)
    assert "不是有效的设备描述符" in text, text
    assert "主机控制器可能没被初始化" in text, text
    print("ok  没插/没枚举时给出可读提示")


def test_port_status_decode():
    s = U.decode_port_status(0x00000001)
    assert "CCS" in s, s
    s = U.decode_port_status(0x00000003)
    assert "CCS" in s and "PES" in s, s
    assert U.decode_port_status(0) == "(空)"
    print("ok  OHCI 端口状态位解码")


if __name__ == "__main__":
    test_device_descriptor_fields()
    test_config_and_tree()
    test_collect_report()
    test_collect_no_descriptor()
    test_port_status_decode()
    print("全部通过")
