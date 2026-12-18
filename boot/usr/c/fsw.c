/* QK 0.2 第五批：文件系统写路径的用户态验收
 * 一路只用我们自己的 syscall：open/write/read/close/unlink。 */
#include "libc.h"

static char rbuf[2048];

int main(void) {
    puts("[fsw] libc up: printf works, malloc is a bump pointer at 0x3000000");

    char *big = (char *)malloc(600);
    memset(big, 'A', 600);
    memcpy(big + 590, "\n", 2);

    long fd = sys_open("t1.txt", 1);
    printf("[fsw] open t1.txt = %d\n", fd);
    if (fd >= 0) {
        const char *line = "[t1] first line written by a ring3 C program\n";
        sys_write(fd, line, strlen(line));
        sys_write(fd, "[t1] second line, still the same fd\n", 37);
        sys_write(fd, big, 600);
        long rc = sys_close(fd);
        printf("[fsw] close t1.txt = %d\n", rc);
    }

    fd = sys_open("t1.txt", 0);
    printf("[fsw] reopen t1.txt = %d\n", fd);
    if (fd >= 0) {
        long n = sys_read(fd, rbuf, sizeof(rbuf) - 1);
        if (n > 0) {
            rbuf[n] = 0;
            printf("[fsw] read back %d bytes:\n", n);
            sys_write(1, rbuf, (size_t)n);
        }
        sys_close(fd);
    }

    fd = sys_open("t2.txt", 1);
    if (fd >= 0) {
        sys_write(fd, "[t2] small file for the unlink test\n", 37);
        sys_close(fd);
    }
    printf("[fsw] unlink t2.txt = %d\n", sys_unlink("t2.txt"));
    printf("[fsw] unlink nope.txt = %d (should be negative)\n", sys_unlink("nope.txt"));
    printf("[fsw] done, exit(0)\n");
    return 0;
}
