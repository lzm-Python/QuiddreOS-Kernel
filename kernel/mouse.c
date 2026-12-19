#include "k.h"
#include "io.h"

/*
 * PS/2 鼠标：8042 的第二个端口（AUX），IRQ12。
 * 只要 3 字节包（滚轮鼠标的 4 字节包先不管，关掉滚轮模式即可）。
 */

static volatile int g_x = 512, g_y = 400;
static volatile int g_btn;
static volatile int g_packets;
static int g_cycle;
static struct pipe *g_pipe;      /* 驱动模式：原始字节往这里灌 */
static struct pipe *g_sink;      /* 驱动把解好的增量写回来，内核只管挪光标 */
static int g_pipe_mode;
static uint8_t g_last[3];
static int g_bad;

static void mouse_wait_write(void) {
    for (int i = 0; i < 100000; i++) {
        if ((inb(0x64) & 0x02) == 0) {
            return;
        }
    }
}

static void mouse_wait_read(void) {
    for (int i = 0; i < 100000; i++) {
        if (inb(0x64) & 0x01) {
            return;
        }
    }
}

static void mouse_write(uint8_t v) {
    mouse_wait_write();
    outb(0x64, 0xD4); /* 0xD4：下一个字节送给 AUX 设备 */
    mouse_wait_write();
    outb(0x60, v);
}

static uint8_t mouse_read(void) {
    mouse_wait_read();
    return inb(0x60);
}

static void mouse_irq(struct regs *r) {
    (void)r;
    uint8_t st = inb(0x64);
    if (!(st & 0x21)) { /* 没有数据，或者不是 AUX 的 */
        return;
    }
    uint8_t b = inb(0x60);

    /* 驱动模式：内核不认识包，原样丢给用户态；没人接就自己来 */
    if (g_pipe_mode && g_pipe && pipe_readers(g_pipe) > 0) {
        pipe_write(g_pipe, &b, 1);
        sched_wake(g_pipe);
        return;
    }

    static uint8_t pkt[3];
    if (g_cycle == 0 && ((b & 0x08) == 0 || (b & 0xC0) != 0)) {
        g_bad++;
        return; /* bit3 必须有、溢出位（6/7）不能有，否则不是包首字节 */
    }
    pkt[g_cycle++] = b;
    if (g_cycle < 3) {
        return;
    }
    g_cycle = 0;
    g_packets++;
    g_last[0] = pkt[0];
    g_last[1] = pkt[1];
    g_last[2] = pkt[2];

    int dx = (int)pkt[1];
    int dy = (int)pkt[2];
    if (pkt[0] & 0x10) { dx |= ~0xFF; }  /* 符号扩展 */
    if (pkt[0] & 0x20) { dy |= ~0xFF; }
    if (pkt[0] & 0x40) { dx = 0; }
    if (pkt[0] & 0x80) { dy = 0; }

    g_btn = pkt[0] & 0x07;
    g_x += dx;
    g_y -= dy; /* PS/2 的 y 轴向上为正 */
    if (g_x < 0) { g_x = 0; }
    if (g_y < 0) { g_y = 0; }
    uint64_t w = gfx_width(), h = gfx_height();
    if (w && g_x > (int)w - 2) { g_x = (int)w - 2; }
    if (h && g_y > (int)h - 2) { g_y = (int)h - 2; }

    event_mouse(g_x, g_y, g_btn); /* 给 ring3 窗口管理器一份绝对坐标 */
}

void mouse_init(void) {
    /* 先把 8042 输出缓冲里可能残留的字节清掉，免得把旧数据当 ACK */
    for (int i = 0; i < 32 && (inb(0x64) & 0x01); i++) {
        (void)inb(0x60);
    }
    irq_register(12, mouse_irq);

    mouse_wait_write();
    outb(0x64, 0xA8); /* 打开 AUX 端口 */
    outb(0x64, 0x20); /* 读配置字节 */
    mouse_wait_read();
    uint8_t cfg = inb(0x60);
    cfg |= 0x02;      /* 打开 AUX 中断 */
    cfg &= (uint8_t)~0x20; /* 保持 AUX 时钟 */
    mouse_wait_write();
    outb(0x64, 0x60);
    mouse_wait_write();
    outb(0x60, cfg);

    mouse_write(0xF6); /* 恢复默认 */
    (void)mouse_read();
    mouse_write(0xF4); /* 开数据上报 */
    (void)mouse_read();

    /* 把 ACK 之外可能残留的字节清干净，否则 fa/aa 会被当成包的第一字节 */
    for (int i = 0; i < 64; i++) {
        if (!(inb(0x64) & 0x01)) {
            break;
        }
        (void)inb(0x60);
    }
    g_cycle = 0;
}

struct pipe *mouse_to_pipe(void) {
    if (!g_pipe) {
        g_pipe = pipe_create();
        pipe_add_writer(g_pipe);
    }
    g_pipe_mode = 1;
    return g_pipe;
}

int mouse_driver_mode(void) { return g_pipe_mode; }

struct pipe *mouse_sink_pipe(void) {
    if (!g_sink) {
        g_sink = pipe_create();
        pipe_add_writer(g_sink); /* 驱动那头 */
        pipe_add_reader(g_sink); /* 内核自己是读端，否则驱动一写就被判"没人读" */
    }
    return g_sink;
}

/* 驱动算好的相对位移，内核只负责夹边界、记按钮 */
void mouse_apply(int dx, int dy, int btn) {
    g_packets++;
    g_btn = btn & 7;
    g_x += dx;
    g_y += dy;
    if (g_x < 0) { g_x = 0; }
    if (g_y < 0) { g_y = 0; }
    uint64_t w = gfx_width(), h = gfx_height();
    if (w && g_x > (int)w - 2) { g_x = (int)w - 2; }
    if (h && g_y > (int)h - 2) { g_y = (int)h - 2; }

    event_mouse(g_x, g_y, g_btn);
}

int mouse_x(void) { return g_x; }
int mouse_y(void) { return g_y; }
int mouse_buttons(void) { return g_btn; }
int mouse_packets(void) { return g_packets; }
int mouse_bad(void) { return g_bad; }
void mouse_last(uint8_t out[3]) {
    out[0] = g_last[0];
    out[1] = g_last[1];
    out[2] = g_last[2];
}

void mouse_set(int x, int y) {
    g_x = x;
    g_y = y;
}
