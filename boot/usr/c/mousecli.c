/* QK 0.2 第九批：按名字订阅鼠标事件（二进制增量记录） */
#include "libc.h"

int main(void) {
    long fd = sys_connect("mouse");
    printf("[msc] connect(\"mouse\") = %d\n", fd);
    if (fd < 3) {
        puts("[msc] no mouse service, dying");
        return 1;
    }
    int16_t rec[3];
    for (;;) {
        long n = sys_read(fd, rec, sizeof(rec));
        if (n != (long)sizeof(rec)) {
            printf("[msc] service closed (%d)\n", (long)n);
            break;
        }
        printf("[msc] dx=%d dy=%d btn=%d\n", (long)(int)rec[0], (long)(int)rec[1], (long)(int)rec[2]);
    }
    sys_close(fd);
    return 0;
}
