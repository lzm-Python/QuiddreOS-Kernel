/* QK 0.2 第七批：句柄传递的父进程
 *
 * 两条管道：ctrl 只递句柄，data 才是数据通道。
 *   - spawn 时把 ctrl 读端继承给子进程（子进程 fd 3），这是它唯一的起点
 *   - 再把 data 写端通过 ctrl 递过去，自己只留读端
 * 递完之后父进程再往 data 写端写，会拿到 -1：那个句柄已经不在自己的表里了。
 */
#include "libc.h"

#define SHM_KEY 0x5151

int main(void) {
    puts("[ipc] parent: two pipes, one for handles, one for data");

    int ctrl[2], data[2];
    if (sys_pipe(ctrl) != 0 || sys_pipe(data) != 0) {
        puts("[ipc] pipe failed");
        return 1;
    }
    printf("[ipc] ctrl: read %d write %d\n", ctrl[0], ctrl[1]);
    printf("[ipc] data: read %d write %d\n", data[0], data[1]);

    int *shm = (int *)sys_shm(SHM_KEY, 1); /* 只用来回传退出码 */
    if (!shm) {
        puts("[ipc] shm failed");
        return 1;
    }
    shm[0] = 0;
    shm[1] = 0;

    long t = sys_spawn("ipc-child.qe", ctrl[0]);
    printf("[ipc] spawn ipc-child.qe = %d, it inherited ctrl read fd %d as fd 3\n", t, ctrl[0]);
    if (t < 0) {
        return 1;
    }

    long rc = sys_sendfd(ctrl[1], data[1]);
    printf("[ipc] sendfd(ctrl %d, data write %d) = %d\n", ctrl[1], data[1], rc);
    sys_close(ctrl[1]);
    printf("[ipc] writing to the old data write fd now gives: %d (handle moved)\n",
           sys_write(data[1], "x", 1));

    char buf[256];
    int total = 0;
    for (;;) {
        long n = sys_read(data[0], buf, sizeof(buf) - 1);
        if (n <= 0) {
            printf("[ipc] read returned %d, end of data pipe\n", n);
            break;
        }
        buf[n] = 0;
        printf("[ipc] got %d bytes: %s", n, buf);
        total += n;
    }
    sys_close(data[0]);
    printf("[ipc] total %d bytes, child exit code in shm = %d\n", total, shm[1]);
    return 0;
}
