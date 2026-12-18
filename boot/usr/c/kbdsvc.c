/* QK 0.2 第八批：用户态键盘驱动
 *
 * 内核只把原始扫描码从 fd 3 丢过来，翻译、Shift、重复全在这里做——这是第一个
 * 从 ring0 搬出来的设备驱动。翻出来的字符注册成名为 "kbd" 的服务，
 * 谁 connect("kbd") 谁就能读到字符流。
 */
#include "libc.h"

static const char map[128] = {
    0,   27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',
    '\t', 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n',
    0,   'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',
    0,   '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0,
    '*', 0,   ' ',
};

#define SHM_KEY 0x4B44

int main(void) {
    puts("[drv] kbdsvc: I own the keyboard now, kernel only forwards scancodes");
    printf("[drv] scancode pipe = fd 3, translating in ring3\n");

    int p[2];
    if (sys_pipe(p) != 0) {
        puts("[drv] pipe failed");
        return 1;
    }
    long rc = sys_register("kbd", p[0]);
    printf("[drv] registered service \"kbd\" -> %d (read end kept by the registry)\n", rc);

    int *shm = (int *)sys_shm(SHM_KEY, 1);
    if (!shm) {
        puts("[drv] shm failed");
        return 1;
    }
    shm[0] = 0;

    long t = sys_spawn("kbcli.qe", -1);
    printf("[drv] spawned a client that will connect by name: task %d\n", t);

    sys_set_nonblock(3, 1); /* 轮询，才能随时收工把键盘还回去 */
    int shift = 0;
    for (;;) {
        if (shm[0]) {
            puts("[drv] client is done, giving the keyboard back to the kernel");
            return 0;
        }
        unsigned char sc = 0;
        long n = sys_read(3, &sc, 1);
        if (n == 0) {
            sys_sleep(5);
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
            continue; /* 其它键的松开事件 */
        }
        char c = map[sc];
        if (!c) {
            continue;
        }
        if (shift && c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        }
        sys_write(p[1], &c, 1);
    }
}
