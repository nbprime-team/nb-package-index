"""把计算器挂成 U 盘（USB mass storage），掉线自动重连。

为什么重写：

* 原版只调用一次 `USBMassStorageRun`，返回就结束。而反汇编（0x300135AC）显示，
  这个函数在**初始化失败**时会**立刻返回**（内部 0x3001307C 返回 0 → 通知回调
  reason=3 → 直接 pop 返回）。于是"USB 没插好/主机没枚举"和"正常断开"在调用者
  看来一模一样：都是返回 0，程序于是退出，用户看到的是"连接时好时坏、识别波动"。
* 回调的参数是有约定的：r0 = reason（2 = 开始，返回非 0 会让会话中止；3 = 结束/
  初始化失败；4 = 一次事务完成），r1 附加位。固定返回 0 是对的，但可以顺便**计数**，
  这样一次会话处理了多少个请求就能读出来——0 说明主机从没来敲过门。
* 分配出来的代码块如果写坏了就直接 call，等于跳到垃圾地址。所以现在写完**读回校验**。

行为：
  - 每次会话结束（无论长短）都会重新等待连接，直到总时长/次数上限；
  - 会话短于 MIN_SESSION_MS 视为"USB 未就绪"，退避后重试；
  - 有硬上限（时间 + 连续失败次数），永远不会把机器卡死。
"""
try:                                    # 设备上是 ustruct/uio，主机上是 struct/io
    import ustruct as struct
except ImportError:
    import struct
try:
    import uio
except ImportError:
    import io as uio

# 时间来源：不同固件上模块名不一样（这台机器上既没有 time 也没有 utime），
# 所以按可用性探测一次，全都没有就用自增计数（只用于"会话长短"判断，够用）。
_clock = None


def _ms():
    global _clock
    if _clock is None:
        try:
            import utime as _m
            _clock = _m.ticks_ms
        except ImportError:
            try:
                import hpprime as _m
                _clock = _m.ticks
            except ImportError:
                _counter = [0]

                def _bump():
                    _counter[0] += 1
                    return _counter[0]
                _clock = _bump
    return _clock()


USB_MASS_STORAGE_RUN = 0x300135AC        # 反汇编确认：0x300135AC
ADDR_MALLOC = 0x307FBF40                # svc 0x10037 的桩（真机上直接调桩有效）
ADDR_FREE = 0x307FBF64                  # svc 0x1003A 的桩
ADDR_ICACHE = 0x3007E7E4                # invalidate_i：mcr p15,0,r0,c7,c5,0

# 回调桩（Thumb，4 字节）：只返回 0 = "继续会话"，**不碰任何内存**。
#
#     00 20   movs r0, #0
#     70 47   bx   lr
#
# 上一版在这里做"回调计数"（ldr/str 到一个由 malloc 拿到的 4 字节计数器），
# 结果是真机上重启并清空内存。原因很直接：这个回调由固件在 USB 上下文里调用，
# 一旦指针过期或者写失败，就是往随机地址写一个字。**回调里不做任何内存写**
# 是这条路径唯一安全的形态，原版就是这样。
STUB = bytes((0x00, 0x20, 0x70, 0x47))

# 测试用：不碰 USB 硬件，用合成时长走一遍控制流。真机上保持 False。
SIMULATE = False
SIM_SESSIONS = []

MIN_SESSION_MS = 500                    # 短于这个时长 = USB 未就绪（没真正连上）
RETRY_MS = 800                          # 未就绪时的退避
MAX_QUICK_RETRIES = 5                   # 连续"未就绪"重试次数上限
MAX_TOTAL_MS = 10 * 60 * 1000           # 总时长上限：绝不把机器卡死
ASK_BEFORE_REARM_MS = 8000              # 会话结束后等用户按键的时间

# 会话结束后**默认不自动重连**。
# 每次 USBMassStorageRun 都会重新把 gadget 挂上去，主机就会"又插进一个新设备"。
# 所以只有"初始化就失败"（主机根本没看到设备）才自动重试；
# 真正建立过连接又断开的，必须由你按键确认，否则主机侧会看到反复插拔。


class PrimeDebug:
    """debug 设备：12 字节包，(0=读内存, 1=写内存, 2=调用)。"""

    def __init__(self):
        self.f = uio.FileIO("debug")
        self.closed = False

    def close(self):
        if not self.closed:
            self.closed = True
            self.f.close()

    def read_mem(self, addr, size):
        self.f.write(struct.pack("<III", 0, addr, 0))
        return self.f.read(size)

    def write_mem(self, addr, val):
        self.f.write(struct.pack("<III", 1, addr, val))

    def call(self, func_addr, *args):
        buf = bytearray(12 + 4 * len(args))
        struct.pack_into("<III", buf, 0, 2, func_addr, len(args))
        off = 12
        for a in args:
            struct.pack_into("<I", buf, off, a)
            off += 4
        self.f.write(buf)
        # 固件把返回值写回包的第一个字
        return struct.unpack_from("<I", buf, 0)[0]


class CodeLoader:
    def __init__(self, dbg):
        self.dbg = dbg
        self.allocations = []

    def load(self, code):
        n = (len(code) + 3) & ~3
        if n != len(code):
            code = bytes(code) + b"\x00" * (n - len(code))
        addr = self.dbg.call(ADDR_MALLOC, n)
        if addr == 0:
            return None
        self.allocations.append(addr)
        for i in range(0, n, 4):
            self.dbg.write_mem(addr + i, struct.unpack("<I", code[i:i + 4])[0])
        # 读回校验：写坏了就不要调用，否则等于跳进垃圾地址
        back = self.dbg.read_mem(addr, n)
        if back != code:
            self.free(addr)
            return None
        self.dbg.call(ADDR_ICACHE)
        return addr

    def free(self, addr):
        if addr in self.allocations:
            self.dbg.call(ADDR_FREE, addr)
            self.allocations.remove(addr)


def _wait_key_or_timeout(ms):
    """等一个按键（任意键返回 True），超时返回 False。没有键盘 API 就纯等待。"""
    try:
        import hpprime
    except ImportError:
        _sleep_ms(ms)
        return False
    t0 = _ms()
    while _ms() - t0 < ms:
        try:
            if hpprime.keyboard():
                return True
        except Exception:
            break
        _sleep_ms(50)
    return False


def run_session(dbg, loader):
    """返回 (本次会话时长 ms, 处理的事务数)；失败返回 (0, 0)。"""
    if SIMULATE:
        return SIM_SESSIONS.pop(0) if SIM_SESSIONS else MIN_SESSION_MS
    addr = loader.load(STUB)
    if addr is None:
        print("[-] 回调桩分配/校验失败")
        return 0
    t0 = _ms()
    try:
        dbg.call(USB_MASS_STORAGE_RUN, addr | 1, 0)
    finally:
        dt = _ms() - t0
        loader.free(addr)
    return dt


def _sleep_ms(ms):
    """尽力而为的延时：没有 sleep 就用空转。"""
    try:
        import utime as _m
        _m.sleep_ms(ms)
        return
    except ImportError:
        pass
    try:
        import hpprime as _m
        _m.eval("WAIT(1)")          # 最粗的兜底
        return
    except Exception:
        pass
    for _ in range(ms):             # 最后手段：空转，反正调用方也不精确
        pass


def main():
    dbg = None
    if not SIMULATE:
        try:
            dbg = PrimeDebug()
        except Exception as e:
            print("[-] 打不开 debug 设备：%s" % e)
            return 1
    print("[+] debug 设备已打开")

    loader = CodeLoader(dbg)
    start = _ms()
    quick = 0
    sessions = 0
    try:
        while True:
            print("[*] 等待 USB 会话（请先插线 / 主机侧打开盘符）...")
            dt = run_session(dbg, loader)
            sessions += 1
            if dt < MIN_SESSION_MS:
                # 初始化失败：主机根本没看到设备，重试不会造成"反复插拔"
                quick += 1
                print("[!] USB 未就绪（%d ms），%d ms 后重试（%d/%d）"
                      % (dt, RETRY_MS, quick, MAX_QUICK_RETRIES))
                if quick >= MAX_QUICK_RETRIES:
                    print("[-] 连续 %d 次未就绪：查线材/端口/主机，退出。" % quick)
                    break
            else:
                # 真连过又断了。再自动重连，主机就会看到"新设备插入"，
                # 而这正是连接反复抖动的来源。所以交给用户决定。
                quick = 0
                print("[*] 会话结束：%d ms" % dt)
                print("[?] 按任意键立刻重连，否则 %d ms 后退出"
                      % ASK_BEFORE_REARM_MS)
                if not _wait_key_or_timeout(ASK_BEFORE_REARM_MS):
                    print("[-] 未按键，退出（避免主机反复识别到新设备）")
                    break
                print("[*] 收到按键，重新连接")
            if _ms() - start > MAX_TOTAL_MS:
                print("[-] 已达总时长上限，退出。")
                break
            _sleep_ms(RETRY_MS)
    finally:
        if dbg:
            dbg.close()
        print("[*] 会话计数 %d，debug 设备已关闭" % sessions)
    return 0


if __name__ == "__main__":
    main()
