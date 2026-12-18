/* QK 0.2 第十二批：ring3 窗口管理器
 *
 * 内核调 sys_screen_map 把整块帧缓冲（1280x800x32）映射到 0x8000000，
 * 然后自己一帧都不画。这里的每个像素都由这个进程写。
 */
#include "libc.h"

struct screen_info {
    int w, h, pitch_px, off_px, pages;
};

#define SCR ((volatile unsigned int *)0x8000000)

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

/* 5x7 点阵，每字符 5 列，位 0 在最上面 */
static const unsigned char *glyph(char c) {
    static const unsigned char tbl[][5] = {
        {0x7E,0x11,0x11,0x11,0x7E}, /* A */
        {0x7F,0x49,0x49,0x49,0x36}, /* B */
        {0x3E,0x41,0x41,0x41,0x22}, /* C */
        {0x7F,0x41,0x41,0x22,0x1C}, /* D */
        {0x7F,0x49,0x49,0x49,0x41}, /* E */
        {0x7F,0x09,0x09,0x09,0x01}, /* F */
        {0x3E,0x41,0x49,0x49,0x7A}, /* G */
        {0x7F,0x08,0x08,0x08,0x7F}, /* H */
        {0x00,0x41,0x7F,0x41,0x00}, /* I */
        {0x20,0x40,0x41,0x3F,0x01}, /* J */
        {0x7F,0x08,0x14,0x22,0x41}, /* K */
        {0x7F,0x40,0x40,0x40,0x40}, /* L */
        {0x7F,0x02,0x0C,0x02,0x7F}, /* M */
        {0x7F,0x04,0x08,0x10,0x7F}, /* N */
        {0x3E,0x41,0x41,0x41,0x3E}, /* O */
        {0x7F,0x09,0x09,0x09,0x06}, /* P */
        {0x3E,0x41,0x51,0x21,0x5E}, /* Q */
        {0x7F,0x09,0x19,0x29,0x46}, /* R */
        {0x46,0x49,0x49,0x49,0x31}, /* S */
        {0x01,0x01,0x7F,0x01,0x01}, /* T */
        {0x3F,0x40,0x40,0x40,0x3F}, /* U */
        {0x1F,0x20,0x40,0x20,0x1F}, /* V */
        {0x3F,0x40,0x38,0x40,0x3F}, /* W */
        {0x63,0x14,0x08,0x14,0x63}, /* X */
        {0x07,0x08,0x70,0x08,0x07}, /* Y */
        {0x61,0x51,0x49,0x45,0x43}, /* Z */
        {0x3E,0x51,0x49,0x45,0x3E}, /* 0 */
        {0x00,0x42,0x7F,0x40,0x00}, /* 1 */
        {0x42,0x61,0x51,0x49,0x46}, /* 2 */
        {0x21,0x41,0x45,0x4B,0x31}, /* 3 */
        {0x18,0x14,0x12,0x7F,0x10}, /* 4 */
        {0x27,0x45,0x45,0x45,0x39}, /* 5 */
        {0x3C,0x4A,0x49,0x49,0x30}, /* 6 */
        {0x01,0x71,0x09,0x05,0x03}, /* 7 */
        {0x36,0x49,0x49,0x49,0x36}, /* 8 */
        {0x06,0x49,0x49,0x29,0x1E}, /* 9 */
        {0x00,0x60,0x60,0x00,0x00}, /* . */
        {0x08,0x08,0x08,0x08,0x08}, /* - */
        {0x00,0x36,0x36,0x00,0x00}, /* : */
        {0x00,0x00,0x00,0x00,0x00}, /* space */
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
    return tbl[39];
}

static void text(int x, int y, const char *s, int sc, unsigned c) {
    for (; *s; s++) {
        const unsigned char *g = glyph(*s);
        for (int col = 0; col < 5; col++) {
            unsigned bits = g[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (1u << row)) {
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

static void window(int x, int y, int w, int h, const char *title, unsigned accent) {
    fill(x, y, w, h, 0x0E1526);
    frame(x, y, w, h, 0x2C4066, 1);
    fill(x + 1, y + 1, w - 2, 26, 0x16233A);
    text(x + 10, y + 8, title, 2, accent);
    fill(x + w - 22, y + 9, 12, 12, 0x8A2A2A);
    fill(x + 1, y + 27, w - 2, 1, 0x22304A);
}

int main(void) {
    struct screen_info si;
    long rc = sys_screen_map(&si);
    printf("[wm] sys_screen_map = %d, %dx%d pitch %d\n", (int)rc, si.w, si.h, si.pitch_px);
    if (rc < 0) {
        puts("[wm] no screen, giving up");
        return 1;
    }
    W = si.w;
    H = si.h;
    PT = si.pitch_px;
    OF = si.off_px;
    base = (unsigned *)(0x8000000 + (unsigned long)OF * 4);
    printf("[wm] framebuffer at 0x8000000, %d pages, every pixel from ring3\n", si.pages);

    {
        unsigned long b = (unsigned long)base;
        printf("[wm] base %d %d, w %d h %d pt %d of %d\n",
               (int)(b >> 32), (int)(b & 0xFFFFFFFF), W, H, PT, OF);
    }

    unsigned t = 0;
    for (int f = 0; f < 240; f++) {
        /* 背景：上深下浅的竖向渐变 */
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
        text(30, 8, "QUIDDRE VEK OS 0.2 - WM IN RING3", 2, 0xDCE8FF);
        text(W - 190, 9, "RING3", 2, 0x58D68D);

        window(70, 80, 700, 380, "TERMINAL - USER SPACE", 0x4FA8FF);
        text(92, 128, "KERNEL NO LONGER PAINTS", 2, 0xDCE8FF);
        text(92, 156, "THIS WHOLE SCREEN IS WRITTEN", 2, 0x8FB4E8);
        text(92, 184, "BY WM.QE AT RING 3.", 2, 0x8FB4E8);
        text(92, 224, "SYSCALL 16 MAPS 1280X800X32", 2, 0x58D68D);
        text(92, 252, "AT 0X8000000, 1024 PAGES.", 2, 0x58D68D);
        text(92, 292, "WHEN THIS PROCESS EXITS", 2, 0xE8C46A);
        text(92, 320, "THE KERNEL TAKES IT BACK.", 2, 0xE8C46A);

        /* 帧计数器：属于这个进程自己的动画 */
        char num[8];
        unsigned v = t;
        int d = 6;
        num[7] = 0;
        num[6] = (char)('0' + (v % 10));
        num[5] = (char)('0' + (v / 10 % 10));
        num[4] = (char)('0' + (v / 100 % 10));
        num[3] = (char)('0' + (v / 1000 % 10));
        num[2] = (char)('.');
        num[1] = (char)('0' + (v / 10000 % 10));
        num[0] = (char)('0' + (v / 100000 % 10));
        (void)d;

        window(800, 80, 410, 190, "FRAMES", 0x58D68D);
        text(830, 130, num, 6, 0xDCE8FF);

        window(800, 300, 410, 200, "PROGRESS", 0xE8C46A);
        int bw = 350;
        int p = (int)(t % 40) * bw / 39;
        fill(830, 360, bw, 26, 0x1A2440);
        fill(830, 360, p, 26, 0x4FA8FF);
        text(830, 410, "RING3 BUSY", 2, 0x8FB4E8);

        /* 底栏 */
        fill(0, H - 30, W, 30, 0x101A2C);
        fill(0, H - 31, W, 1, 0x22304A);
        fill(8, H - 26, 26, 22, 0x4FA8FF);
        text(14, H - 22, "QK", 2, 0x08101C);
        fill(44, H - 24, 60, 18, 0x24395C);
        text(52, H - 20, "WM", 2, 0xDCE8FF);
        fill(110, H - 24, 60, 18, 0x18243C);
        text(118, H - 20, "SH", 2, 0x8FB4E8);
        fill(176, H - 24, 74, 18, 0x18243C);
        text(184, H - 20, "APP", 2, 0x8FB4E8);
        text(W - 350, H - 22, "SCREEN OWNED BY WM.QE RING3", 2, 0x8FB4E8);

        t++;
        sys_sleep(70);
    }

    sys_screen_release();
    puts("[wm] screen released, kernel painting back");
    return 0;
}
