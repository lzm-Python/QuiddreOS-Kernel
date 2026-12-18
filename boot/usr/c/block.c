/* QK 0.2 第七批：阻塞态验收
 * 自己建一条管道、留着写端但一个字不写，然后 read —— 任务进 block 态。
 * 这时 shell 还能用（键盘没被占），在 tasks 窗口里能看到它的状态是 block。 */
#include "libc.h"

int main(void) {
    int p[2];
    if (sys_pipe(p) != 0) {
        puts("[blk] pipe failed");
        return 1;
    }
    puts("[blk] pipe ready, reading from an empty pipe with the write end open");
    puts("[blk] this task should now sit in state 'block' forever");
    char c;
    long n = sys_read(p[0], &c, 1);
    printf("[blk] woke up with %d bytes: '%c'\n", n, c);
    return 0;
}
