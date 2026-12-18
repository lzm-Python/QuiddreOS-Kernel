/* QK 0.2 第九批：用户态鼠标驱动
 *
 * 内核只剩两件事：把 AUX 的原始字节从 fd 3 丢过来，把 fd 4 上收到的增量
 * 拿去挪光标。PS/2 的三字节包、bit3 校验、符号扩展全在这个程序里。
 */
#include "libc.h"

static int8_t dx_of(unsigned char b0, unsigned char b1) {
    int dx = b1;
    if (b0 & 0x10) {
        dx |= ~0xFF;
    }
    if (b0 & 0x40) {
        dx = 0;
    }
    return (int8_t)dx;
}

static int8_t dy_of(unsigned char b0, unsigned char b2) {
    int dy = b2;
    if (b0 & 0x20) {
        dy |= ~0xFF;
    }
    if (b0 & 0x80) {
        dy = 0;
    }
    return (int8_t)dy;
}

int main(void) {
    puts("[msd] moused: kernel only forwards aux bytes, packets are built here");

    int app[2];
    if (sys_pipe(app) != 0) {
        puts("[msd] pipe failed");
        return 1;
    }
    printf("[msd] register mouse service -> %d\n", sys_register("mouse", app[0]));

    long t = sys_spawn("mousecli.qe", -1);
    printf("[msd] spawned a subscriber: task %d\n", t);

    sys_set_nonblock(3, 1);
    unsigned char pkt[3];
    int cycle = 0, done = 0;
    int16_t rec[3];

    for (;;) {
        if (done >= 4) {
            puts("[msd] 4 packets forwarded, mouse back to the kernel");
            return 0;
        }
        unsigned char b = 0;
        long n = sys_read(3, &b, 1);
        if (n == 0) {
            sys_sleep(4);
            continue;
        }
        if (cycle == 0 && ((b & 0x08) == 0 || (b & 0xC0) != 0)) {
            continue; /* 不是包首字节，丢掉 */
        }
        pkt[cycle++] = b;
        if (cycle < 3) {
            continue;
        }
        cycle = 0;
        rec[0] = dx_of(pkt[0], pkt[1]);
        rec[1] = -(int16_t)dy_of(pkt[0], pkt[2]); /* PS/2 向上为正，屏幕向下为正 */
        rec[2] = pkt[0] & 0x07;
        sys_write(4, rec, sizeof(rec)); /* 给内核：挪光标 */
        done++;
        printf("[msd] packet %d: dx=%d dy=%d btn=%d\n", (long)done,
               (long)(int)rec[0], (long)(int)rec[1], (long)(int)rec[2]);
        sys_write(app[1], rec, sizeof(rec)); /* 服务：二进制增量，谁来订都一样 */

    }
}
