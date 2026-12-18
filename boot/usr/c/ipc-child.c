/* QK 0.2 第七批：继承来的 fd 3 + recvfd 拿数据写端 */
#include "libc.h"

#define SHM_KEY 0x5151

int main(void) {
    int *shm = (int *)sys_shm(SHM_KEY, 1);
    if (!shm) {
        puts("[child] no shm, dying");
        return 1;
    }
    printf("[child] my only fd is 3, inherited from the parent; calling recvfd(3)\n");
    long dfd = sys_recvfd(3);
    printf("[child] recvfd(3) -> %d (data pipe write end)\n", dfd);
    if (dfd < 3) {
        puts("[child] recvfd failed, dying");
        return 1;
    }
    sys_close(3);

    const char *lines[3] = {
        "[child] the handle came over a pipe, not a global table\n",
        "[child] parent already closed its own copy of this fd\n",
        "[child] three lines, then close, parent sees EOF\n",
    };
    for (int i = 0; i < 3; i++) {
        long n = sys_write(dfd, lines[i], strlen(lines[i]));
        printf("[child] wrote %d bytes to fd %d\n", n, dfd);
    }
    sys_close(dfd);
    shm[1] = 42;
    puts("[child] exit(42)");
    return 42;
}
