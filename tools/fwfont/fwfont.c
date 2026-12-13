/* fwfont -- 用固件自带的字体画字（对比 SDK 内置字体）。
 *
 * 固件映像里带着一套真正的点阵字体（BDF 文本，HP_mini，6x8 单元，226 个字形）。
 * `nb_fwfont_attach_scan()` 按**内容**在映像里找 "STARTFONT"（不写死地址，固件
 * 换版也有效），之后 `nb_text_fw()` 就地在固件只读映像里解析并绘制——**不拷贝、
 * 不内嵌、不额外占内存**。
 *
 * 为什么不能用固件自己的文字服务：这个 build 没有注册任何字体对象（id 表在未被
 * 映像的 RAM 区），ROM 的文字入口还会解引用一块不存在于映像里的状态区。详见
 * toolchain/sdk/notes/NOTES-firmware-fonts.md。
 *
 * 注意：`nb_text_fw` 的 y 是**基线**（不是顶边），scale 是整数放大。
 */
#include <nbapp.h>

void nb_main(void)
{
    int have;

    nb_fwfont_attach_scan();          /* 找得到就用，找不到自动回落到内置字体 */
    have = nb_fwfont_ready();

    nb_cls(NB_WHITE);

    /* 对照：SDK 内置 5x8 */
    nb_text(6, 6, "SDK builtin 5x8:", NB_GREY);
    nb_text(6, 22, "The quick brown fox 0123456789", NB_BLACK);

    /* 固件字体，原始大小 */
    nb_text(6, 50, have ? "firmware HP_mini, 1:1:" : "firmware font NOT found",
            have ? NB_GREY : NB_RED);
    if (have) {
        nb_text_fw(6, 70, "The quick brown fox 0123456789", NB_BLACK, 1);
        nb_text_fw(6, 84, "!#$%&'()*+,-./:;<=>?@[\\]^_`{|}~", NB_BLACK, 1);
    }

    /* 同一份字形数据，放大 3 倍 */
    nb_text(6, 108, "scale 3:", NB_GREY);
    if (have) {
        nb_text_fw(6, 140, "HP Prime", NB_RED, 3);
        nb_text_fw(6, 172, "0123456789", 0x004080, 3);
        nb_printf_at(6, 190, NB_GREY, "height %d px, width %d px",
                     nb_fwfont_height(), nb_fwfont_width("0123456789"));
    }

    nb_text(6, 214, "parsed in place from the firmware image", NB_GREY);
    nb_wait_key_ms(8000);              /* 八秒后或任意键离开 */
}
