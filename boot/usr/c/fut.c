/* fut.qe —— 第十八批自检：futex 超时 + 优先级 + 参数 + 堆顶
 * 预期：futex 等 300ms 后返回 -11（超时），setprio 回 3，args 为空串，brk 回堆上限。
 */
#include "libc.h"

static int g_word;

int main(void) {
    int v[7];
    sys_time(v);
    printf("[fut] futex 300ms 超时测试 start %02d:%02d:%02d\n", v[3], v[4], v[5]);

    sys_sleep(100); /* 先睡一下，把"刚起来第一次阻塞"和普通阻塞分开 */
    long rc = sys_futex(&g_word, 0, 0, 300);
    printf("[fut] futex 300ms -> %d (want -11)\n", (int)rc);

    long pr = sys_setprio(0, 3);
    printf("[fut] setprio(self,3) -> %d\n", (int)pr);

    char a[32];
    long an = sys_args(a, sizeof(a));
    printf("[fut] args len %d text '%s'\n", (int)an, a);

    void *top = (void *)sys_brk(0);
    printf("[fut] brk top %p\n", top);

    /* 唤醒路径：没人叫，值变了就该立刻回来 */
    g_word = 0;
    rc = sys_futex(&g_word, 0, 0, 5000);
    printf("[fut] futex long -> %d (want -11 after 5s)\n", (int)rc);
    puts("[fut] done");
    return 7;
}
