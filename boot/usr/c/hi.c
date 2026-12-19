/* hi.qe —— 最简的 ring3 程序：证明"打印"已经走控制台服务，出现在 wm 终端里 */
#include "libc.h"

int main(void) {
    printf("hi from ring3, this line went through the console service\n");
    printf("argv is not a thing yet, but %s works\n", "printf");
    puts("bye");
    return 0;
}
