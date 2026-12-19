/* QK 0.2 第十六批：常驻的 ring3 键盘驱动
 *
 * 内核只把原始扫描码从 fd 3 丢过来，翻译、Shift 全在这里做。
 * 翻出来的字符注册成 "kbd" 服务，wm.qe 连着它读。驱动没有退出路径：
 * 它退出就等于键盘没了，所以内核会把它重新拉起来。
 */
#include "libc.h"

static const char map[128] = {
    0,   27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',
    '\t', 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n',
    0,   'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',
    0,   '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0,
    '*', 0,   ' ',
};

int main(void) {
    puts("[drv] kbdsvc: scancodes in, characters out, no kernel decoder");

    int p[2];
    if (sys_pipe(p) != 0) {
        puts("[drv] pipe failed");
        return 1;
    }
    printf("[drv] register kbd -> %d\n", (int)sys_register("kbd", p[0]));

    sys_set_nonblock(3, 1);
    int shift = 0;
    for (;;) {
        unsigned char sc = 0;
        long n = sys_read(3, &sc, 1);
        if (n == 0) {
            sys_sleep(4);
            continue;
        }
        if (n < 0) {
            sys_sleep(2);
            continue;
        }
        if (sc == 0x2A || sc == 0x36) {
            shift = 1;
            continue;
        }
        if (sc == 0xAA || sc == 0xB6) {
            shift = 0;
            continue;
        }
        if (sc & 0x80) {
            continue;
        }
        char c = map[sc];
        if (!c) {
            continue;
        }
        if (shift && c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        }
        long w = sys_write(p[1], &c, 1);
        if (w != 1) printf("[drv] write %c -> %d\n", c, (int)w);
    }
}
