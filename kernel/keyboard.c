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
static struct pipe *g_pipe; /* 用户态键盘驱动的入口管道：原始扫描码从这里流出去 */
static int g_pipe_mode;

static void keyboard_irq(struct regs *r) {
    (void)r;
    uint8_t sc = inb(0x60);

    /* 有用户态驱动盯着就直接把原始扫描码丢给它（含松开事件，Shift 得靠这个） */
    if (g_pipe_mode && g_pipe && pipe_readers(g_pipe) > 0) {
        pipe_write(g_pipe, &sc, 1);
        sched_wake((uint64_t)g_pipe);
        return;
    }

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
    event_key((int)(unsigned char)c);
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

/* 打开"键盘交给用户态"的模式：之后中断只往管道里塞扫描码 */
struct pipe *keyboard_to_pipe(void) {
    if (!g_pipe) {
        g_pipe = pipe_create();
        pipe_add_writer(g_pipe); /* 内核自己算这一端，否则读端立刻拿到 EOF */
    }
    g_pipe_mode = 1;
    kprintf("[kbd] keyboard handed to a user-space driver\n");
    return g_pipe;
}

int keyboard_driver_mode(void) { return g_pipe_mode; }
int keyboard_owner(void) { return g_owner; }

int keyboard_getchar(void) {
    if (g_head == g_tail) {
        return -1;
    }
    char c = g_buf[g_tail];
    g_tail = (g_tail + 1) % KB_BUF;
    return (unsigned char)c;
}
