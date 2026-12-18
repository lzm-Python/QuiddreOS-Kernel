#include "k.h"
#include "io.h"
#include "font8x16.h"
#include <limine.h>

extern volatile uint64_t limine_base_revision[3];

static volatile struct limine_framebuffer_request fb_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0,
};

static struct limine_framebuffer *g_fb;
static uint32_t *g_px;
static uint64_t g_pitch_px, g_cols, g_rows;
static uint64_t g_cur_x, g_cur_y;
static int g_ready;
static int g_text_on = 1; /* GUI 起来以后文字终端让位，输出改投 gui 的日志环 */
#define FB_MARGIN_X 8
#define FB_MARGIN_Y FONT_H

static uint32_t g_fg, g_bg, g_dim, g_accent;

static uint32_t pack(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint32_t)r << g_fb->red_mask_shift) |
           ((uint32_t)g << g_fb->green_mask_shift) |
           ((uint32_t)b << g_fb->blue_mask_shift);
}

static void putpix(uint64_t x, uint64_t y, uint32_t c) {
    if (x >= g_fb->width || y >= g_fb->height) {
        return;
    }
    g_px[y * g_pitch_px + x] = c;
}

static void fill_rect(uint64_t x, uint64_t y, uint64_t w, uint64_t h, uint32_t c) {
    for (uint64_t j = 0; j < h; j++) {
        for (uint64_t i = 0; i < w; i++) {
            putpix(x + i, y + j, c);
        }
    }
}

int fb_ready(void) {
    return g_ready;
}

void fb_clear(void) {
    if (!g_ready) {
        return;
    }
    fill_rect(0, 0, g_fb->width, g_fb->height, g_bg);
    g_cur_x = 0;
    g_cur_y = 0;
}

static void scroll_one_line(void) {
    uint64_t line = FONT_H;
    uint64_t bytes_per_row = g_fb->pitch;
    uint8_t *base = (uint8_t *)g_px;
    uint64_t movable = (g_rows - 1) * line;
    for (uint64_t row = 0; row < movable; row++) {
        uint32_t *dst = (uint32_t *)(base + row * bytes_per_row);
        uint32_t *src = (uint32_t *)(base + (row + line) * bytes_per_row);
        for (uint64_t i = 0; i < g_pitch_px; i++) {
            dst[i] = src[i];
        }
    }
    fill_rect(0, FB_MARGIN_Y + (g_rows - 1) * line, g_fb->width, line, g_bg);
}

static void draw_glyph(uint64_t cx, uint64_t cy, char c, uint32_t color) {
    unsigned idx = (unsigned char)c;
    if (idx < FONT_FIRST || idx > FONT_LAST) {
        idx = '?';
    }
    const uint8_t *rows = font8x16[idx - FONT_FIRST];
    uint64_t ox = FB_MARGIN_X + cx * FONT_W, oy = FB_MARGIN_Y + cy * FONT_H;
    for (int y = 0; y < FONT_H; y++) {
        uint8_t bits = rows[y];
        for (int x = 0; x < FONT_W; x++) {
            if (bits & (1 << (7 - x))) {
                putpix(ox + x, oy + y, color);
            } else {
                putpix(ox + x, oy + y, g_bg);
            }
        }
    }
}

void fb_putc(char c) {
    if (!g_ready) {
        return;
    }
    if (!g_text_on) {
        gui_capture(c); /* 串口照旧由 kputc 走，屏幕交给窗口 */
        return;
    }
    if (c == '\n') {
        g_cur_x = 0;
        g_cur_y++;
    } else if (c == '\r') {
        g_cur_x = 0;
    } else if (c == '\b') {
        if (g_cur_x > 0) {
            g_cur_x--;
            draw_glyph(g_cur_x, g_cur_y, ' ', g_fg);
        }
    } else if (c == '\t') {
        g_cur_x = (g_cur_x + 4) & ~3ULL;
    } else {
        draw_glyph(g_cur_x, g_cur_y, c, g_fg);
        g_cur_x++;
    }
    if (g_cur_x >= g_cols) {
        g_cur_x = 0;
        g_cur_y++;
    }
    while (g_cur_y >= g_rows) {
        scroll_one_line();
        g_cur_y--;
    }
}

void fb_write(const char *s) {
    while (*s) {
        fb_putc(*s++);
    }
}

/* physical range the framebuffer driver writes into, for the vmm to map */
int fb_phys_range(uint64_t *start, uint64_t *len) {
    if (g_fb == NULL || start == NULL || len == NULL) {
        return 0;
    }
    *start = (uint64_t)g_fb->address;
    *len = (uint64_t)g_fb->pitch * g_fb->height;
    return 1;
}

void fb_text_on(int on) {
    g_text_on = on ? 1 : 0;
}

int fb_text_enabled(void) {
    return g_text_on;
}

void fb_get_screen(uint32_t **px, uint64_t *w, uint64_t *h, uint64_t *pitch_px) {
    if (px) { *px = g_px; }
    if (w) { *w = g_fb ? g_fb->width : 0; }
    if (h) { *h = g_fb ? g_fb->height : 0; }
    if (pitch_px) { *pitch_px = g_pitch_px; }
}

uint32_t fb_color(uint8_t r, uint8_t g, uint8_t b) {
    return pack(r, g, b);
}

void fb_init(void) {
    if (!LIMINE_BASE_REVISION_SUPPORTED(limine_base_revision)) {
        return;
    }
    if (fb_request.response == NULL || fb_request.response->framebuffer_count < 1) {
        return;
    }
    g_fb = fb_request.response->framebuffers[0];
    if (g_fb->bpp != 32) {
        return;
    }
    g_px = (uint32_t *)g_fb->address;
    g_pitch_px = g_fb->pitch / 4;
    g_cols = (g_fb->width - 2 * FB_MARGIN_X) / FONT_W;
    g_rows = (g_fb->height - FB_MARGIN_Y - 2) / FONT_H;
    g_fg = pack(0xD8, 0xE2, 0xF2);
    g_bg = pack(0x0A, 0x10, 0x1E);
    g_dim = pack(0x5A, 0x6C, 0x86);
    g_accent = pack(0x5C, 0xC8, 0xFF);
    (void)g_dim;
    (void)g_accent;
    g_ready = 1;
    fb_clear();
    /* top status band: a thin accent line, proves direct framebuffer writes */
    fill_rect(0, 0, g_fb->width, 2, g_accent);
}
