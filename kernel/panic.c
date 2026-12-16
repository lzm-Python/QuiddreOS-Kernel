#include "k.h"
#include "io.h"

static void dump_regs(struct regs *r) {
    kprintf("rax %p  rbx %p  rcx %p\n", (void *)r->rax, (void *)r->rbx, (void *)r->rcx);
    kprintf("rdx %p  rsi %p  rdi %p\n", (void *)r->rdx, (void *)r->rsi, (void *)r->rdi);
    kprintf("rbp %p  rsp %p\n", (void *)r->rbp, (void *)r->rsp);
    kprintf("r8  %p  r9  %p  r10 %p\n", (void *)r->r8, (void *)r->r9, (void *)r->r10);
    kprintf("r11 %p  r12 %p  r13 %p\n", (void *)r->r11, (void *)r->r12, (void *)r->r13);
    kprintf("r14 %p  r15 %p\n", (void *)r->r14, (void *)r->r15);
    kprintf("rip %p  cs %lx  rflags %p\n", (void *)r->rip, r->cs, (void *)r->rflags);
    kprintf("vec %lu  errcode %p\n", r->vector, (void *)r->err);
}

void panic_regs(const char *why, struct regs *r) {
    cpu_cli();
    kprintf("\n[PANIC] %s\n", why);
    kprintf("QK " QK_VERSION " halted at tick %lu\n", timer_ticks());
    if (r) {
        dump_regs(r);
    }
    kprintf("[PANIC] system halted. power off the machine.\n");
    for (;;) {
        cpu_halt();
    }
}

void panic(const char *fmt, ...) {
    cpu_cli();
    kprintf("\n[PANIC] ");
    va_list ap;
    va_start(ap, fmt);
    kvprintf(fmt, ap);
    va_end(ap);
    kprintf("\nQK " QK_VERSION " halted at tick %lu\n", timer_ticks());
    kprintf("[PANIC] system halted. power off the machine.\n");
    for (;;) {
        cpu_halt();
    }
}
