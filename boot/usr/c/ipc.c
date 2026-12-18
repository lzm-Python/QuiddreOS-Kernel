/* QK 0.2 第六批：管道 + 共享内存 + spawn 的父进程
 *
 * 顺序：建管道 -> 把自己和管道 fd 号写进共享内存 -> spawn 子程序 ->
 *       子程序按同一个 key 挂上内存、拿到 fd、往管道里写 -> 父进程读出来打印。
 */
#include "libc.h"

#define SHM_KEY 0x5150

int main(void) {
    puts("[ipc] parent: creating a pipe");

    int fds[2];
    long rc = sys_pipe(fds);
    printf("[ipc] pipe() = %d, read fd %d, write fd %d\n", rc, fds[0], fds[1]);
    if (rc != 0) {
        puts("[ipc] pipe failed, stop");
        return 1;
    }

    int *shm = (int *)sys_shm(SHM_KEY, 1);
    printf("[ipc] shm at %p\n", shm);
    if (!shm) {
        puts("[ipc] shm failed, stop");
        return 1;
    }
    shm[0] = fds[1]; /* 子进程要用的写端 */
    shm[1] = 0;      /* 子进程退出码 */

    long t = sys_spawn("ipc-child.qe");
    printf("[ipc] spawn ipc-child.qe = %d\n", t);
    if (t < 0) {
        puts("[ipc] spawn failed, stop");
        return 1;
    }

    char buf[256];
    int total = 0;
    for (;;) {
        long n = sys_read(fds[0], buf, sizeof(buf) - 1);
        if (n <= 0) {
            printf("[ipc] read returned %d, end of pipe\n", n);
            break;
        }
        buf[n] = 0;
        printf("[ipc] got %d bytes: %s", n, buf);
        total += n;
    }
    sys_close(fds[0]);
    printf("[ipc] total %d bytes through the pipe, child exit code in shm = %d\n",
           total, shm[1]);
    printf("[ipc] done\n");
    return 0;
}
