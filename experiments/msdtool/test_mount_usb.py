"""主机上验证重连逻辑（不碰 USB 硬件）。"""
import io
import sys

import mount_usb as M


def run(sessions, retries=15):
    M.SIMULATE = True
    M.SIM_SESSIONS = list(sessions)
    M.MAX_QUICK_RETRIES = retries
    out = io.StringIO()
    old = sys.stdout
    sys.stdout = out
    try:
        M.main()
    finally:
        sys.stdout = old
    return out.getvalue().splitlines()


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
    # 没有按键时不得自动重连（否则主机会反复看到新设备）
    assert "未按键，退出" in text, lines
    assert text.count("等待 USB 会话") == 2, lines
    print("ok  真连过再断开会先问，不自动重连")


def test_init_failures_retry_then_give_up():
    lines = run([10] * 20, retries=5)
    text = "\n".join(lines)
    assert "连续 5 次未就绪" in text, lines
    assert "会话结束" not in text, lines      # 从没真连上，不该走"会话结束"分支
    print("ok  初始化失败才自动重试，且会放弃")


if __name__ == "__main__":
    test_short_sessions_give_up()
    test_real_session_asks_before_rearm()
    test_init_failures_retry_then_give_up()
    print("全部通过")
