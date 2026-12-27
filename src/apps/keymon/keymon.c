/* keymon -- 键盘监视器：在真机上核对按键这条链路。
 *
 * 显示：最后一次按键的**原始扫描码**、按了多少次、以及已知键的名字。
 * 已知键只有五个，是实测出来的（Esc 0 / 左1 上2 右3 下4 / Enter 12）——
 * 其余键显示原始数字，因为**名字不是签名**：没实测过的就如实显示数字，
 * 不去猜。
 *
 * 系统侧全部由 nbapp 提供：钩子装配、事件解析、帧缓冲上屏、退出恢复。
 * 这个文件里只剩显示逻辑。
 *
 * 操作：任意键查看；Esc 退出；20 秒自我超时（绝不留下需要重启的机器）。
 */
#include <nbapp.h>
#include <nbapp_diag.h>

#define LIMIT_MS 20000

static const char *key_name(int code)
{
    switch (code) {
    case NB_KEY_ESC:   return "ESC";
    case NB_KEY_ON:    return "ON";
    case NB_KEY_LEFT:  return "LEFT";
    case NB_KEY_UP:    return "UP";
    case NB_KEY_RIGHT: return "RIGHT";
    case NB_KEY_DOWN:  return "DOWN";
    case NB_KEY_BACKSPACE: return "BACKSPACE";
    case NB_KEY_ENTER: return "ENTER";
    case NB_KEY_SPACE: return "SPACE";
    case NB_KEY_HOME:  return "HOME";
    case NB_KEY_APPS:  return "APPS";
    case NB_KEY_PLOT:  return "PLOT";
    case NB_KEY_NUM:   return "NUM";
    case NB_KEY_MENU:  return "MENU";
    case NB_KEY_VIEW:  return "VIEW";
    case NB_KEY_CAS:   return "CAS";
    case NB_KEY_SHIFT: return "SHIFT";
    case NB_KEY_ALPHA: return "ALPHA";
    default:           return "?";
    }
}

void nb_main(void)
{
    int last = NB_KEY_NONE, count = 0;

    for (;;) {
        int k = nb_key();

        if (k != NB_KEY_NONE) {
            last = k;
            count++;
            if (NB_KEY_IS_EXIT(k)) break;
            if (k == NB_KEY_ESC)
                break;
        }

        nb_cls(0x0d1117);
        nb_fill(0, 0, nb_screen_w(), 22, 0x1f6feb);
        nb_text(6, 6, "KEY MONITOR", NB_WHITE);

        nb_text(6, 34, nb_input_ok() ? "input: hook installed"
                                     : "input: none in this build",
                nb_input_ok() ? 0x7ee787 : 0xffa657);

        if (last == NB_KEY_NONE) {
            nb_text(6, 60, "press a key", 0x8b949e);
        } else {
            nb_printf_at(6, 60, 0xe6edf3, "code  %d", last);
            nb_text(6, 82, key_name(last), 0xe6edf3);
        }
        nb_printf_at(6, 108, 0x8b949e, "count %d", count);
        nb_printf_at(6, 126, 0x8b949e, "calls %u", (unsigned)nb_input_events());

        nb_text(6, 158, "Esc=0 L/U/R/D=1/2/3/4 Enter=12", 0x8b949e);
        nb_printf_at(6, 176, 0x8b949e, "elapsed %u ms", (unsigned)nb_millis());
        nb_printf_at(6, 194, 0xffa657, "auto-exit %d ms", LIMIT_MS);

        if (nb_millis() > LIMIT_MS)
            break;
        nb_delay(30);
    }
}
