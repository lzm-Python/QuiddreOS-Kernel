/* QK 0.2 第六批：用户态读键盘
 * read(0, ...) 会阻塞到有键为止，内核在系统调用里让出 CPU，用户态不空转。
 * 收到 'q' 结束。 */
#include "libc.h"

int main(void) {
    puts("[kb] type on the ps/2 keyboard, 'q' quits. this task owns fd 0 now");
    int n = 0;
    for (;;) {
        char c = 0;
        long got = sys_read(0, &c, 1);
        if (got != 1) {
            printf("[kb] read returned %d, leaving\n", got);
            return 1;
        }
        n++;
        if (c == '\n') {
            printf("[kb] %d: <enter>\n", n);
        } else if (c == '\b') {
            printf("[kb] %d: <backspace>\n", n);
        } else {
            printf("[kb] %d: '%c'\n", n, c);
        }
        if (c == 'q') {
            break;
        }
    }
    printf("[kb] %d keys read, giving the keyboard back to the shell\n", n);
    return 0;
}
