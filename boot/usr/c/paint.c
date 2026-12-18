/* QK 0.2 第十一批：ring3 程序直接画像素
 *
 * 内核只给一块映射在 0x7000000 的像素内存和"贴到窗口"这一步，
 * 画什么、怎么动，全在这个程序里。
 */
#include "libc.h"

#define SURF ((volatile unsigned int *)0x7000000)
#define W 400
#define H 200

int main(void) {
    long rc = sys_surface(W, H);
    printf("[paint] sys_surface(%d, %d) = %d\n", W, H, rc);
    if (rc < 0) {
        puts("[paint] no surface, giving up");
        return 1;
    }
    puts("[paint] writing pixels at 0x7000000, the kernel only composites");

    unsigned t = 0;
    for (;;) {
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                unsigned sx = (unsigned)(x + t) & 63;
                unsigned sy = (unsigned)(y + t / 2) & 63;
                unsigned r = (unsigned)(sx * 4);
                unsigned g = (unsigned)(sy * 4);
                unsigned b = (unsigned)((255 - sx * 3) & 0xFF);
                unsigned bar = ((unsigned)(x + t) % 120) < 18 ? 0xC0 : 0;
                SURF[y * W + x] = (r << 16) | (g << 8) | (b + bar);
            }
        }
        t += 2;
        sys_sleep(40);
    }
}
