#include "k.h"

/*
 * 第十七批：栈保护（-fstack-protector-strong）
 *
 * 编译器在每个有数组/取地址局部变量的函数入口比对 g_guard，溢出就打爆。
 * 初值不是 0（免得 .bss 全零时被猜到），cap_init 之后再换成 TSC 搅出来的随机值。
 */
unsigned long __stack_chk_guard = 0x00000F1E5A17C0DEull;

void stackguard_init(void) {
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    unsigned long v = ((unsigned long)hi << 32) | lo;
    v ^= 0x9E3779B97F4A7C15ull;
    if (v == 0) {
        v = 0x00C0FFEE00BADC0DEull;
    }
    __stack_chk_guard = v;
}

void __stack_chk_fail(void) {
    panic("stack smashing detected (canary mismatch)");
}
