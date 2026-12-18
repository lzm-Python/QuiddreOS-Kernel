/* QK 0.2 第八批：按名字找服务，不看 fd 号 */
#include "libc.h"

#define SHM_KEY 0x4B44

int main(void) {
    long fd = sys_connect("kbd");
    printf("[cli] connect(\"kbd\") = %d\n", fd);
    if (fd < 3) {
        puts("[cli] no keyboard service registered, dying");
        return 1;
    }
    puts("[cli] typing now goes: kernel irq -> scancode pipe -> kbdsvc -> this program");
    for (;;) {
        char c = 0;
        long n = sys_read(fd, &c, 1);
        if (n <= 0) {
            printf("[cli] kbd service closed (%d)\n", n);
            break;
        }
        printf("[cli] '%c'\n", c);
        if (c == 'q') {
            puts("[cli] got q, quitting");
            int *shm = (int *)sys_shm(SHM_KEY, 1);
            if (shm) {
                shm[0] = 1; /* 告诉驱动：可以收工了 */
            }
            break;
        }
    }
    sys_close(fd);
    return 0;
}
