#include "k.h"
#include "io.h"

#define PIT_HZ 1000
#define PIT_BASE 1193182

static volatile uint64_t g_ticks;

static void timer_irq(struct regs *r) {
    g_ticks++;
    sched_tick(r); /* 时间片到点就在这里换栈 */
}

void timer_init(void) {
    uint32_t divisor = PIT_BASE / PIT_HZ;
    outb(0x43, 0x36); /* channel 0, lobyte/hibyte, mode 3 */
    outb(0x40, (uint8_t)(divisor & 0xFF));
    outb(0x40, (uint8_t)((divisor >> 8) & 0xFF));
    irq_register(0, timer_irq);
}

uint64_t timer_ticks(void) {
    return g_ticks;
}

