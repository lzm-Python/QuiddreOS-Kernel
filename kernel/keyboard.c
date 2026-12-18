#include "k.h"
#include "io.h"

#define KB_BUF 128

static const char g_map[128] = {
    0,   27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',
    '\t', 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n',
    0,   'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',
    0,   '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0,
    '*', 0,   ' ',
};

static char g_buf[KB_BUF];
static volatile int g_head, g_tail;
static volatile int g_owner; /* 0 = 内核控制台，其它值 = 抢走键盘的任务号 */

static void keyboard_irq(struct regs *r) {
    (void)r;
    uint8_t sc = inb(0x60);
    if (sc & 0x80) {
        return; /* key release */
    }
    if (sc >= sizeof(g_map)) {
        return;
    }
    char c = g_map[sc];
    if (!c) {
        return;
    }
    int next = (g_head + 1) % KB_BUF;
    if (next != g_tail) {
        g_buf[g_head] = c;
        g_head = next;
        sched_wake(KBD_CHAN); /* 有键了，等键盘的任务可以醒 */
    }
}

void keyboard_init(void) {
    while (inb(0x64) & 0x01) {
        (void)inb(0x60); /* drain */
    }
    irq_register(1, keyboard_irq);
}

void keyboard_set_owner(int tid) { g_owner = tid; }
int keyboard_owner(void) { return g_owner; }

int keyboard_getchar(void) {
    if (g_head == g_tail) {
        return -1;
    }
    char c = g_buf[g_tail];
    g_tail = (g_tail + 1) % KB_BUF;
    return (unsigned char)c;
}
