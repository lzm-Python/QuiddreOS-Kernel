/* b19 自检：线程共享地址空间 / uid 升降权 / TSC 时钟 */
#include "libc.h"

static volatile int g_flag;
static volatile int g_uid_in_thread;

static void worker(void *arg) {
    int *p = (int *)arg;
    g_uid_in_thread = sys_getuid();
    *p = 4242;
    g_flag = 1;
    sys_exit(0);
}

int main(void) {
    printf("THR UID %d\n", sys_getuid());

    void *st = sys_mmap(2 * 4096, 3);
    if (!st) {
        puts("THR MMAP FAIL");
        return 1;
    }
    int shared = 0;
    int tid = sys_thread(worker, (char *)st + 2 * 4096 - 16, &shared);
    if (tid < 0) {
        puts("THR SPAWN FAIL");
        return 1;
    }
    printf("THR SPAWNED AS TASK %d\n", tid);

    unsigned long t0 = sys_clock();
    for (int i = 0; i < 40 && !g_flag; i++) {
        sys_sleep(10);
    }
    unsigned long t1 = sys_clock();

    if (g_flag && shared == 4242 && g_uid_in_thread == sys_getuid()) {
        puts("THR SHARED MEM OK");
    } else {
        puts("THR SHARED MEM BAD");
    }
    printf("THR TSC DELTA %lu\n", (t1 - t0) / 1000000ul);

    int r1 = sys_setuid(1000);
    printf("THR SETUID 1000 -> %d, NOW %d\n", r1, sys_getuid());
    int r2 = sys_setuid(0);
    puts(r2 < 0 ? "THR ESCALATE DENIED" : "THR ESCALATE ALLOWED");
    return 0;
}
