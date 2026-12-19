#include "k.h"
#include "io.h"

/*
 * QK 桌面（gui.c）
 *
 * 这不是给 Linux 画壳，是内核自己的一块画布：帧缓冲、字体、鼠标全是内核里的。
 * 组成：顶栏（系统名/运行时长/切换次数）、三个可拖动窗口、底栏任务条、鼠标箭头。
 * 重绘策略：整屏重画，事件驱动 + 60ms 上限节流，没有双缓冲。
 */

#define MAX_LINES 30
#define LINE_COLS 76
#define MAX_WINS  4
#define TITLE_H   24

/* 配色（0xRRGGBB，实际打包交给 fb_color 按帧缓冲掩码处理） */
#define C_DESK_TOP   0x0A1226
#define C_DESK_BOT   0x05080F
#define C_BAR        0x121C33
#define C_BAR_LINE   0x2A3F63
#define C_WIN_BODY   0x0B1220
#define C_WIN_TITLE  0x1B2B47
#define C_WIN_TITLE2 0x16233A
#define C_WIN_BORDER 0x33507A
#define C_TEXT       0xD8E2F2
#define C_DIM        0x7C8FA8
#define C_ACCENT     0x5CC8FF
#define C_OK         0x6BE39B
#define C_WARN       0xF0B45C

#define TOPBAR_H 28
#define BOTBAR_H 34

static char g_lines[MAX_LINES][LINE_COLS + 1];
static int g_line_len[MAX_LINES];
static int g_line_head;
static int g_line_used;

static char g_input[96];
static int g_input_len;

/* 窗口：内容用相对坐标画，这样拖到哪儿都成立 */
struct win {
    int x, y, w, h;
    const char *title;
    uint32_t accent;
    void (*draw)(int x, int y, int w, int h);
};

static void draw_system_body(int x, int y, int w, int h);
static void draw_console_body(int x, int y, int w, int h);
static void draw_tasks_body(int x, int y, int w, int h);
static void draw_app_body(int x, int y, int w, int h);

static struct win g_wins[MAX_WINS] = {
    { 60,  70, 430, 236, "System",  C_ACCENT, draw_system_body },
    { 520, 70, 700, 430, "Console", C_ACCENT, draw_console_body },
    { 60, 336, 430, 226, "Tasks",   C_OK,     draw_tasks_body },
    { 820, 520, 420, 220, "App (ring3 surface)", C_OK, draw_app_body },
};
static int g_order[MAX_WINS] = { 0, 1, 2, 3 }; /* 底 -> 顶 */
static int g_focus = 1;
static int g_drag = -1;
static int g_suspend; /* 整块屏幕交给 ring3 的时候，内核一帧都不画 */
static int g_wm_tid = -1; /* 正在占屏的那个 wm 任务，别靠 screen_owner 猜（它可能还没 map 完） */
static int g_drag_dx, g_drag_dy;

/* 脏矩形：只重画变过的地方，拖窗口时不必整屏刷 */
static struct { int on, x0, y0, x1, y1; } g_dirty = { 1, 0, 0, 0, 0 };
static int g_dirty_full = 1;

static void mark(int x, int y, int w, int h) {
    if (!g_dirty.on) {
        g_dirty.on = 1;
        g_dirty.x0 = x;
        g_dirty.y0 = y;
        g_dirty.x1 = x + w;
        g_dirty.y1 = y + h;
        return;
    }
    if (x < g_dirty.x0) { g_dirty.x0 = x; }
    if (y < g_dirty.y0) { g_dirty.y0 = y; }
    if (x + w > g_dirty.x1) { g_dirty.x1 = x + w; }
    if (y + h > g_dirty.y1) { g_dirty.y1 = y + h; }
}

static void mark_full(void) {
    g_dirty_full = 1;
    mark(0, 0, (int)gfx_width(), (int)gfx_height());
}

static void mark_win(int i) {
    struct win *wn = &g_wins[i];
    mark(wn->x - 4, wn->y - 4, wn->w + 10, wn->h + 10);
}

/* ---------------- 日志环 ---------------- */

static int cur_line(void) {
    return (g_line_head + g_line_used - 1) % MAX_LINES;
}

static void new_line(void) {
    if (g_line_used < MAX_LINES) {
        g_line_used++;
    } else {
        g_line_head = (g_line_head + 1) % MAX_LINES;
    }
    int i = cur_line();
    g_lines[i][0] = 0;
    g_line_len[i] = 0;
}

static void putc_line(char c) {
    if (c == '\r') {
        return;
    }
    if (c == '\n') {
        new_line();
        mark_win(1);
        return;
    }
    int i = cur_line();
    if (g_line_len[i] >= LINE_COLS) {
        new_line();
        i = cur_line();
    }
    int len = g_line_len[i];
    g_lines[i][len] = (c == '\t') ? ' ' : c;
    g_lines[i][len + 1] = 0;
    g_line_len[i] = len + 1;
    mark_win(1);
}

void gui_capture(char c) {
    putc_line(c);
}

void gui_log(const char *s) {
    while (*s) {
        putc_line(*s++);
    }
    putc_line('\n');
}

static void gui_clear_log(void) {
    for (int i = 0; i < MAX_LINES; i++) {
        g_lines[i][0] = 0;
        g_line_len[i] = 0;
    }
    g_line_head = 0;
    g_line_used = 1;
    mark_win(1);
}

/* ---------------- 画 ---------------- */

static uint32_t col(uint32_t rgb) {
    return fb_color((uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb);
}

/* 小工具：把无符号数写成十进制 */
static void utoa(uint64_t v, char *out) {
    char t[24];
    int n = 0;
    if (v == 0) {
        t[n++] = '0';
    }
    while (v) {
        t[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    int k = 0;
    while (n) {
        out[k++] = t[--n];
    }
    out[k] = 0;
}

static int append(char *buf, int n, const char *s) {
    while (*s) {
        buf[n++] = *s++;
    }
    return n;
}

static int append_num(char *buf, int n, uint64_t v) {
    char t[24];
    utoa(v, t);
    return append(buf, n, t);
}

static void draw_topbar(void) {
    uint64_t w = gfx_width();
    gfx_rect(0, 0, (int)w, TOPBAR_H, col(C_BAR));
    gfx_hline(0, TOPBAR_H - 1, (int)w, col(C_BAR_LINE));

    gfx_text(10, 6, "Quiddre VEK OS 0.2 (Vertex)", col(C_TEXT));

    char buf[96];
    int n = append(buf, 0, "QK 0.2 Basis   up ");
    n = append_num(buf, n, timer_ticks() / 1000);
    n = append(buf, n, "s   sw ");
    n = append_num(buf, n, sched_switches());
    buf[n] = 0;
    gfx_text((int)w - gfx_text_width(buf) - 10, 6, buf, col(C_DIM));
}

static void draw_desktop(void) {
    uint64_t w = gfx_width(), h = gfx_height();
    gfx_vgradient(0, TOPBAR_H, (int)w, (int)(h - TOPBAR_H - BOTBAR_H),
                  col(C_DESK_TOP), col(C_DESK_BOT));

    /* 水印放在左下角空地，别被窗口压住 */
    gfx_text_scale(60, (int)h - 214, "QUIDDRE", col(0x1D2F52), 3);
    gfx_text_scale(60, (int)h - 152, "VEK OS", col(0x243A61), 2);
    gfx_text(62, (int)h - 110, "Quiddre Kernel 0.2 (Basis)  x86_64", col(0x1B2B47));
}

static void draw_window_frame(int x, int y, int w, int h, const char *title,
                              uint32_t accent, int focused) {
    gfx_rect(x + 4, y + 4, w, h, col(0x04070D));
    gfx_rect(x, y, w, h, col(C_WIN_BODY));
    gfx_rect(x, y, w, TITLE_H, col(focused ? C_WIN_TITLE : C_WIN_TITLE2));
    gfx_rect(x, y, 4, TITLE_H, col(focused ? accent : 0x2E4A70));
    gfx_text(x + 10, y + 4, title, col(focused ? C_TEXT : C_DIM));
    gfx_text(x + w - 16, y + 4, "x", col(C_DIM));
    gfx_frame(x, y, w, h, col(focused ? C_WIN_BORDER : 0x22334F));
    gfx_hline(x + 1, y + TITLE_H, w - 2, col(0x22304A));
}

static void draw_system_body(int x, int y, int w, int h) {
    const int lh = 18;
    int cx = x + 14;
    int cy = y + 10;
    char buf[96];
    int n;

    gfx_text(cx, cy, "kernel    Quiddre Kernel 0.2 (Basis)", col(C_TEXT)); cy += lh;
    gfx_text(cx, cy, "arch      x86_64 long mode, ring0 + ring3", col(C_TEXT)); cy += lh;

    n = append(buf, 0, "cr3       0x");
    uint64_t cr3 = read_cr3();
    for (int sh = 60; sh >= 0; sh -= 4) {
        buf[n++] = "0123456789abcdef"[(cr3 >> sh) & 0xF];
    }
    buf[n] = 0;
    gfx_text(cx, cy, buf, col(C_TEXT)); cy += lh;

    n = append(buf, 0, "mem       ");
    n = append_num(buf, n, pmm_free_pages() * 4096 / 1024 / 1024);
    n = append(buf, n, " / ");
    n = append_num(buf, n, pmm_total_pages() * 4096 / 1024 / 1024);
    n = append(buf, n, " MiB");
    buf[n] = 0;
    gfx_text(cx, cy, buf, col(C_TEXT)); cy += lh;

    n = append(buf, 0, "tasks     ");
    n = append_num(buf, n, (uint64_t)sched_count());
    buf[n] = 0;
    gfx_text(cx, cy, buf, col(C_OK)); cy += lh;

    n = append(buf, 0, "mice      ");
    n = append_num(buf, n, (uint64_t)mouse_x());
    n = append(buf, n, ", ");
    n = append_num(buf, n, (uint64_t)mouse_y());
    n = append(buf, n, "  pkt ");
    n = append_num(buf, n, (uint64_t)mouse_packets());
    buf[n] = 0;
    gfx_text(cx, cy, buf, col(C_TEXT)); cy += lh + 8;

    gfx_hline(x + 10, cy, w - 20, col(0x22304A));
    cy += 8;
    gfx_text(cx, cy, "1280x800x32, every pixel from the kernel", col(C_DIM));
}

static void draw_tasks_body(int x, int y, int w, int h) {
    const int lh = 18;
    int cx = x + 14;
    int cy = y + 10;

    gfx_text(cx, cy, "id  name        state", col(C_DIM));
    cy += lh;
    for (int i = 0; i < 8 && cy < y + h - 40; i++) {
        char line[52];
        int n = 0;
        line[n++] = (char)('0' + i / 10);
        line[n++] = (char)('0' + i % 10);
        line[n++] = ' ';
        line[n++] = ' ';
        const char *nm = sched_name(i);
        for (int k = 0; k < 11 && nm[k]; k++) { line[n++] = nm[k]; }
        while (n < 15) { line[n++] = ' '; }
        const char *st = sched_state_name(sched_state(i));
        for (int k = 0; st[k]; k++) { line[n++] = st[k]; }
        uint32_t c = col(C_DIM);
        if (sched_state(i) == 1) {
            c = col(C_OK);
        } else if (sched_state(i) == 2) {
            c = col(C_WARN);
        }
        if (i == sched_current()) {
            line[n++] = ' ';
            line[n++] = '<';
            c = col(C_ACCENT);
        }
        line[n] = 0;
        gfx_text(cx, cy, line, c);
        cy += lh;
    }
    gfx_text(cx, y + h - 26, "round-robin, slice 12 ticks", col(C_DIM));
}

static void draw_console_body(int x, int y, int w, int h) {
    const int lh = 16;
    int cx = x + 12;
    int cy = y + 8;

    int rows = (h - 46) / lh;
    int shown = g_line_used;
    if (shown > rows) {
        shown = rows;
    }
    for (int i = 0; i < shown; i++) {
        int idx = (g_line_head + g_line_used - shown + i) % MAX_LINES;
        const char *s = g_lines[idx];
        uint32_t c = col(C_TEXT);
        if (s[0] == '[') { c = col(C_ACCENT); }
        gfx_text_n(cx, cy, s, LINE_COLS, c);
        cy += lh;
    }

    int py = y + h - 24;
    gfx_hline(x + 8, py - 8, w - 16, col(0x22304A));
    gfx_text(cx, py, "qk>", col(C_ACCENT));
    int ix = cx + gfx_text_width("qk> ");
    for (int i = 0; i < g_input_len; i++) {
        gfx_char(ix, py, g_input[i], col(C_TEXT));
        ix += 8;
    }
    if ((timer_ticks() / 500) & 1) {
        gfx_rect(ix, py, 8, 14, col(C_ACCENT));
    }
}

/* 一块 ring3 画布贴到窗口里：像素是用户程序自己写的，内核只搬 */
static void draw_app_body(int x, int y, int w, int h) {
    gfx_rect(x, y, w, h, col(0x0C1220));
    int tid = surface_first();
    if (tid < 0) {
        gfx_text(x + 12, y + 12, "no ring3 surface yet", col(C_DIM));
        gfx_text(x + 12, y + 30, "run paint.qe", col(C_DIM));
        return;
    }
    int sw = 0, sh = 0;
    surface_size(tid, &sw, &sh);
    int dw = sw < w - 16 ? sw : w - 16;
    int dh = sh < h - 16 ? sh : h - 16;
    for (int row = 0; row < dh; row++) {
        int ww = 0;
        uint32_t *p = surface_row(tid, row, &ww);
        if (!p) {
            break;
        }
        for (int cx = 0; cx < dw; cx++) {
            gfx_pixel(x + 8 + cx, y + 8 + row, p[cx]);
        }
    }
    char b[40];
    int n = append(b, 0, "surface ");
    n = append_num(b, n, (uint64_t)sw);
    n = append(b, n, "x");
    n = append_num(b, n, (uint64_t)sh);
    n = append(b, n, " of task ");
    n = append_num(b, n, (uint64_t)tid);
    b[n] = 0;
    gfx_text(x + 8, y + h - 16, b, col(C_DIM));
}

/* 把屏幕和输入交给 wm.qe：返回 1 成功，0 失败（失败时画面留在内核） */
int wm_start(void) {
    if (screen_owner() >= 0) {
        gui_log("wm: screen already owned by a ring3 process");
        return 0;
    }
    gui_suspend(1);
    int t = elf_run("wm.qe");
    if (t < 0) {
        gui_suspend(0);
        return 0;
    }
    int fd = kfile_give_pipe_at(event_pipe(), 0, t, 5);
    g_wm_tid = t;
    event_arm(1);
    char b[64];
    int n = append(b, 0, "wm: task ");
    n = append_num(b, n, (uint64_t)t);
    n = append(b, n, " owns the screen, events on fd ");
    n = append_num(b, n, (uint64_t)fd);
    b[n] = 0;
    gui_log(b);
    return 1;
}

int gui_suspended(void) { return g_suspend; }

void gui_suspend(int on) {
    g_suspend = on ? 1 : 0;
    if (!g_suspend) {
        mark_full();
    }
}

static void draw_botbar(void) {
    uint64_t w = gfx_width(), h = gfx_height();
    int y = (int)h - BOTBAR_H;
    gfx_rect(0, y, (int)w, BOTBAR_H, col(C_BAR));
    gfx_hline(0, y, (int)w, col(C_BAR_LINE));

    gfx_rect(8, y + 5, 24, 24, col(C_ACCENT));
    gfx_text(12, y + 9, "QK", col(0x08101C));

    int x = 44;
    for (int i = 0; i < 8; i++) {
        int st = sched_state(i);
        if (st == 0) {
            continue;
        }
        const char *nm = sched_name(i);
        int tw = gfx_text_width(nm) + 18;
        uint32_t bg = (st == 3) ? col(0x11182A)
                               : (i == sched_current() ? col(0x24395C) : col(0x18243C));
        uint32_t fg = (st == 3) ? col(0x4A5A72) : col(C_TEXT);
        gfx_rect(x, y + 6, tw, 22, bg);
        gfx_frame(x, y + 6, tw, 22, col(0x2C4066));
        gfx_text(x + 9, y + 9, nm, fg);
        x += tw + 6;
        if (x > (int)w - 260) {
            break;
        }
    }

    gfx_text((int)w - gfx_text_width("(c) 2026 Quiddre (LZM)") - 10, y + 9,
             "(c) 2026 Quiddre (LZM)", col(C_DIM));
}

static void paint(void) {
    if (g_suspend) {
        return;
    }
    if (!g_dirty.on) {
        return;
    }
    int x0 = g_dirty.x0, y0 = g_dirty.y0, x1 = g_dirty.x1, y1 = g_dirty.y1;
    g_dirty.on = 0;
    g_dirty_full = 0;
    gfx_clip_set(x0, y0, x1 - x0, y1 - y0);

    draw_desktop();
    for (int k = 0; k < MAX_WINS; k++) {
        int i = g_order[k];
        struct win *wn = &g_wins[i];
        draw_window_frame(wn->x, wn->y, wn->w, wn->h, wn->title, wn->accent, i == g_focus);
        wn->draw(wn->x, wn->y + TITLE_H, wn->w, wn->h - TITLE_H);
    }
    draw_topbar();
    draw_botbar();
    gfx_cursor(mouse_x(), mouse_y());

    gfx_clip_reset();
}

/* ---------------- 窗口交互 ---------------- */

static void focus_window(int i) {
    if (g_order[MAX_WINS - 1] == i) {
        g_focus = i;
        return;
    }
    mark_win(g_focus);
    mark_win(i);
    g_focus = i;
    int k = 0;
    while (k < MAX_WINS && g_order[k] != i) {
        k++;
    }
    for (; k < MAX_WINS - 1; k++) {
        g_order[k] = g_order[k + 1];
    }
    g_order[MAX_WINS - 1] = i;
}

/* 驱动在 ring3 把包解成增量，这里只管照单挪光标：内核里没有 PS/2 协议了 */
static void mouse_sink_drain(void) {
    if (!mouse_driver_mode()) {
        return;
    }
    int16_t rec[3];
    for (int i = 0; i < 64; i++) {
        int n = pipe_read(mouse_sink_pipe(), rec, sizeof(rec));
        if (n != (int)sizeof(rec)) {
            break;
        }
        mouse_apply(rec[0], rec[1], rec[2]);
    }
}

static void mouse_poll(void) {
    static int last_btn;
    static int last_x = -1, last_y = -1;
    static int last_pkt = -1;

    int x = mouse_x(), y = mouse_y(), btn = mouse_buttons(), pkt = mouse_packets();

    if (x != last_x || y != last_y) {
        if (last_x >= 0) {
            mark(last_x - 1, last_y - 1, 14, 20);
        }
        mark(x - 1, y - 1, 14, 20);
        last_x = x;
        last_y = y;
    }
    if (pkt != last_pkt) {
        last_pkt = pkt;
        if (g_drag >= 0) {
            struct win *wn = &g_wins[g_drag];
            mark_win(g_drag);
            wn->x = x - g_drag_dx;
            wn->y = y - g_drag_dy;
            if (wn->x < 4) { wn->x = 4; }
            if (wn->y < TOPBAR_H + 2) { wn->y = TOPBAR_H + 2; }
            if (wn->x + wn->w > (int)gfx_width() - 4) {
                wn->x = (int)gfx_width() - wn->w - 4;
            }
            if (wn->y + wn->h > (int)gfx_height() - BOTBAR_H - 2) {
                wn->y = (int)gfx_height() - BOTBAR_H - wn->h - 2;
            }
            mark_win(g_drag);
        }
    }

    int pressed = (btn & 1) && !(last_btn & 1);
    int released = !(btn & 1) && (last_btn & 1);
    last_btn = btn;

    if (pressed) {
        for (int k = MAX_WINS - 1; k >= 0; k--) {
            int i = g_order[k];
            struct win *wn = &g_wins[i];
            if (x >= wn->x && x < wn->x + wn->w && y >= wn->y && y < wn->y + wn->h) {
                focus_window(i);
                if (y < wn->y + TITLE_H) {
                    g_drag = i;
                    g_drag_dx = x - wn->x;
                    g_drag_dy = y - wn->y;
                }
                break;
            }
        }
    }
    if (released) {
        g_drag = -1;
    }
}

/* ---------------- 控制台命令 ---------------- */

/* 按词比较：line 在空格处就结束，这样 "cat FILE" 也能进 cat 分支 */
static int word_eq(const char *line, const char *w) {
    while (*w && *line == *w) {
        line++;
        w++;
    }
    return *w == 0 && (*line == 0 || *line == ' ');
}

static void cmd_tasks(void) {
    gui_log("id  name        state");
    for (int i = 0; i < 8; i++) {
        if (sched_state(i) == 0) {
            continue;
        }
        char buf[48];
        int n = 0;
        buf[n++] = (char)('0' + i);
        buf[n++] = ' ';
        buf[n++] = ' ';
        const char *nm = sched_name(i);
        for (int k = 0; k < 11 && nm[k]; k++) { buf[n++] = nm[k]; }
        while (n < 15) { buf[n++] = ' '; }
        const char *st = sched_state_name(sched_state(i));
        for (int k = 0; st[k]; k++) { buf[n++] = st[k]; }
        buf[n] = 0;
        gui_log(buf);
    }
}

/* 命令后面第一个空格起的参数，没有就返回 0 */
static char *arg_of(char *line) {
    while (*line && *line != ' ') {
        line++;
    }
    while (*line == ' ') {
        line++;
    }
    return *line ? line : 0;
}

static void cmd_disk(void) {
    char b[80];
    if (fs_ready() && fs_model()[0]) {
        int n = append(b, 0, "disk : ");
        n = append(b, n, fs_model());
        b[n] = 0;
        gui_log(b);
        n = append(b, 0, "       ");
        n = append_num(b, n, (uint64_t)fs_sectors());
        n = append(b, n, " sectors, ");
        n = append_num(b, n, (uint64_t)fs_sectors() * 512 / 1024 / 1024);
        n = append(b, n, " MiB, served by fsd.qe");
        b[n] = 0;
        gui_log(b);
    } else {
        gui_log("disk : no ata master, fsd has nothing to serve");
    }
    if (qfs_mounted()) {
        int n = append(b, 0, "qfs  : ");
        n = append(b, n, "ring3 file service");
        n = append(b, n, ", ");
        n = append_num(b, n, (uint64_t)qfs_files());
        n = append(b, n, " files, ");
        n = append_num(b, n, (uint64_t)qfs_total_sectors() * 512 / 1024);
        n = append(b, n, " KiB");
        b[n] = 0;
        gui_log(b);
    } else {
        gui_log("qfs  : not mounted");
    }
}

static void cmd_ls(void) {
    if (!qfs_mounted()) {
        gui_log("ls: no filesystem mounted (no disk, no module)");
        return;
    }
    gui_log("qfs via fsd.qe (ring3), /");
    char b[72];
    for (int i = 0; i < 128; i++) {
        struct qfs_entry *e = qfs_at(i);
        if (!e) {
            continue;
        }
        int n = 0;
        for (int k = 0; k < 30 && e->name[k]; k++) {
            b[n++] = e->name[k];
        }
        while (n < 32) {
            b[n++] = ' ';
        }
        n = append_num(b, n, (uint64_t)e->size);
        n = append(b, n, " B");
        b[n] = 0;
        gui_log(b);
    }
}

static void cmd_cat(const char *name) {
    struct qfs_entry *e = qfs_find(name);
    if (!e) {
        gui_log("cat: no such file");
        return;
    }
    static uint8_t buf[4096];
    int n = qfs_read_range(e, 0, buf, sizeof(buf));
    if (n < 0) {
        gui_log("cat: read error");
        return;
    }
    for (int i = 0; i < n; i++) {
        gui_capture((char)buf[i]);
    }
    if (n == 0 || buf[n - 1] != '\n') {
        gui_capture('\n');
    }
    mark_win(1);
}

static void console_exec(void) {
    g_input[g_input_len] = 0;
    gui_log("qk> ");
    gui_log(g_input);

    if (g_input_len == 0) {
        return;
    }
    char *arg = arg_of(g_input);
    if (word_eq(g_input, "help")) {
        gui_log("help  info  tasks  disk  ls  cat  run  write  mkfs  clear  spin  user  halt");
        gui_log("  info   kernel summary");
        gui_log("  tasks  task list with states");
        gui_log("  disk   ata drive + qfs filesystem state");
        gui_log("  ls     list files in qfs root");
        gui_log("  cat F  dump a file (up to 4 KiB)");
        gui_log("  run F  load an ELF64 from qfs, run it as ring3 task");
        gui_log("  write F TEXT  create/overwrite a file with TEXT");
        gui_log("  mkfs   wipe the ata disk and format a fresh qfs1");
        gui_log("  svc F  run F with the raw keyboard scancode pipe as fd 3");
        gui_log("  ms F   run F with mouse irq bytes on fd 3, cursor sink on fd 4");
        gui_log("  spin   spawn a cpu-burning kernel thread");
        gui_log("  user   spawn the built-in ring3 program");
    } else if (word_eq(g_input, "info")) {
        gui_log("kernel  Quiddre Kernel 0.2 (Basis)");
        gui_log("arch    x86_64 long mode, own page tables, own tss");
        gui_log("mode    ring0 kernel threads + ring3 user tasks");
        gui_log("fs      qfs1, 512 B sectors, 128 file table");
        gui_log("screen  1280x800x32, kernel-drawn, ps/2 mouse on irq12");
    } else if (word_eq(g_input, "disk")) {
        cmd_disk();
    } else if (word_eq(g_input, "ls")) {
        cmd_ls();
    } else if (word_eq(g_input, "cat")) {
        if (!arg) {
            gui_log("usage: cat FILE");
        } else {
            cmd_cat(arg);
        }
    } else if (word_eq(g_input, "wm")) {
        if (!wm_start()) {
            gui_log("wm: cannot start, kernel keeps the screen");
        }
    } else if (word_eq(g_input, "run")) {
        if (!arg) {
            gui_log("usage: run FILE");
        } else if (!qfs_mounted()) {
            gui_log("run: no filesystem mounted");
        } else {
            char b[56];
            int n = append(b, 0, "run ");
            n = append(b, n, arg);
            b[n] = 0;
            gui_log(b);
            int t = elf_run(arg);
            if (t < 0) {
                gui_log("run: failed, diagnostics on serial");
            } else {
                char c[48];
                int m = append(c, 0, "task ");
                m = append_num(c, m, (uint64_t)t);
                m = append(c, m, " queued, ring3");
                c[m] = 0;
                gui_log(c);
            }
        }
    } else if (word_eq(g_input, "write")) {
        if (!arg) {
            gui_log("usage: write FILE TEXT");
        } else if (qfs_backend() != QFS_ATA) {
            gui_log("write: qfs is on the read-only iso module");
        } else {
            char name[40];
            char text[200];
            char *sp = arg;
            int n = 0;
            for (; *sp && *sp != ' ' && n < 39; sp++) {
                name[n++] = *sp;
            }
            name[n] = 0;
            while (*sp == ' ') {
                sp++;
            }
            int t = 0;
            for (; *sp && t < 199; sp++) {
                text[t++] = *sp;
            }
            if (t == 0) {
                text[t++] = ' ';
            }
            int rc = qfs_write_file(name, text, (uint32_t)t, 0);
            char b[64];
            int m = append(b, 0, "write ");
            m = append(b, m, name);
            m = append(b, m, " -> ");
            m = append_num(b, m, (uint64_t)t);
            m = append(b, m, " B, rc ");
            m = append_num(b, m, (uint64_t)(int64_t)rc);
            b[m] = 0;
            gui_log(b);
        }
    } else if (word_eq(g_input, "ms")) {
        if (!arg) {
            gui_log("usage: ms FILE   (start a user-space mouse driver)");
        } else {
            int t = elf_run(arg);
            if (t < 0) {
                gui_log("ms: load failed, diagnostics on serial");
            } else {
                int f3 = kfile_give_pipe(mouse_to_pipe(), 0, t);
                int f4 = kfile_give_pipe_at(mouse_sink_pipe(), 1, t, 4);
                char b[76];
                int m = append(b, 0, "ms task ");
                m = append_num(b, m, (uint64_t)t);
                m = append(b, m, ": irq bytes on fd ");
                m = append_num(b, m, (uint64_t)f3);
                m = append(b, m, ", cursor sink on fd ");
                m = append_num(b, m, (uint64_t)f4);
                b[m] = 0;
                gui_log(b);
            }
        }
    } else if (word_eq(g_input, "svc")) {
        if (!arg) {
            gui_log("usage: svc FILE   (start a user-space driver with the keyboard)");
        } else {
            int t = elf_run(arg);
            if (t < 0) {
                gui_log("svc: load failed, diagnostics on serial");
            } else {
                int fd = kfile_give_pipe(keyboard_to_pipe(), 0, t);
                char b[64];
                int m = append(b, 0, "svc task ");
                m = append_num(b, m, (uint64_t)t);
                m = append(b, m, " owns kbd as fd ");
                m = append_num(b, m, (uint64_t)fd);
                b[m] = 0;
                gui_log(b);
            }
        }
    } else if (word_eq(g_input, "mkfs")) {
        if (qfs_backend() != QFS_ATA) {
            gui_log("mkfs: no ata disk to format");
        } else {
            int rc = qfs_mkfs();
            char b[64];
            int m = append(b, 0, "mkfs qfs1 on ata -> rc ");
            m = append_num(b, m, (uint64_t)(int64_t)rc);
            b[m] = 0;
            gui_log(b);
            gui_log("disk is empty now, reboot to get a clean table");
        }
    } else if (word_eq(g_input, "pkts")) {
        uint8_t p3[3];
        mouse_last(p3);
        char b[64];
        int n = append(b, 0, "last ");
        for (int i = 0; i < 3; i++) {
            b[n++] = "0123456789abcdef"[p3[i] >> 4];
            b[n++] = "0123456789abcdef"[p3[i] & 0xF];
            b[n++] = ' ';
        }
        n = append(b, n, " bad ");
        n = append_num(b, n, (uint64_t)mouse_bad());
        n = append(b, n, " pkt ");
        n = append_num(b, n, (uint64_t)mouse_packets());
        b[n] = 0;
        gui_log("qk> pkts");
        gui_log(b);
    } else if (word_eq(g_input, "tasks")) {
        cmd_tasks();
    } else if (word_eq(g_input, "clear")) {
        gui_clear_log();
    } else if (word_eq(g_input, "halt")) {
        gui_log("halt requested");
        cpu_cli();
        for (;;) {
            cpu_halt();
        }
    } else if (word_eq(g_input, "spin")) {
        gui_log("spawning kernel thread 'spin' (burns cpu, shows preemption)");
        sched_spawn("spin", gui_spin_entry);
    } else if (word_eq(g_input, "user")) {
        gui_log("spawning ring3 task, it will write through int 0x80");
        proc_spawn_user("ring3", 0);
    } else {
        gui_log("unknown command, try help");
    }
}

/* ---------------- 任务 ---------------- */

static volatile uint64_t g_spin_rounds;

/* 故意不主动让出：它要证明的是定时器抢占，而不是协作式让步 */
void gui_spin_entry(void) {
    while (1) {
        g_spin_rounds++;
    }
}

void gui_task(void) {
    /* 等文件服务起来（fsd.qe 是 sched 起后才拉起来的） */
    for (int i = 0; i < 400 && !fs_ready(); i++) {
        sched_sleep(10);
    }
    if (fs_ready() && qfs_find("wm.boot")) {
        gui_log("[boot] wm.boot found: handing desktop, screen and input to wm.qe");
        if (!wm_start()) {
            gui_log("[boot] wm.qe did not start, staying in kernel desktop");
        }
    }

    uint64_t last_tick = timer_ticks();
    while (1) {
        if (g_suspend) {
            int st = sched_state(g_wm_tid);
            if (g_wm_tid < 0 || st == 0 || st == 4) {
                screen_release(g_wm_tid);
                g_wm_tid = -1;
                event_arm(0);
                gui_suspend(0);
                gui_log("wm: ring3 window manager gone, kernel painting back");
            } else {
                int kc;
                while (keyboard_owner() == 0 && (kc = keyboard_getchar()) >= 0) {
                    /* 键盘归 wm.qe，内核这条字符队列只负责倒掉，别留给 shell */
                }
                sched_sleep(10);
                continue;
            }
        }
        int c;
        while (keyboard_owner() == 0 && (c = keyboard_getchar()) >= 0) {
            if (c == '\n') {
                console_exec();
                g_input_len = 0;
                g_input[0] = 0;
            } else if (c == '\b') {
                if (g_input_len > 0) {
                    g_input_len--;
                    g_input[g_input_len] = 0;
                }
            } else if (c >= 32 && c < 127 && g_input_len < (int)sizeof(g_input) - 1) {
                g_input[g_input_len++] = (char)c;
                g_input[g_input_len] = 0;
            } else {
                continue;
            }
            mark_win(1);
        }

        mouse_sink_drain();
        mouse_poll();
        if (surface_first() >= 0) {
            mark_win(3); /* 画布每帧都可能变，整窗重贴 */
        }

        /* 顶栏的 up / sw 每秒变一次，任务表状态也一直在跳，一秒补刷一次相关区域 */
        uint64_t now = timer_ticks();
        if (now - last_tick >= 1000) {
            last_tick = now;
            mark(0, 0, (int)gfx_width(), TOPBAR_H);
            mark(0, (int)gfx_height() - BOTBAR_H, (int)gfx_width(), BOTBAR_H);
            mark_win(0);
            mark_win(2);
        }

        paint();
        sched_sleep(6);
    }
}

void gui_init(void) {
    gfx_init();
    gui_clear_log();
    gui_log("[boot] graphics online, kernel-drawn desktop");
    gui_log("[boot] four windows: ring3 programs can paint into their own surface");
    gui_log("[boot] type wm to hand the whole screen to wm.qe");
    gui_log("qk> type help, drag a window by its title bar");
    fb_text_on(0);
    mark_full();
}
