/* QK 0.2 第十三批：ring3 窗口管理器（带输入）
 *
 * 屏幕：sys_screen_map 拿到 0x8000000 的整块帧缓冲，内核一帧不画。
 * 输入：内核把键盘字符和鼠标绝对坐标写成 16 字节记录（type, a, b, c）灌进 fd 5。
 * 这里自己画光标、自己判焦点、自己拖窗口、自己跑命令行。
 */
#include "libc.h"

struct screen_info {
    int w, h, pitch_px, off_px, pages;
};

#define SCR_VA 0x8000000

static int W, H, PT, OF;
static unsigned *base;

static void fill(int x, int y, int w, int h, unsigned c) {
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= H) {
            continue;
        }
        unsigned *row = (unsigned *)&base[yy * PT];
        for (int i = 0; i < w; i++) {
            int xx = x + i;
            if (xx >= 0 && xx < W) {
                row[xx] = c;
            }
        }
    }
}

static const unsigned char *glyph(char c) {
    static const unsigned char tbl[][5] = {
        {0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},
        {0x3E,0x41,0x41,0x41,0x22},{0x7F,0x41,0x41,0x22,0x1C},
        {0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},
        {0x3E,0x41,0x49,0x49,0x7A},{0x7F,0x08,0x08,0x08,0x7F},
        {0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},
        {0x7F,0x08,0x14,0x22,0x41},{0x7F,0x40,0x40,0x40,0x40},
        {0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},
        {0x3E,0x41,0x41,0x41,0x3E},{0x7F,0x09,0x09,0x09,0x06},
        {0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},
        {0x46,0x49,0x49,0x49,0x31},{0x01,0x01,0x7F,0x01,0x01},
        {0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},
        {0x3F,0x40,0x38,0x40,0x3F},{0x63,0x14,0x08,0x14,0x63},
        {0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},
        {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},
        {0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},
        {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},
        {0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
        {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},
        {0x00,0x60,0x60,0x00,0x00},{0x08,0x08,0x08,0x08,0x08},
        {0x00,0x36,0x36,0x00,0x00},{0x00,0x00,0x00,0x00,0x00},
        {0x00,0x41,0x22,0x14,0x08},{0x00,0x08,0x14,0x22,0x41},
    };
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 32);
    }
    if (c >= 'A' && c <= 'Z') {
        return tbl[c - 'A'];
    }
    if (c >= '0' && c <= '9') {
        return tbl[26 + (c - '0')];
    }
    if (c == '.') {
        return tbl[36];
    }
    if (c == '-') {
        return tbl[37];
    }
    if (c == ':') {
        return tbl[38];
    }
    if (c == '>') {
        return tbl[40];
    }
    if (c == '<') {
        return tbl[41];
    }
    return tbl[39];
}

static void text(int x, int y, const char *s, int sc, unsigned c) {
    for (; *s; s++) {
        const unsigned char *g = glyph(*s);
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (1u << row)) {
                    fill(x + col * sc, y + row * sc, sc, sc, c);
                }
            }
        }
        x += 6 * sc;
    }
}

static void frame(int x, int y, int w, int h, unsigned c, int th) {
    fill(x, y, w, th, c);
    fill(x, y + h - th, w, th, c);
    fill(x, y, th, h, c);
    fill(x + w - th, y, th, h, c);
}

static int slen(const char *s) {
    int n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

/* ---------------- 窗口 ---------------- */

struct win {
    int x, y, w, h;
    const char *title;
    unsigned accent;
};

static struct win wins[2];
static int order[2] = { 1, 0 }; /* 后面的是顶层，终端默认在前 */

static struct win *top(void) { return &wins[order[1]]; }

static void raise_win(int i) {
    if (order[1] == i) {
        return;
    }
    order[0] = order[1];
    order[1] = i;
}

static int hit_title(struct win *w, int x, int y) {
    return x >= w->x && x < w->x + w->w && y >= w->y && y < w->y + 34;
}

static int hit_body(struct win *w, int x, int y) {
    return x >= w->x && x < w->x + w->w && y >= w->y && y < w->y + w->h;
}

/* ---------------- 命令行 ---------------- */

static char line[80];
static int llen;
static char out[10][64];
static int out_n;
static char lbuf[2048];
static char fbuf[4096];

static void push_out(const char *s) {
    if (out_n == 10) {
        for (int i = 1; i < 10; i++) {
            for (int k = 0; k < 64; k++) {
                out[i - 1][k] = out[i][k];
            }
        }
        out_n = 9;
    }
    int i = 0;
    for (; s[i] && i < 63; i++) {
        out[out_n][i] = s[i];
    }
    out[out_n][i] = 0;
    out_n++;
}

static void clear_out(void) { out_n = 0; }

static int same(const char *a, const char *b) {
    int i = 0;
    for (; a[i] && b[i]; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return a[i] == b[i];
}

static int g_quit;

static void run_line(void) {
    if (llen == 0) {
        return;
    }
    line[llen] = 0;
    char echo[80];
    int i = 0;
    echo[i++] = '>';
    echo[i++] = ' ';
    for (int k = 0; k < llen && i < 78; k++) {
        echo[i++] = line[k];
    }
    echo[i] = 0;
    push_out(echo);

    if (same(line, "help")) {
        push_out("HELP LS CAT VER CLEAR QUIT");
        push_out("DRAG A TITLE BAR TO MOVE");
    } else if (same(line, "ver")) {
        push_out("QUIDDRE VEK OS 0.2 VERTEX");
        push_out("QK 0.2 BASIS, WM.QE RING3");
    } else if (same(line, "ls")) {
        clear_out();
        long n = sys_fs_list(lbuf, (int)sizeof(lbuf));
        if (n <= 0) {
            push_out("LS: NO FILESYSTEM");
        } else {
            int i = 0;
            int lines = 0;
            while (i < (int)n && lines < 10) {
                char one[64];
                int j = 0;
                while (i < (int)n && lbuf[i] != '\n' && j < 60) {
                    one[j++] = lbuf[i++];
                }
                while (i < (int)n && lbuf[i] != '\n') {
                    i++;
                }
                i++;
                one[j] = 0;
                push_out(one);
                lines++;
            }
        }
    } else if (line[0] == 'c' && line[1] == 'a' && line[2] == 't' && line[3] == ' ') {
        const char *nm = line + 4;
        clear_out();
        long n = sys_fs_read(nm, fbuf, (int)sizeof(fbuf));
        if (n <= 0) {
            push_out("CAT: NOT FOUND");
        } else {
            int i = 0;
            int lines = 0;
            char one[64];
            int j = 0;
            int started = 0;
            while (i < (int)n && lines < 9) {
                char ch = fbuf[i++];
                if (ch == '\n') {
                    one[j] = 0;
                    push_out(j ? one : " ");
                    lines++;
                    j = 0;
                    started = 0;
                    continue;
                }
                one[j++] = ch;
                started = 1;
                if (j >= 44) { /* 窗口放不下就折行，别把字切掉 */
                    one[j] = 0;
                    push_out(one);
                    lines++;
                    j = 0;
                }
            }
            if (j > 0 && lines < 9) {
                one[j] = 0;
                push_out(one);
            }
            (void)started;
        }
    } else if (same(line, "clear")) {
        clear_out();
    } else if (same(line, "quit") || same(line, "exit")) {
        g_quit = 1;
    } else {
        char bad[80];
        int j = 0;
        const char *p = "UNKNOWN COMMAND: ";
        while (*p) {
            bad[j++] = *p++;
        }
        for (int k = 0; k < llen && j < 78; k++) {
            bad[j++] = line[k];
        }
        bad[j] = 0;
        push_out(bad);
    }
    llen = 0;
    line[0] = 0;
}

/* ---------------- 光标 ---------------- */

static int cx = 640, cy = 400, cbtn, prev_btn;
static int drag = -1, drag_dx, drag_dy;

static void draw_cursor(void) {
    /* 实心三角箭头：(0,0) (0,13) (9,9)，外加深色描边 */
    for (int y = 0; y < 14; y++) {
        int half = (y < 9) ? (y * 9 / 9) : (13 - y) * 9 / 4;
        for (int x = 0; x <= half; x++) {
            fill(cx + x, cy + y, 1, 1, (x == 0 || x == half || y == 0 || y == 13) ? 0x0A1020 : 0xF2F6FF);
        }
    }
}

int main(void) {
    struct screen_info si;
    long rc = sys_screen_map(&si);
    if (rc < 0) {
        puts("[wm] no screen");
        return 1;
    }
    W = si.w;
    H = si.h;
    PT = si.pitch_px;
    OF = si.off_px;
    base = (unsigned *)(SCR_VA + (unsigned long)OF * 4);
    printf("[wm] screen %dx%d pitch %d, events on fd 5\n", W, H, PT);

    wins[0].x = 70;  wins[0].y = 80;  wins[0].w = 700; wins[0].h = 400;
    wins[0].title = "TERMINAL - USER SPACE"; wins[0].accent = 0x4FA8FF;
    wins[1].x = 820; wins[1].y = 80;  wins[1].w = 410; wins[1].h = 300;
    wins[1].title = "INPUT"; wins[1].accent = 0x58D68D;

    cx = W / 2;
    cy = H / 2;
    sys_set_nonblock(5, 1);

    push_out("STANDALONE WM.QE, RING3");
    push_out("TYPE HELP AND PRESS ENTER");
    push_out("CLICK A TITLE BAR TO FOCUS");

    int rec[4];
    unsigned t = 0;
    while (!g_quit) {
        /* 收事件：一次读一条 16 字节记录 */
        for (;;) {
            int n = (int)sys_read(5, rec, sizeof(rec));
            if (n < 16) {
                break;
            }
            if (rec[0] == 1) {
                int ch = rec[1];
                if (ch == '\n') {
                    run_line();
                } else if (ch == 8) {
                    if (llen > 0) {
                        llen--;
                        line[llen] = 0;
                    }
                } else if (ch >= 32 && ch < 127 && llen < 78) {
                    line[llen++] = (char)ch;
                    line[llen] = 0;
                }
            } else if (rec[0] == 2) {
                cx = rec[1];
                cy = rec[2];
                cbtn = rec[3] & 7;
            }
        }

        /* 按下：先判焦点，再判要不要拖 */
        if ((cbtn & 1) && !(prev_btn & 1)) {
            int i = order[1];
            if (hit_title(&wins[i], cx, cy)) {
                drag = i;
                drag_dx = cx - wins[i].x;
                drag_dy = cy - wins[i].y;
            } else if (hit_body(&wins[i], cx, cy)) {
                raise_win(i);
            } else {
                int j = order[0];
                if (hit_title(&wins[j], cx, cy)) {
                    raise_win(j);
                    drag = j;
                    drag_dx = cx - wins[j].x;
                    drag_dy = cy - wins[j].y;
                } else if (hit_body(&wins[j], cx, cy)) {
                    raise_win(j);
                }
            }
        }
        if (!(cbtn & 1)) {
            drag = -1;
        }
        if (drag >= 0) {
            struct win *w = &wins[drag];
            w->x = cx - drag_dx;
            w->y = cy - drag_dy;
            if (w->x < -w->w + 60) { w->x = -w->w + 60; }
            if (w->x > W - 60) { w->x = W - 60; }
            if (w->y < 0) { w->y = 0; }
            if (w->y > H - 40) { w->y = H - 40; }
        }
        prev_btn = cbtn;

        /* 背景 */
        for (int y = 0; y < H; y++) {
            unsigned r = (unsigned)(8 + y * 16 / H);
            unsigned g = (unsigned)(14 + y * 26 / H);
            unsigned b = (unsigned)(30 + y * 58 / H);
            fill(0, y, W, 1, (r << 16) | (g << 8) | b);
        }

        /* 顶栏 */
        fill(0, 0, W, 28, 0x101A2C);
        fill(0, 28, W, 1, 0x22304A);
        fill(8, 6, 16, 16, 0x4FA8FF);
        text(30, 8, "QUIDDRE VEK OS 0.2 - WM.QE RING3", 2, 0xDCE8FF);
        text(W - 300, 9, "INPUT: KEYBOARD + MOUSE", 2, 0x58D68D);

        /* 两个窗口 */
        for (int k = 0; k < 2; k++) {
            int i = order[k];
            struct win *w = &wins[i];
            int focus = (k == 1);
            fill(w->x, w->y, w->w, w->h, 0x0E1526);
            frame(w->x, w->y, w->w, w->h, focus ? w->accent : 0x2C4066, 1);
            fill(w->x + 1, w->y + 1, w->w - 2, 26, focus ? 0x16233A : 0x121A2C);
            text(w->x + 10, w->y + 8, w->title, 2, focus ? w->accent : 0x6C7E9C);
            fill(w->x + w->w - 22, w->y + 9, 12, 12, 0x8A2A2A);
            fill(w->x + 1, w->y + 27, w->w - 2, 1, 0x22304A);
        }

        /* 终端内容 */
        {
            struct win *w = &wins[0];
            for (int i = 0; i < out_n; i++) {
                text(w->x + 16, w->y + 44 + i * 26, out[i], 2, 0xBFD4F2);
            }
            int py = w->y + w->h - 34;
            text(w->x + 16, py, ">", 2, 0x4FA8FF);
            text(w->x + 32, py, line, 2, 0xF2F6FF);
            if ((t / 20) & 1) {
                fill(w->x + 32 + llen * 12, py, 10, 14, 0x4FA8FF);
            }
        }

        /* 输入窗口内容 */
        {
            struct win *w = &wins[1];
            char b[32];
            text(w->x + 16, w->y + 46, "MOUSE", 2, 0x8FB4E8);
            int j = 0;
            b[j++] = (char)('0' + (cx / 1000 % 10));
            b[j++] = (char)('0' + (cx / 100 % 10));
            b[j++] = (char)('0' + (cx / 10 % 10));
            b[j++] = (char)('0' + (cx % 10));
            b[j++] = ' ';
            b[j++] = (char)('0' + (cy / 1000 % 10));
            b[j++] = (char)('0' + (cy / 100 % 10));
            b[j++] = (char)('0' + (cy / 10 % 10));
            b[j++] = (char)('0' + (cy % 10));
            b[j] = 0;
            text(w->x + 110, w->y + 46, b, 2, 0xDCE8FF);

            text(w->x + 16, w->y + 84, "BUTTONS", 2, 0x8FB4E8);
            j = 0;
            b[j++] = (char)('0' + (cbtn & 1));
            b[j++] = (char)('0' + ((cbtn >> 1) & 1));
            b[j++] = (char)('0' + ((cbtn >> 2) & 1));
            b[j] = 0;
            text(w->x + 130, w->y + 84, b, 2, 0xDCE8FF);

            text(w->x + 16, w->y + 122, "DRAG", 2, 0x8FB4E8);
            text(w->x + 110, w->y + 122, drag >= 0 ? "ACTIVE" : "IDLE", 2,
                 drag >= 0 ? 0x58D68D : 0x6C7E9C);

            text(w->x + 16, w->y + 160, "FOCUS", 2, 0x8FB4E8);
            text(w->x + 120, w->y + 160, order[1] == 0 ? "TERMINAL" : "INPUT", 2, 0xE8C46A);

            text(w->x + 16, w->y + 200, "KERNEL PAINTS: 0", 2, 0x58D68D);
        }

        /* 底栏 */
        fill(0, H - 30, W, 30, 0x101A2C);
        fill(0, H - 31, W, 1, 0x22304A);
        fill(8, H - 26, 26, 22, 0x4FA8FF);
        text(14, H - 22, "QK", 2, 0x08101C);
        fill(44, H - 24, 60, 18, 0x24395C);
        text(52, H - 20, "WM", 2, 0xDCE8FF);
        fill(110, H - 24, 60, 18, 0x18243C);
        text(118, H - 20, "SH", 2, 0x8FB4E8);
        text(180, H - 22, "TYPE QUIT + ENTER TO GIVE THE SCREEN BACK", 2, 0x8FB4E8);

        draw_cursor();

        t++;
        sys_sleep(40);
    }

    sys_screen_release();
    puts("[wm] quit, screen released");
    return 0;
}
