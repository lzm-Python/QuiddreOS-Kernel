/* QK 0.2 第六批：子进程，只用共享内存拿到 fd，往管道里写三段 */
#include "libc.h"

#define SHM_KEY 0x5150

int main(void) {
    int *shm = (int *)sys_shm(SHM_KEY, 1);
    if (!shm) {
        puts("[child] no shm, dying");
        return 1;
    }
    int wfd = shm[0];
    printf("[child] hello from task, shm at %p, write fd %d\n", shm, wfd);

    const char *lines[3] = {
        "[child] line one through the pipe\n",
        "[child] line two, same pipe, no copy in user space\n",
        "[child] line three, then close the write end\n",
    };
    for (int i = 0; i < 3; i++) {
        long n = sys_write(wfd, lines[i], strlen(lines[i]));
        printf("[child] wrote %d bytes\n", n);
    }
    sys_close(wfd);
    shm[1] = 42; /* 给父进程看：我正常跑完了 */
    puts("[child] exit(42)");
    return 42;
}
