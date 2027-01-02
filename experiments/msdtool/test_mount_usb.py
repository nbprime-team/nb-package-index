"""主机上验证 msd 的控制流与安全关键路径（不碰 USB 硬件）。

覆盖：
  * 每次启动只挂一次 USB：会话结束绝不自动重连（不再产生“每隔几秒新 U 盘”）；
  * 只有用户按了一个**新的**键才重连（先松开再新按）；
  * 会话期间把 GPF3 固定为输入、结束恢复原模式；结束时读取 GPF3/GPF5 电平；
  * 回调桩：写完读回校验、clean D-cache + drain + invalidate I-cache、
    异常/ON 时释放、校验失败不调用；
  * 固件入口字节校验（USB 函数与 cache 助手）；
  * ON（KeyboardInterrupt）在主循环里被当作正常退出。
"""
import io
import struct
import sys

import mount_usb as M


def _capture(fn):
    out = io.StringIO()
    old = sys.stdout
    sys.stdout = out
    try:
        rc = fn()
    finally:
        sys.stdout = old
    return rc, out.getvalue().splitlines()


def run(sessions, keys=None):
    """用合成会话时长跑 main()；keys 是键盘掩码序列（默认一直没按键）。"""
    old = (M.SIMULATE, M._clock, M._hp)
    old_sessions = M.SIM_SESSIONS
    M.SIMULATE = True
    M.SIM_SESSIONS = list(sessions)
    M._clock = FakeClock()
    hp = FakeHP(keys if keys is not None else [0] * 100000)
    M._hp = lambda: hp                       # 同一个键盘状态贯穿整个 main()
    try:
        _rc, lines = _capture(M.main)
        return lines
    finally:
        M.SIMULATE, M._clock, M._hp = old
        M.SIM_SESSIONS = old_sessions


# ---------------------------------------------------------------------------
# 测试用的 debug 设备 / 键盘 / 时钟

class FakeDebug:
    def __init__(self):
        self.mem = {}
        self.calls = []
        self.freed = []
        self.next_addr = 0x42000000
        self.usb_error = None
        self.closed = False
        self.read_error = None

    def _put(self, addr, data):
        for i, b in enumerate(data):
            self.mem[addr + i] = b

    def _get(self, addr, n):
        return bytes(self.mem.get(addr + i, 0) for i in range(n))

    def read_mem(self, addr, size):
        if self.read_error is not None:
            e = self.read_error
            self.read_error = None
            raise e
        self.calls.append(("read", addr, size))
        return self._get(addr, size)

    def write_mem(self, addr, val):
        self.calls.append(("write", addr, val))
        self._put(addr, struct.pack("<I", val))

    def call(self, fn, *args):
        if fn == M.ADDR_MALLOC:
            addr = self.next_addr
            self.next_addr += 0x20
            self.calls.append(("call", fn, args))
            return addr
        if fn == M.ADDR_FREE:
            self.freed.append(args[0])
            self.calls.append(("call", fn, args))
            return 0
        if fn == M.USB_MASS_STORAGE_RUN and self.usb_error is not None:
            e = self.usb_error
            self.usb_error = None
            raise e
        self.calls.append(("call", fn, args))
        return 0

    def close(self):
        self.closed = True


def platform_debug():
    """带正确签名（20250915 固件）的 fake debug。"""
    dbg = FakeDebug()
    dbg._put(M.USB_MASS_STORAGE_RUN, struct.pack("<4I", *M.USB_RUN_SIGNATURE))
    dbg._put(M.CLEAN_LINE, struct.pack("<2I", *M.CLEAN_LINE_SIGNATURE))
    dbg._put(M.DRAIN, struct.pack("<3I", *M.DRAIN_SIGNATURE))
    dbg._put(M.INVALIDATE_I, struct.pack("<3I", *M.INVALIDATE_SIGNATURE))
    return dbg


def gpf_debug(con=0x80, dat=0x08):
    dbg = FakeDebug()
    dbg._put(M.GPFCON, struct.pack("<I", con))
    dbg._put(M.GPFDAT, struct.pack("<I", dat))
    return dbg


class FakeClock:
    def __init__(self, step=25):
        self.t = 0
        self.step = step

    def __call__(self):
        self.t += self.step
        return self.t


class FakeHP:
    def __init__(self, masks):
        self.masks = list(masks)
        self.calls = 0

    def keyboard(self):
        self.calls += 1
        if self.calls <= len(self.masks):
            return self.masks[self.calls - 1]
        return self.masks[-1] if self.masks else 0


# ---------------------------------------------------------------------------
# 控制流：只挂一次，绝不自动重连

def test_short_session_never_auto_reconnects():
    lines = run([10] * 20)
    text = "\n".join(lines)
    assert "会话结束：10 ms" in text, lines
    assert "未按键，退出" in text, lines
    assert "重新连接" not in text, lines
    assert text.count("等待 USB 会话") == 1, lines
    assert "第 2 次会话" not in text, lines
    print("ok  会话很短也不自动重连（主机只看到一次新设备）")


def test_many_simulated_sessions_do_not_loop():
    lines = run([10] * 20)
    text = "\n".join(lines)
    assert "会话计数 1，" in text, lines
    print("ok  未被按键触发时，无论有多少模拟会话都只跑一次")


def test_keypress_triggers_one_reconnect():
    # 第一次等键：松开(0) → 仍然按着? 序列 0,0,1 → 第三次读到新按下
    lines = run([10, 5000], keys=[0, 0, 1])
    text = "\n".join(lines)
    assert "收到按键，重新连接" in text, lines
    assert "第 2 次会话" in text, lines
    assert "会话计数 2，" in text, lines
    assert "未按键，退出" in text, lines
    print("ok  只有用户按了一个新键才重连一次")


def test_session_end_reports_pin_low_and_short_hint():
    lines = run([(10, False, True)])
    text = "\n".join(lines)
    assert "GPF3=低" in text, lines
    assert "GPF5=高" in text, lines
    assert "GPF3 为低" in text, lines
    assert "不足 500 ms" in text, lines
    print("ok  结束时打印 GPF3/GPF5 电平，并对短会话给出提示")


def test_long_session_with_pin_high():
    lines = run([(5000, True, False)])
    text = "\n".join(lines)
    assert "会话结束：5000 ms" in text, lines
    assert "GPF3=高" in text, lines
    assert "GPF5=低" in text, lines
    assert "不足 500 ms" not in text, lines
    print("ok  长会话按正常路径报告，不误报短会话")


def test_usb_call_passes_prepare_argument():
    old = M.SIMULATE
    M.SIMULATE = False
    try:
        dbg = platform_debug()
        loader = M.CodeLoader(dbg)
        M.run_session(dbg, loader)
        usb = [c for c in dbg.calls
               if c[0] == "call" and c[1] == M.USB_MASS_STORAGE_RUN]
        assert usb, dbg.calls
        assert usb[0][2][1] == M.USB_ARG_PREPARE, usb
        # 显式传 0 时就是老行为
        dbg2 = platform_debug()
        M.run_session(dbg2, M.CodeLoader(dbg2), M.USB_ARG_RAW)
        usb2 = [c for c in dbg2.calls
                if c[0] == "call" and c[1] == M.USB_MASS_STORAGE_RUN]
        assert usb2[0][2][1] == M.USB_ARG_RAW, usb2
        print("ok  默认用 r1=1（先让固件卸载 vfat 卷），也可显式传 r1=0")
    finally:
        M.SIMULATE = old


def test_short_session_retry_switches_to_raw_argument():
    old = (M.SIMULATE, M._clock, M._hp, M.run_session)
    args = []
    seq = [(10, True, True), (5000, True, True)]

    def fake_run(dbg, loader, arg=M.USB_ARG_PREPARE):
        args.append(arg)
        return seq.pop(0) if seq else (5000, True, True)

    hp = FakeHP([0, 0, 1])
    M.SIMULATE = True
    M._clock = FakeClock()
    M._hp = lambda: hp
    M.run_session = fake_run
    try:
        _rc, lines = _capture(M.main)
    finally:
        M.SIMULATE, M._clock, M._hp, M.run_session = old
    assert args == [M.USB_ARG_PREPARE, M.USB_ARG_RAW], args
    text = "\n".join(lines)
    assert "已改用兼容参数" in text, lines
    print("ok  短会话后按键重试会退回 r1=0 兼容参数")


def test_clock_out_of_fat_range_warns():
    class ClockHP:
        def __init__(self, date, time="120000"):
            self.date, self.time = date, time

        def eval(self, expr):
            return self.date if expr == "Date" else self.time

    old = M._hp
    try:
        M._hp = lambda: ClockHP("1970.0101")
        _rc, lines = _capture(M._print_calc_clock)
        assert any("不在 FAT 可表示" in l for l in lines), lines
        M._hp = lambda: ClockHP("2027.0102")
        _rc, lines = _capture(M._print_calc_clock)
        assert any("计算器日期/时间" in l for l in lines), lines
        assert not any("不在 FAT 可表示" in l for l in lines), lines
        print("ok  计算器日期超出 1980–2107 时给出时间戳告警")
    finally:
        M._hp = old


# ---------------------------------------------------------------------------
# 回调桩与 cache 同步

def test_loader_cleans_dcache_then_drains_then_invalidates():
    old = M.SIMULATE
    M.SIMULATE = False
    try:
        dbg = FakeDebug()
        loader = M.CodeLoader(dbg)
        addr = loader.load(M.STUB)
        assert addr and addr % 32 == 0, addr
        calls = [c for c in dbg.calls if c[0] == "call"]
        assert calls[0] == ("call", M.ADDR_MALLOC, (4,)), calls
        tail = calls[1:]
        assert tail[0] == ("call", M.CLEAN_LINE, (addr,)), calls
        assert tail[1] == ("call", M.DRAIN, ()), calls
        assert tail[2] == ("call", M.INVALIDATE_I, ()), calls
        # 读回校验必须在刷 cache 之前
        idx_read = max(i for i, c in enumerate(dbg.calls)
                       if c[0] == "read" and c[1] == addr)
        idx_clean = min(i for i, c in enumerate(dbg.calls)
                        if c[0] == "call" and c[1] == M.CLEAN_LINE)
        assert idx_read < idx_clean, dbg.calls
        # 数据确实写进去了
        assert dbg._get(addr, 4) == M.STUB
        loader.free_all()
        assert dbg.freed == [addr]
        print("ok  回调桩写完先 clean D-cache，再 drain，再 invalidate I-cache")
    finally:
        M.SIMULATE = old


def test_loader_cleans_every_line_of_longer_code():
    code = bytes(range(40))
    dbg = FakeDebug()
    loader = M.CodeLoader(dbg)
    addr = loader.load(code)
    cleans = [c[2][0] for c in dbg.calls
              if c[0] == "call" and c[1] == M.CLEAN_LINE]
    assert cleans == [addr, addr + 32], cleans
    assert dbg._get(addr, 40) == code
    print("ok  跨 32 字节行的代码会逐行 clean")


def test_loader_rejects_bad_readback_and_frees():
    dbg = FakeDebug()
    old_read = dbg.read_mem
    calls = [0]

    def read_mem(addr, size):
        data = old_read(addr, size)
        calls[0] += 1
        if calls[0] == 1:
            b = bytearray(data)
            b[0] ^= 0xFF
            return bytes(b)
        return data

    dbg.read_mem = read_mem
    loader = M.CodeLoader(dbg)
    assert loader.load(M.STUB) is None
    assert dbg.freed and not loader.allocations, (dbg.freed, loader.allocations)
    assert not any(c[0] == "call" and c[1] in (M.DRAIN, M.INVALIDATE_I)
                   for c in dbg.calls), dbg.calls
    print("ok  读回校验失败会释放回调桩，且不刷 cache / 不调用")


def test_loader_frees_on_exception():
    dbg = platform_debug()
    dbg.usb_error = RuntimeError("usb boom")
    loader = M.CodeLoader(dbg)
    old = M.SIMULATE
    M.SIMULATE = False
    try:
        try:
            M.run_session(dbg, loader)
            raise AssertionError("expected the USB error to propagate")
        except RuntimeError:
            pass
        assert not loader.allocations, loader.allocations
        assert dbg.freed, "stub not freed"
        print("ok  会话异常时回调桩被释放")
    finally:
        M.SIMULATE = old


# ---------------------------------------------------------------------------
# GPF3 线检测脚稳定化

def test_cable_pin_fixed_to_input_and_restored():
    old = M.SIMULATE
    M.SIMULATE = False
    try:
        dbg = gpf_debug(con=0x00000080, dat=M.GPF3_PIN | M.GPF5_PIN)
        loader = M.CodeLoader(dbg)
        (dt, pin3, pin5), lines = _capture(
            lambda: M.run_session(dbg, loader))
        assert pin3 is True and pin5 is True, (pin3, pin5)
        writes = [(a, v) for (k, a, v) in dbg.calls
                  if k == "write" and a == M.GPFCON]
        assert writes, dbg.calls
        assert (writes[0][1] & M.GPF3_MASK) == 0, writes
        assert (writes[-1][1] & M.GPF3_MASK) == 0x80, writes
        con = struct.unpack("<I", dbg._get(M.GPFCON, 4))[0]
        assert (con & M.GPF3_MASK) == 0x80, hex(con)
        assert any("EINT" in l for l in lines), lines
        print("ok  会话期间把 GPF3 从 EINT 固定为输入，结束后恢复 EINT")
    finally:
        M.SIMULATE = old


def test_cable_pin_already_input_untouched():
    old = M.SIMULATE
    M.SIMULATE = False
    try:
        dbg = gpf_debug(con=0x00000000, dat=M.GPF3_PIN)
        loader = M.CodeLoader(dbg)
        (dt, pin3, pin5), lines = _capture(
            lambda: M.run_session(dbg, loader))
        assert pin3 is True and pin5 is False, (pin3, pin5)
        assert not any(k == "write" and a == M.GPFCON
                       for (k, a, v) in dbg.calls), dbg.calls
        assert any("输入" in l for l in lines), lines
        print("ok  GPF3 本来就是输入时不写 GPFCON，照常读电平")
    finally:
        M.SIMULATE = old


def test_cable_pin_restored_on_exception():
    old = M.SIMULATE
    M.SIMULATE = False
    try:
        dbg = gpf_debug(con=0x00000080, dat=0)
        dbg.usb_error = RuntimeError("usb boom")
        loader = M.CodeLoader(dbg)
        try:
            M.run_session(dbg, loader)
            raise AssertionError("expected the USB error to propagate")
        except RuntimeError:
            pass
        con = struct.unpack("<I", dbg._get(M.GPFCON, 4))[0]
        assert (con & M.GPF3_MASK) == 0x80, hex(con)
        assert not loader.allocations, loader.allocations
        assert dbg.freed, "stub not freed"
        print("ok  会话异常时 GPF3 模式与回调桩都被恢复/释放")
    finally:
        M.SIMULATE = old


def test_cable_pin_write_failure_is_not_fatal():
    old = M.SIMULATE
    M.SIMULATE = False
    try:
        dbg = gpf_debug(con=0x00000080, dat=M.GPF3_PIN)
        old_write = dbg.write_mem
        state = [0]

        def write_mem(addr, val):
            if addr == M.GPFCON and state[0] == 0:
                state[0] = 1
                raise IOError("mmio write failed")
            return old_write(addr, val)

        dbg.write_mem = write_mem
        loader = M.CodeLoader(dbg)
        (dt, pin3, pin5), lines = _capture(
            lambda: M.run_session(dbg, loader))
        assert pin3 is True, pin3
        assert not loader.allocations, loader.allocations
        print("ok  GPFCON 写失败时仍能调用 USB 并正常结束")
    finally:
        M.SIMULATE = old


# ---------------------------------------------------------------------------
# 固件入口校验

def test_platform_signatures_accepted():
    assert M.check_platform(platform_debug())
    print("ok  20250915 固件的入口字节校验通过")


def test_platform_rejects_wrong_firmware():
    dbg = platform_debug()
    dbg._put(M.USB_MASS_STORAGE_RUN,
             struct.pack("<4I", 0, 0, 0, 0))
    assert not M.check_platform(dbg)

    good = platform_debug()
    bad = good._get(M.CLEAN_LINE, 8)
    good._put(M.CLEAN_LINE, bytes([bad[0] ^ 0xFF]) + bad[1:])
    assert not M.check_platform(good)

    good = platform_debug()
    bad = good._get(M.INVALIDATE_I, 12)
    good._put(M.INVALIDATE_I, bad[:8] + bytes([bad[8] ^ 0xFF]))
    assert not M.check_platform(good)
    print("ok  USB 入口/cache 助手字节不符时拒绝调用")


def test_main_refuses_on_bad_firmware():
    fake = platform_debug()
    old = (M.SIMULATE, M.PrimeDebug, M.check_platform)
    M.SIMULATE = False
    M.PrimeDebug = lambda: fake
    M.check_platform = lambda dbg: False
    try:
        rc, lines = _capture(M.main)
    finally:
        M.SIMULATE, M.PrimeDebug, M.check_platform = old
    assert rc == 1, rc
    assert any("拒绝调用" in l for l in lines), lines
    assert not any(c[0] == "call" and c[1] == M.USB_MASS_STORAGE_RUN
                   for c in fake.calls), fake.calls
    assert fake.closed
    print("ok  固件不符时 main 拒绝调用 USB 函数并关闭 debug")


# ---------------------------------------------------------------------------
# ON / 重连按键

def test_wait_key_needs_release_then_fresh_press():
    old = (M._clock, M._hp)
    M._clock = FakeClock()
    M._hp = lambda: FakeHP([1, 0, 0, 0, 1])
    try:
        assert M._wait_key_or_timeout(5000) is True
    finally:
        M._clock, M._hp = old
    print("ok  重连等键：先松开，再等一次新的按下")


def test_wait_key_ignores_key_held_forever():
    old = (M._clock, M._hp)
    M._clock = FakeClock()
    M._hp = lambda: FakeHP([1] * 1000)
    try:
        assert M._wait_key_or_timeout(5000) is False
    finally:
        M._clock, M._hp = old
    print("ok  按键一直按住（没有松开）不会触发重连")


def test_wait_key_times_out_without_press():
    old = (M._clock, M._hp)
    M._clock = FakeClock()
    M._hp = lambda: FakeHP([0] * 1000)
    try:
        assert M._wait_key_or_timeout(400) is False
    finally:
        M._clock, M._hp = old
    print("ok  没有新按键时超时返回 False")


def test_main_exits_cleanly_on_on_key():
    old_sim = M.SIMULATE
    old_run = M.run_session
    M.SIMULATE = True

    def raise_interrupt(dbg, loader, arg=0):
        raise KeyboardInterrupt

    M.run_session = raise_interrupt
    try:
        rc, lines = _capture(M.main)
    finally:
        M.SIMULATE = old_sim
        M.run_session = old_run
    text = "\n".join(lines)
    assert rc == 0, rc
    assert "收到 ON" in text, lines
    assert "debug 设备已关闭" in text, lines
    print("ok  ON（KeyboardInterrupt）被捕获并干净退出")


if __name__ == "__main__":
    test_short_session_never_auto_reconnects()
    test_many_simulated_sessions_do_not_loop()
    test_keypress_triggers_one_reconnect()
    test_session_end_reports_pin_low_and_short_hint()
    test_long_session_with_pin_high()
    test_usb_call_passes_prepare_argument()
    test_short_session_retry_switches_to_raw_argument()
    test_clock_out_of_fat_range_warns()
    test_loader_cleans_dcache_then_drains_then_invalidates()
    test_loader_cleans_every_line_of_longer_code()
    test_loader_rejects_bad_readback_and_frees()
    test_loader_frees_on_exception()
    test_cable_pin_fixed_to_input_and_restored()
    test_cable_pin_already_input_untouched()
    test_cable_pin_restored_on_exception()
    test_cable_pin_write_failure_is_not_fatal()
    test_platform_signatures_accepted()
    test_platform_rejects_wrong_firmware()
    test_main_refuses_on_bad_firmware()
    test_wait_key_needs_release_then_fresh_press()
    test_wait_key_ignores_key_held_forever()
    test_wait_key_times_out_without_press()
    test_main_exits_cleanly_on_on_key()
    print("全部通过")
