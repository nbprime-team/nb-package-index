"""把计算器挂成 U 盘（USB mass storage），连接失败可重试、真连过后不自动重连。

本文件只做“让固件的 USB mass storage 功能跑起来”这一件事，但这条路径上有几个
会直接表现为“时好时坏 / 重启 / 清空内存”的坑，必须按下面的方式处理：

1. **回调桩写完必须 clean D-cache + drain + invalidate I-cache。**
   桩是写进固件堆再让固件当代码调用的；ARM926 是分开的 D/I cache。
   只做 `invalidate I` 而不同步把脏的 D-cache 行写回内存时，CPU 取指可能
   fetch 到旧字节 → 随机指令 → 重启。这里调用 OS ROM 的 clean_line/drain/
   invalidate_i 三个助手（地址见 toolchain/sdk/include/hp_fwtable.h），
   并且每次调用前先核对指令字节（不同固件/坏地址会被拒绝，而不是直接 call）。

2. **固件入口地址先校验。**
   `USBMassStorageRun` 和三个 cache 助手的指令字节与 20250915 固件绑定；
   对不上时打印错误并退出，绝不“先 call 再说”。

3. **回调只返回 0，不碰内存。**
   回调由固件在 USB 上下文里调用；任何内存写都有写坏/写随机地址的风险。
   4 字节 Thumb 桩 `movs r0,#0; bx lr` 只表示“继续会话”。

4. **异常路径全部清理。**
   分配的回调桩在正常结束、读回校验失败、异常、ON（KeyboardInterrupt）时
   都会释放；debug 设备一定关闭。

5. **ON 是 KeyboardInterrupt。**
   设备上 ON 不是普通按键位，而是中断正在运行的 Python 程序。这里显式捕获
   KeyboardInterrupt，当作“退出本应用”处理，而不是让 traceback 留在屏幕上。

6. **重连只在“初始化失败”时自动发生。**
   每次调用 USBMassStorageRun 都会重新挂 USB gadget，主机看到的是新设备插入。
   会话短于 MIN_SESSION_MS 视为未就绪 → 自动退避重试（有次数和总时长上限）；
   真正连上过再断开的，不自动重连，等用户按一个**新的**按键（先松开当前键）
   才重连，否则超时退出。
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
# 固件地址。来源：toolchain/sdk/include/hp_fwtable.h 与
# toolchain/sdk/fw/firmware-signatures.csv（20250915 固件）。
# 所有“按地址调用”的地方都在调用前核对指令字节；这些数字不能随手改。

_FW_BASE = 0x30600000                   # 固件 ELF 的 VMA
_FW_TABLE = 0x001FBCAC                  # SVC 桩表在固件映像里的偏移
_FW_STRIDE = 12
_FW_ID_MIN = 0x10000


def _fw_stub(sid):
    return _FW_BASE + _FW_TABLE + _FW_STRIDE * (sid - _FW_ID_MIN)


ADDR_MALLOC = _fw_stub(0x10037)         # 0x307FBF40：固件堆 malloc
ADDR_FREE = _fw_stub(0x1003A)           # 0x307FBF64：固件堆 free

USB_MASS_STORAGE_RUN = 0x300135AC       # SDKLIB_USBMassStorageRun 的实现
# 上面函数入口 16 字节；对不上说明不是本工具验证过的固件。
USB_RUN_SIGNATURE = (0xE92D47F0, 0xE3A07000, 0xE1A04000, 0xE1A0A001)

# OS ROM 里的 cache 助手（按地址调用，调用前逐字核对）
CLEAN_LINE = 0x3007E824                 # mcr p15,0,r0,c7,c10,1 ; bx lr
DRAIN = 0x3007E854                      # mov r0,#0 ; mcr c7,c10,4 ; bx lr
INVALIDATE_I = 0x3007E7E4               # mov r0,#0 ; mcr c7,c5,0 ; bx lr
CLEAN_LINE_SIGNATURE = (0xEE070F3A, 0xE1A0F00E)
DRAIN_SIGNATURE = (0xE3A00000, 0xEE070F9A, 0xE1A0F00E)
INVALIDATE_SIGNATURE = (0xE3A00000, 0xEE070F15, 0xE1A0F00E)

# 回调桩（Thumb，4 字节）：只返回 0 = "继续会话"，不碰任何内存。
#
#     00 20   movs r0, #0
#     70 47   bx   lr
#
# 回调约定（由 0x300135AC 的反汇编确认）：
#   r0 = 2  会话开始        返回非 0 会中止会话
#   r0 = 3  初始化失败/结束
#   r0 = 4  会话建立
#   r0 = 0  会话循环（r1 = 上一次是否有主机事务）
#   r0 = 5  会话结束（r1 = 是否发生过主机事务；本工具的 r1=0 参数下恒为 0）
# 全部返回 0 是唯一安全且符合固件预期的形态。
STUB = bytes((0x00, 0x20, 0x70, 0x47))

# 测试用：不碰 USB 硬件，用合成时长走一遍控制流。真机上保持 False。
SIMULATE = False
SIM_SESSIONS = []

MIN_SESSION_MS = 500                    # 短于这个时长 = USB 未就绪（没真正连上）
RETRY_MS = 800                          # 未就绪时的退避
MAX_QUICK_RETRIES = 5                   # 连续“未就绪”重试次数上限
MAX_TOTAL_MS = 10 * 60 * 1000           # 总时长上限：绝不把机器卡死
ASK_BEFORE_REARM_MS = 8000              # 会话结束后等用户按键的时间
KEY_RELEASE_MS = 1500                   # 会话结束后等按键松开的窗口


# ---------------------------------------------------------------------------
# 时钟：不同固件上的模块名不一样（这台机器上既没有 time 也没有 utime），
# 按可用性探测一次；全都没有/读失败时退回自增计数——只用于超时判断，够用。

_clock = None
_counter = [0]


def _counter_clock():
    _counter[0] += 1
    return _counter[0]


def _pick_clock():
    try:
        import utime as m
        f = getattr(m, "ticks_ms", None)
        if f is not None:
            return f
    except Exception:
        pass
    try:
        import hpprime as m
        f = getattr(m, "ticks", None)
        if f is not None:
            return f
    except Exception:
        pass
    return _counter_clock


def _ms():
    global _clock
    if _clock is None:
        _clock = _pick_clock()
    try:
        return int(_clock())
    except Exception:
        # 时钟读数失败不能把应用带崩；退回自增计数（超时会变久，但不会卡死）
        _clock = _counter_clock
        return int(_clock())


def _hp():
    try:
        import hpprime
        return hpprime
    except Exception:
        return None


def _sleep_ms(ms):
    """尽力而为的延时。短等待用时钟空转，避免把 50 ms 的按键轮询拖成 1 秒。"""
    if ms <= 0:
        return
    try:
        import utime as m
        m.sleep_ms(ms)
        return
    except Exception:
        pass
    hp = _hp()
    if hp is not None and ms >= 500:
        try:
            secs = (int(ms) + 999) // 1000
            hp.eval("WAIT(%d)" % (secs if secs > 0 else 1))
            return
        except KeyboardInterrupt:
            raise
        except Exception:
            pass
    t0 = _ms()
    while _ms() - t0 < ms:
        pass


class PrimeDebug:
    """debug 设备：12 字节包，(0=读内存, 1=写内存, 2=调用)。"""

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

    def write_mem(self, addr, val):
        self.f.write(struct.pack("<III", 1, addr & 0xFFFFFFFF,
                                 val & 0xFFFFFFFF))

    def call(self, func_addr, *args):
        if len(args) > 4:
            raise ValueError("debug call supports at most 4 arguments")
        buf = bytearray(12 + 4 * len(args))
        struct.pack_into("<III", buf, 0, 2, func_addr & 0xFFFFFFFF, len(args))
        off = 12
        for a in args:
            struct.pack_into("<I", buf, off, a & 0xFFFFFFFF)
            off += 4
        self.f.write(buf)
        # 固件把返回值写回包的第一个字
        return struct.unpack_from("<I", buf, 0)[0]


def _words(dbg, addr, count):
    data = dbg.read_mem(addr, 4 * count)
    return struct.unpack("<" + "I" * count, data)


def check_platform(dbg):
    """校验本工具依赖的固件入口。任何一项对不上都返回 False（拒绝调用）。"""
    try:
        if _words(dbg, USB_MASS_STORAGE_RUN, 4) != USB_RUN_SIGNATURE:
            return False
        if _words(dbg, CLEAN_LINE, 2) != CLEAN_LINE_SIGNATURE:
            return False
        if _words(dbg, DRAIN, 3) != DRAIN_SIGNATURE:
            return False
        if _words(dbg, INVALIDATE_I, 3) != INVALIDATE_SIGNATURE:
            return False
    except Exception:
        return False
    return True


def _flush_code(dbg, addr, size):
    """写完代码后的 cache 同步：clean D-cache 行 → drain → invalidate I-cache。

    只在 check_platform() 通过后调用（助手的三条指令已经核对过）。
    少任何一步都可能执行到旧字节，表现为随机重启。
    """
    a = addr & ~31
    end = addr + size
    while a < end:
        dbg.call(CLEAN_LINE, a)
        a += 32
    dbg.call(DRAIN)
    dbg.call(INVALIDATE_I)


class CodeLoader:
    def __init__(self, dbg):
        self.dbg = dbg
        self.allocations = []

    def load(self, code):
        raw = bytes(code)
        n = (len(raw) + 3) & ~3
        if n != len(raw):
            raw = raw + b"\x00" * (n - len(raw))
        addr = None
        try:
            addr = self.dbg.call(ADDR_MALLOC, n) & 0xFFFFFFFF
            if addr == 0 or (addr & 3):
                if addr:
                    self._free_raw(addr)
                return None
            self.allocations.append(addr)
            for i in range(0, n, 4):
                self.dbg.write_mem(addr + i,
                                   struct.unpack("<I", raw[i:i + 4])[0])
            # 读回校验：写坏了就不要调用，否则等于跳进垃圾地址
            back = self.dbg.read_mem(addr, n)
            if back != raw:
                self.free(addr)
                return None
            _flush_code(self.dbg, addr, n)
            return addr
        except BaseException:
            # 异常（含 ON 的 KeyboardInterrupt）时也要释放刚分配的块
            if addr:
                self.free(addr)
            raise

    def _free_raw(self, addr):
        try:
            self.dbg.call(ADDR_FREE, addr)
        except Exception:
            pass

    def free(self, addr):
        if addr in self.allocations:
            self.allocations.remove(addr)
            self._free_raw(addr)

    def free_all(self):
        for addr in list(self.allocations):
            self.free(addr)


def _wait_key_or_timeout(ms):
    """等一个**新的**按键（任意键返回 True），超时或失败返回 False。

    先等当前按住的键全部松开：用来结束 USB 会话的键（或任何残留的按住状态）
    不能立刻把应用又拉回重连。ON 会抛 KeyboardInterrupt（由 main 捕获）。
    """
    hp = _hp()
    if hp is None:
        _sleep_ms(ms)
        return False
    t0 = _ms()
    # 1) 等松开（只给一个短窗口）
    rel_deadline = t0 + (ms if ms < KEY_RELEASE_MS else KEY_RELEASE_MS)
    while _ms() < rel_deadline:
        try:
            down = int(hp.keyboard())
        except KeyboardInterrupt:
            raise
        except Exception:
            _sleep_ms(ms)
            return False
        if not down:
            break
        _sleep_ms(50)
    else:
        return False
    # 2) 等一次新的按下
    while _ms() - t0 < ms:
        try:
            if int(hp.keyboard()):
                return True
        except KeyboardInterrupt:
            raise
        except Exception:
            return False
        _sleep_ms(50)
    return False


def run_session(dbg, loader):
    """跑一次 USBMassStorageRun，返回本次会话时长（ms）；回调桩失败返回 0。"""
    if SIMULATE:
        return SIM_SESSIONS.pop(0) if SIM_SESSIONS else MIN_SESSION_MS
    addr = loader.load(STUB)
    if addr is None:
        print("[-] 回调桩分配/校验/刷缓存失败")
        return 0
    t0 = _ms()
    try:
        dbg.call(USB_MASS_STORAGE_RUN, addr | 1, 0)
    finally:
        # 先释放回调桩：即使下面的时钟读取抛异常，桩也不能泄漏。
        loader.free(addr)
        dt = _ms() - t0
    return dt


def main():
    dbg = None
    if not SIMULATE:
        try:
            dbg = PrimeDebug()
        except Exception as e:
            print("[-] 打不开 debug 设备：%s" % e)
            return 1
    print("[+] debug 设备已打开")

    if not SIMULATE:
        try:
            ok = check_platform(dbg)
        except KeyboardInterrupt:
            print("[*] 收到 ON（中断），退出。")
            if dbg:
                dbg.close()
            return 0
        except Exception:
            ok = False
        if not ok:
            print("[-] 固件入口字节不符（本工具只支持 20250915 固件）："
                  "拒绝调用，退出。")
            if dbg:
                dbg.close()
            return 1

    loader = CodeLoader(dbg)
    start = _ms()
    quick = 0
    sessions = 0
    try:
        while True:
            print("[*] 等待 USB 会话（请先插线 / 主机侧打开盘符）...")
            try:
                dt = run_session(dbg, loader)
            except KeyboardInterrupt:
                raise
            except Exception as e:
                print("[-] 会话异常：%s" % e)
                break
            sessions += 1
            if dt < MIN_SESSION_MS:
                # 初始化失败：主机根本没看到设备，重试不会造成“反复插拔”
                quick += 1
                print("[!] USB 未就绪（%d ms），%d ms 后重试（%d/%d）"
                      % (dt, RETRY_MS, quick, MAX_QUICK_RETRIES))
                if quick >= MAX_QUICK_RETRIES:
                    print("[-] 连续 %d 次未就绪：查线材/端口/主机，退出。" % quick)
                    break
            else:
                # 真连过又断了。再自动重连，主机就会看到“新设备插入”，
                # 所以交给用户决定。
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
    except KeyboardInterrupt:
        # 设备上的 ON 键会中断 Python 程序；当作“用户要求退出”处理。
        print("[*] 收到 ON（中断），退出。")
    finally:
        try:
            loader.free_all()
        except Exception:
            pass
        if dbg:
            dbg.close()
        print("[*] 会话计数 %d，debug 设备已关闭" % sessions)
    return 0


if __name__ == "__main__":
    main()
