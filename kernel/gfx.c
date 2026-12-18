#include "k.h"
#include "io.h"
#include "font8x16.h"

/*
 * 图形层：只做像素、矩形、文字这三件事，窗口和桌面都在 gui.c。
 * 直接画到线性帧缓冲，没有双缓冲 —— 这块屏在 QEMU 里刷一次 100 万像素，
 * 与其攒一帧再拷，不如就地画，省一份 4 MiB 的内存。
 */

static uint32_t *g_px;
static uint64_t g_w, g_h, g_pitch;

/* 裁剪区：桌面只重画脏矩形，所有基元都先跟自己跟裁剪区求交，
 * 这样窗口被拖动时不用整屏 100 万像素重刷。 */
static int g_cx0, g_cy0, g_cx1, g_cy1;

int gfx_ready(void) {
    return g_px != 0;
}

void gfx_init(void) {
    uint64_t pitch_px = 0, w = 0, h = 0;
    fb_get_screen(&g_px, &w, &h, &pitch_px);
    g_w = w;
    g_h = h;
    g_pitch = pitch_px;
    gfx_clip_reset();
}

void gfx_clip_set(int x, int y, int w, int h) {
    if (x < 0) { x = 0; }
    if (y < 0) { y = 0; }
    g_cx0 = x;
    g_cy0 = y;
    g_cx1 = x + (w > 0 ? w : 0);
    g_cy1 = y + (h > 0 ? h : 0);
    if ((uint64_t)g_cx1 > g_w) { g_cx1 = (int)g_w; }
    if ((uint64_t)g_cy1 > g_h) { g_cy1 = (int)g_h; }
}

void gfx_clip_reset(void) {
    g_cx0 = 0;
    g_cy0 = 0;
    g_cx1 = (int)g_w;
    g_cy1 = (int)g_h;
}

uint64_t gfx_width(void)  { return g_w; }
uint64_t gfx_height(void) { return g_h; }

void gfx_pixel(int x, int y, uint32_t c) {
    if (x < g_cx0 || y < g_cy0 || x >= g_cx1 || y >= g_cy1) {
        return;
    }
    g_px[(uint64_t)y * g_pitch + (uint64_t)x] = c;
}

void gfx_rect(int x, int y, int w, int h, uint32_t c) {
    if (w <= 0 || h <= 0) {
        return;
    }
    int x0 = x < g_cx0 ? g_cx0 : x;
    int y0 = y < g_cy0 ? g_cy0 : y;
    int x1 = x + w;
    int y1 = y + h;
    if (x1 > g_cx1) { x1 = g_cx1; }
    if (y1 > g_cy1) { y1 = g_cy1; }
    for (int j = y0; j < y1; j++) {
        uint32_t *row = g_px + (uint64_t)j * g_pitch;
        for (int i = x0; i < x1; i++) {
            row[i] = c;
        }
    }
}

void gfx_frame(int x, int y, int w, int h, uint32_t c) {
    gfx_rect(x, y, w, 1, c);
    gfx_rect(x, y + h - 1, w, 1, c);
    gfx_rect(x, y, 1, h, c);
    gfx_rect(x + w - 1, y, 1, h, c);
}

void gfx_hline(int x, int y, int w, uint32_t c) {
    gfx_rect(x, y, w, 1, c);
}

void gfx_vline(int x, int y, int h, uint32_t c) {
    gfx_rect(x, y, 1, h, c);
}

/* 8x16 位图字体，可在任意 (x,y) 落字 */
void gfx_char(int x, int y, char ch, uint32_t c) {
    if (x + FONT_W <= g_cx0 || y + FONT_H <= g_cy0 || x >= g_cx1 || y >= g_cy1) {
        return;
    }
    unsigned idx = (unsigned char)ch;
    if (idx < FONT_FIRST || idx > FONT_LAST) {
        idx = '?';
    }
    const uint8_t *rows = font8x16[idx - FONT_FIRST];
    for (int j = 0; j < FONT_H; j++) {
        uint8_t bits = rows[j];
        if (!bits) {
            continue;
        }
        for (int i = 0; i < FONT_W; i++) {
            if (bits & (1 << (7 - i))) {
                gfx_pixel(x + i, y + j, c);
            }
        }
    }
}

void gfx_text(int x, int y, const char *s, uint32_t c) {
    while (*s) {
        gfx_char(x, y, *s++, c);
        x += FONT_W;
    }
}

void gfx_text_n(int x, int y, const char *s, int n, uint32_t c) {
    for (int i = 0; i < n && s[i]; i++) {
        gfx_char(x, y, s[i], c);
        x += FONT_W;
    }
}

/* 放大整倍，用来做标题水印 */
void gfx_text_scale(int x, int y, const char *s, uint32_t c, int sc) {
    unsigned idx;
    if (y + FONT_H * sc <= g_cy0 || y >= g_cy1) {
        return;
    }
    while (*s) {
        idx = (unsigned char)*s++;
        if (idx < FONT_FIRST || idx > FONT_LAST) {
            idx = '?';
        }
        const uint8_t *rows = font8x16[idx - FONT_FIRST];
        for (int j = 0; j < FONT_H; j++) {
            uint8_t bits = rows[j];
            if (!bits) {
                continue;
            }
            for (int i = 0; i < FONT_W; i++) {
                if (bits & (1 << (7 - i))) {
                    gfx_rect(x + i * sc, y + j * sc, sc, sc, c);
                }
            }
        }
        x += FONT_W * sc;
    }
}

int gfx_text_width(const char *s) {
    int n = 0;
    while (s[n]) {
        n++;
    }
    return n * FONT_W;
}

/* 半透明感的竖渐变，只用整数算，避免浮点 */
void gfx_vgradient(int x, int y, int w, int h, uint32_t top, uint32_t bottom) {
    int tr = (int)((top >> 16) & 0xFF), tg = (int)((top >> 8) & 0xFF), tb = (int)(top & 0xFF);
    int br = (int)((bottom >> 16) & 0xFF), bg = (int)((bottom >> 8) & 0xFF), bb = (int)(bottom & 0xFF);
    for (int j = 0; j < h; j++) {
        int r = tr + (br - tr) * j / (h > 1 ? h - 1 : 1);
        int g = tg + (bg - tg) * j / (h > 1 ? h - 1 : 1);
        int b = tb + (bb - tb) * j / (h > 1 ? h - 1 : 1);
        gfx_rect(x, y + j, w, 1, fb_color((uint8_t)r, (uint8_t)g, (uint8_t)b));
    }
}

/* 鼠标箭头：11x17 的实心多边形，白底黑边，画在最后 */
void gfx_cursor(int x, int y) {
    static const uint16_t rows[17] = {
        0x100, 0x180, 0x1C0, 0x1E0, 0x1F0, 0x1F8, 0x1FC, 0x1FE,
        0x1FF, 0x1F8, 0x1F0, 0x1B0, 0x130, 0x100, 0x100, 0x0, 0x0
    };
    static const uint16_t edge[17] = {
        0x200, 0x3C0, 0x3E0, 0x3F0, 0x3F8, 0x3FC, 0x3FE, 0x3FF,
        0x3FF, 0x3FC, 0x3F8, 0x3F8, 0x3B8, 0x338, 0x218, 0x18, 0x8
    };
    for (int j = 0; j < 17; j++) {
        for (int i = 0; i < 11; i++) {
            uint16_t bit = (uint16_t)(1u << (10 - i));
            if (edge[j] & bit) {
                gfx_pixel(x + i, y + j, 0x000000);
            } else if (rows[j] & bit) {
                gfx_pixel(x + i, y + j, 0xFFFFFF);
            }
        }
    }
}
