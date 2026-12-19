#include "k.h"

/*
 * QK 0.2 第十三批：输入事件流
 *
 * 内核只管把"发生了什么"写成 16 字节一条的记录塞进管道：
 *   { int type; int a; int b; int c; }
 *   type 1 = 键盘，a = ASCII 字符
 *   type 2 = 鼠标，a = x，b = y，c = 按键位
 * 谁拿着读端谁就是窗口管理器，光标画在哪、窗口怎么拖，内核一概不管。
 */

#define EV_TYPE_KEY   1
#define EV_TYPE_MOUSE 2

static struct pipe *g_ev;
static int g_armed;

struct pipe *event_pipe(void) {
    if (!g_ev) {
        g_ev = pipe_create();
        pipe_add_writer(g_ev); /* 内核自己是写端，读端永远不该看到 EOF */
    }
    return g_ev;
}

void event_arm(int on) {
    g_armed = on ? 1 : 0;
    if (g_armed) {
        (void)event_pipe();
    }
}

int event_armed(void) { return g_armed; }

static void ev_put(int type, int a, int b, int c) {
    if (!g_armed || !g_ev) {
        return;
    }
    int rec[4];
    rec[0] = type;
    rec[1] = a;
    rec[2] = b;
    rec[3] = c;
    pipe_write(g_ev, rec, (uint32_t)sizeof(rec));
}

void event_key(int ch) { ev_put(EV_TYPE_KEY, ch, 0, 0); }

void event_mouse(int x, int y, int btn) { ev_put(EV_TYPE_MOUSE, x, y, btn); }
