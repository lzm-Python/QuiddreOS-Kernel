#include "k.h"
#include <limine.h>

/*
 * 显存只归 ring3 用。
 *
 * 内核这里只做四件事：找到帧缓冲、报尺寸、报物理范围（给 screen.c 映射）、
 * 开机把屏幕刷成底色。一个像素都不画字——界面全部在 wm.qe 里。
 */

extern volatile uint64_t limine_base_revision[3];

static volatile struct limine_framebuffer_request fb_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0,
};

static struct limine_framebuffer *g_fb;
static uint32_t *g_px;
static uint64_t g_pitch_px;
static int g_ready;

int fb_ready(void) {
    return g_ready;
}

int fb_phys_range(uint64_t *start, uint64_t *len) {
    if (g_fb == NULL || start == NULL || len == NULL) {
        return 0;
    }
    *start = (uint64_t)g_fb->address;
    *len = (uint64_t)g_fb->pitch * g_fb->height;
    return 1;
}

void fb_get_screen(uint32_t **px, uint64_t *w, uint64_t *h, uint64_t *pitch_px) {
    if (px) { *px = g_px; }
    if (w) { *w = g_fb ? g_fb->width : 0; }
    if (h) { *h = g_fb ? g_fb->height : 0; }
    if (pitch_px) { *pitch_px = g_pitch_px; }
}

void fb_clear(void) {
    if (!g_ready) {
        return;
    }
    for (uint64_t y = 0; y < g_fb->height; y++) {
        uint32_t *row = (uint32_t *)((uint8_t *)g_px + y * g_fb->pitch);
        for (uint64_t x = 0; x < g_fb->width; x++) {
            row[x] = 0x000A101E;
        }
    }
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
    g_ready = 1;
    fb_clear();
}
