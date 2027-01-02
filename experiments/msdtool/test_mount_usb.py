"""主机上验证 msd 的控制流与安全关键路径（不碰 USB 硬件）。

覆盖：
  * 连续未就绪会放弃 / 真连过再断开先问后退出 / 初始化失败才自动重试；
  * 回调桩：写完读回校验、clean D-cache + drain + invalidate I-cache、
    异常/ON 时释放、校验失败不调用；
  * 固件入口字节校验（USB 函数与 cache 助手）；
  * 重连等键要求“先松开再新按”，避免用结束会话的键立刻重连；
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


def run(sessions, retries=15):
    old_sim = M.SIMULATE
    old_sessions = list(M.SIM_SESSIONS)
    old_retries = M.MAX_QUICK_RETRIES
    M.SIMULATE = True
    M.SIM_SESSIONS = list(sessions)
    M.MAX_QUICK_RETRIES = retries
    try:
        _rc, lines = _capture(M.main)
        return lines
    finally:
        M.SIMULATE = old_sim
        M.SIM_SESSIONS = old_sessions
        M.MAX_QUICK_RETRIES = old_retries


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
# 原有控制流

def test_short_sessions_give_up():
    lines = run([10] * 20, retries=3)
    assert any("USB 未就绪" in l for l in lines), lines
    assert any("连续 3 次未就绪" in l for l in lines), lines
    print("ok  连续未就绪会放弃（不会无限重试）")


def test_real_session_asks_before_rearm():
    lines = run([10, 5000], retries=3)
    text = "\n".join(lines)
    assert "会话结束" in text, lines
    assert "按任意键立刻重连" in text, lines
    assert "未按键，退出" in text, lines
    assert text.count("等待 USB 会话") == 2, lines
    print("ok  真连过再断开会先问，不自动重连")


def test_init_failures_retry_then_give_up():
    lines = run([10] * 20, retries=5)
    text = "\n".join(lines)
    assert "连续 5 次未就绪" in text, lines
    assert "会话结束" not in text, lines
    print("ok  初始化失败才自动重试，且会放弃")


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

    def raise_interrupt(dbg, loader):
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
    test_short_sessions_give_up()
    test_real_session_asks_before_rearm()
    test_init_failures_retry_then_give_up()
    test_loader_cleans_dcache_then_drains_then_invalidates()
    test_loader_cleans_every_line_of_longer_code()
    test_loader_rejects_bad_readback_and_frees()
    test_loader_frees_on_exception()
    test_platform_signatures_accepted()
    test_platform_rejects_wrong_firmware()
    test_main_refuses_on_bad_firmware()
    test_wait_key_needs_release_then_fresh_press()
    test_wait_key_ignores_key_held_forever()
    test_wait_key_times_out_without_press()
    test_main_exits_cleanly_on_on_key()
    print("全部通过")
