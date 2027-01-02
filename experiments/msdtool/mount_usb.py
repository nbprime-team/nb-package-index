"""把计算器挂成 U 盘（USB mass storage），每次启动只挂一次，重连由用户按键触发。

这条路径上有几个会直接表现为“时好时坏 / 反复掉线 / 主机反复看到新设备”的坑，
必须按下面的方式处理：

1. **回调桩写完必须 clean D-cache + drain + invalidate I-cache。**
   桩是写进固件堆再让固件当代码调用的；ARM926 的 D/I cache 分开。
   只做 `invalidate I` 时，CPU 取指可能拿到还在脏 D-cache 行里的旧字节 →
   随机指令 → 重启。这里调用 OS ROM 的 clean_line/drain/invalidate_i 三个
   助手（地址见 toolchain/sdk/include/hp_fwtable.h），每次调用前核对指令字节。

2. **固件入口地址先校验。**
   `USBMassStorageRun` 和三个 cache 助手的指令字节与 20250915 固件绑定；
   对不上时打印错误并退出，绝不“先 call 再说”。

3. **回调只返回 0，不碰内存。**
   回调由固件在 USB 上下文里调用；4 字节 Thumb 桩 `movs r0,#0; bx lr`
   只表示“继续会话”。

4. **绝不自动重连。**
   每次调用 `USBMassStorageRun` 都会把 USB gadget 重新挂上去，主机看到的就是
   “拔出 → 插入一个新设备”。所以只要自动重连，主机就会每隔几秒弹一次新 U 盘。
   现在每次启动只调用一次：会话结束就打印时长并等用户按键，按了才重连，
   不按就退出。

5. **会话期间把 USB 线检测脚 GPF3 固定为输入（本次主要修复）。**
   固件主循环（0x30012a3c）读 GPF3 的方式是：先把 GPFCON 里的 GPF3 从
   EINT 改成输入，**紧接着**读 GPFDAT，再把 GPFCON 恢复成 EINT；循环里每秒
   做几十万次。而固件自己读同一个脚时会先延时（0x3000d180 在设输入后空转
   100 次循环才读），说明模式切换后立即读并不可靠。偶发读到低电平就会让
   `USBMassStorageRun` 以为线被拔了，直接返回 → 主机掉线（之后旧版本还会
   自动重连 → 新设备反复出现）。
   所以这里在调用前把 GPF3 固定成输入（之后固件每次“切换”都是同一个值，
   没有切换开销），会话结束再把原模式恢复。恢复前读一次 GPFDAT，把
   GPF3/GPF5 的电平打到屏幕上，方便确认到底是不是检测脚变低。

6. **异常路径全部清理。**
   分配的回调桩在正常结束、读回校验失败、异常、ON（KeyboardInterrupt）时
   都会释放；GPFCON 一定恢复；debug 设备一定关闭。

7. **ON 是 KeyboardInterrupt。**
   设备上 ON 不是普通按键位，而是中断正在运行的 Python 程序。这里显式捕获
   KeyboardInterrupt，当作“退出本应用”处理，而不是让 traceback 留在屏幕上。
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
# 第二个参数 r1（固件里叫 sl）：反汇编 0x30013344 显示它只被当布尔值用一次
# （0x3001336c: cmp r0,#0; beq），两条路径唯一的区别：
#   sl = 0 → 直接 0x30070de4(0) 选中 0 号盘，**不**碰固件自己的 vfat 挂载；
#   sl = 1 → 先跑 0x30013344 的“卷准备”循环：查每个盘的文件系统类型，并对
#            匹配的卷调用 0x300408e0（→ 0x30047cb0，关闭/卸载该卷的 FAT 实例）。
# 也就是说 sl=1 才会把固件自己的 vfat 挂载卸掉、把卷干净地交给主机。
# sl=0（原版 msd 与社区的 USB.hpappdir 都用它）时固件这边还挂着同一个
# vfat 镜像，主机写盘与固件的 FAT 缓存同时存在 → 主机侧 chkdsk 报
# “无效的时间戳”/disk 事件 51（I/O 错误）。Upsilon 没有这个问题，因为那是
# 另一个操作系统，主机的块设备只有一个主人。所以默认传 1，短会话时可回退 0。
USB_ARG_RAW = 0                         # r1=0：原版行为（固件卷仍挂着）
USB_ARG_PREPARE = 1                     # r1=1：先卸载固件的 vfat 卷再交给主机
# 上面函数入口 16 字节；对不上说明不是本工具验证过的固件。
USB_RUN_SIGNATURE = (0xE92D47F0, 0xE3A07000, 0xE1A04000, 0xE1A0A001)

# OS ROM 里的 cache 助手（按地址调用，调用前逐字核对）
CLEAN_LINE = 0x3007E824                 # mcr p15,0,r0,c7,c10,1 ; bx lr
DRAIN = 0x3007E854                      # mov r0,#0 ; mcr c7,c10,4 ; bx lr
INVALIDATE_I = 0x3007E7E4               # mov r0,#0 ; mcr c7,c5,0 ; bx lr
CLEAN_LINE_SIGNATURE = (0xEE070F3A, 0xE1A0F00E)
DRAIN_SIGNATURE = (0xE3A00000, 0xEE070F9A, 0xE1A0F00E)
INVALIDATE_SIGNATURE = (0xE3A00000, 0xEE070F15, 0xE1A0F00E)

# S3C2416 GPIO（只碰 GPF3/GPF5 的模式与电平，见上面第 5 条）
GPFCON = 0x56000050
GPFDAT = 0x56000054
GPF3_MASK = 0x000000C0                  # GPFCON 的 GPF3 两位
GPF3_PIN = 0x00000008                   # GPFDAT 的 GPF3
GPF5_PIN = 0x00000020                   # GPFDAT 的 GPF5
GPF3_INPUT = 0                          # 00=输入 01=输出 10=EINT 11=保留

# 回调桩（Thumb，4 字节）：只返回 0 = "继续会话"，不碰任何内存。
#
#     00 20   movs r0, #0
#     70 47   bx   lr
#
# 回调约定（由 0x300135AC 的反汇编确认）：
#   r0 = 2  会话开始        返回非 0 会中止会话
#   r0 = 3  初始化失败/结束
#   r0 = 4  会话建立
#   r0 = 0/1 会话循环（r1 = 上一次的 r0）
#   r0 = 5  会话结束（r1 = 是否发生过主机事务）
# 全部返回 0 是唯一安全且符合固件预期的形态。
STUB = bytes((0x00, 0x20, 0x70, 0x47))

# 测试用：不碰 USB 硬件，用合成时长走一遍控制流。真机上保持 False。
SIMULATE = False
SIM_SESSIONS = []                       # 每项是时长 ms，或 (时长, GPF3, GPF5)

MIN_SESSION_MS = 500                    # 短于这个时长 = USB 未就绪/刚枚举就断开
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


def _word(dbg, addr):
    return struct.unpack("<I", dbg.read_mem(addr, 4))[0]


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


# ---------------------------------------------------------------------------
# USB 线检测脚（GPF3）稳定化与诊断

def _gpf3_mode_name(mode):
    try:
        return {0: "输入", 1: "输出", 2: "EINT", 3: "保留"}.get(int(mode), "?")
    except Exception:
        return "?"


def _fix_cable_pin(dbg):
    """把 GPF3 固定为输入，返回 (原 GPFCON, 原模式)；读失败返回 (None, None)。"""
    try:
        con = _word(dbg, GPFCON)
    except Exception:
        return None, None
    mode = (con & GPF3_MASK) >> 6
    if mode == GPF3_INPUT:
        return None, mode
    try:
        dbg.write_mem(GPFCON, (con & ~GPF3_MASK) | (GPF3_INPUT << 6))
    except Exception:
        # 写失败也返回 con：结束时再恢复一次（幂等），不会更糟
        pass
    return con, mode


def _restore_cable_pin(dbg, saved_con):
    """只恢复 GPF3 的模式位，不覆盖别的线程对其它引脚的改动。"""
    if saved_con is None:
        return
    try:
        cur = _word(dbg, GPFCON)
        new = (cur & ~GPF3_MASK) | (saved_con & GPF3_MASK)
        if new != cur:
            dbg.write_mem(GPFCON, new)
    except Exception:
        pass


def _read_pins(dbg):
    """GPF3、GPF5 的当前电平；GPF3 此时已是输入。失败返回 (None, None)。"""
    try:
        dat = _word(dbg, GPFDAT)
        return bool(dat & GPF3_PIN), bool(dat & GPF5_PIN)
    except Exception:
        return None, None


def _sim_next():
    x = SIM_SESSIONS.pop(0) if SIM_SESSIONS else MIN_SESSION_MS
    if isinstance(x, tuple):
        return x
    return (x, None, None)


def run_session(dbg, loader, arg=USB_ARG_PREPARE):
    """跑一次 USBMassStorageRun（只跑一次！）。

    arg 是固件的第二个参数（sl），见 USB_ARG_PREPARE / USB_ARG_RAW 的注释。
    返回 (时长 ms, 结束时 GPF3 电平, 结束时 GPF5 电平)；电平未知时为 None。
    回调桩分配/校验/刷缓存失败返回 (0, None, None)。
    """
    if SIMULATE:
        return _sim_next()
    addr = loader.load(STUB)
    if addr is None:
        print("[-] 回调桩分配/校验/刷缓存失败")
        return (0, None, None)

    saved, mode = _fix_cable_pin(dbg)
    if mode is not None:
        print("[*] GPF3 线检测脚启动前=%s%s"
              % (_gpf3_mode_name(mode),
                 "" if mode == GPF3_INPUT else "，会话期间固定为输入"))

    t0 = _ms()
    pin3 = pin5 = None
    try:
        try:
            dbg.call(USB_MASS_STORAGE_RUN, addr | 1, arg)
        finally:
            dt = _ms() - t0
            # 趁 GPF3 还是输入，读一次电平（固件自己在输入模式下读同一脚）
            pin3, pin5 = _read_pins(dbg)
            _restore_cable_pin(dbg, saved)
            loader.free(addr)
    finally:
        # 保证即使上面的清理里抛异常，GPF3 的模式也一定恢复
        _restore_cable_pin(dbg, saved)
    return (dt, pin3, pin5)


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


def _print_calc_clock():
    """打印计算器日期/时间；不在 FAT 可表示范围时给出警告（只在设备上）。"""
    hp = _hp()
    if hp is None:
        return
    try:
        d = hp.eval("Date")
        t = hp.eval("Time")
    except KeyboardInterrupt:
        raise
    except Exception:
        return
    print("[*] 计算器日期/时间：%s %s" % (d, t))
    try:
        year = int(float(d))
    except Exception:
        return
    if year < 1980 or year > 2107:
        print("[!] 日期年份 %s 不在 FAT 可表示的 1980–2107 内：写入 U 盘的"
              "目录项时间戳会无效，主机 chkdsk 会报“无效的时间戳”。"
              "请先在计算器设置里设好日期与时间。" % year)


def _pin_text(v):
    if v is None:
        return "未知"
    return "高" if v else "低"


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
    sessions = 0
    arg = USB_ARG_PREPARE
    try:
        _print_calc_clock()
        while True:
            if sessions and _ms() - start > MAX_TOTAL_MS:
                print("[-] 已达总时长上限，退出。")
                break
            sessions += 1
            if sessions == 1:
                print("[*] 等待 USB 会话（先插线；按 ON 退出）...")
            else:
                print("[*] 第 %d 次会话：重新挂上 USB..." % sessions)
            try:
                dt, pin3, pin5 = run_session(dbg, loader, arg)
            except KeyboardInterrupt:
                raise
            except Exception as e:
                print("[-] 会话异常：%s" % e)
                break

            print("[*] 会话结束：%d ms" % dt)
            if pin3 is not None or pin5 is not None:
                print("[*] 结束时线检测脚：GPF3=%s GPF5=%s"
                      % (_pin_text(pin3), _pin_text(pin5)))
            if pin3 is False:
                print("[!] GPF3 为低：USB 线/主机侧供电中断，"
                      "或本次会话在初始化阶段就没就绪。")
            short = dt < MIN_SESSION_MS
            if short:
                print("[!] 本次会话不足 %d ms：很可能 USB 未就绪或刚枚举就断开。"
                      % MIN_SESSION_MS)
                if arg == USB_ARG_PREPARE:
                    print("[!] 若主机始终看不到盘符：按任意键会用兼容参数重试"
                          "（固件不卸载卷，主机可能报 chkdsk 时间戳错误）。")
            print("[?] 按任意键重连（主机将再次看到一次新 U 盘）；ON 退出；"
                  "%d ms 内没有新按键则退出。" % ASK_BEFORE_REARM_MS)
            if not _wait_key_or_timeout(ASK_BEFORE_REARM_MS):
                print("[-] 未按键，退出（不会再自动重连）。")
                break
            print("[*] 收到按键，重新连接")
            if short and arg == USB_ARG_PREPARE:
                arg = USB_ARG_RAW
                print("[*] 已改用兼容参数（r1=0）：固件的 vfat 卷保持挂载")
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
