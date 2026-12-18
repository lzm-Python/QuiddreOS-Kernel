#include "k.h"

/*
 * QK 0.2 第十二批：把整块屏幕交给 ring3
 *
 * 内核不再独占显示：一个用户态程序调 sys_screen_map 后，帧缓冲整段映射进它的地址空间，
 * 从此每一个像素都由它写。内核这边只做两件事——把画面挂起、程序退出后收回。
 */

#define SCREEN_VA 0x8000000ull

struct screen_info {
    int w, h, pitch_px, off_px, pages;
};

static int g_owner = -1;
static uint64_t g_fb_base;
static int g_fb_pages;

long screen_map(int tid, uint64_t info_uva) {
    if (g_owner >= 0) {
        return -1;
    }
    uint64_t start = 0, len = 0;
    if (!fb_phys_range(&start, &len) || len == 0) {
        return -2;
    }
    uint64_t pml4 = sched_cr3(tid);
    if (!pml4) {
        return -3;
    }
    /* limine 给的是 HHDM 虚拟地址，页表里必须放物理地址 */
    uint64_t phys_start = start - hhdm_offset();
    uint64_t base = phys_start & ~0xFFFull;
    uint64_t off = phys_start - base;
    int pages = (int)((off + len + 4095) / 4096);
    if (pages <= 0 || pages > 4096) {
        return -4;
    }
    for (int i = 0; i < pages; i++) {
        vmm_map_user_shared(pml4, SCREEN_VA + (uint64_t)i * 4096, base + (uint64_t)i * 4096);
    }

    uint32_t *px = 0;
    uint64_t w = 0, h = 0, pitch = 0;
    fb_get_screen(&px, &w, &h, &pitch);
    struct screen_info si;
    si.w = (int)w;
    si.h = (int)h;
    si.pitch_px = (int)pitch;
    si.off_px = (int)(off / 4);
    si.pages = pages;
    if (info_uva && vmm_copy_to_user(pml4, info_uva, &si, (uint32_t)sizeof(si)) < 0) {
        return -5;
    }

    g_fb_base = base;
    g_fb_pages = pages;
    g_owner = tid;
    return 0;
}

int screen_owner(void) { return g_owner; }
uint64_t screen_va(void) { return SCREEN_VA; }
uint64_t screen_phys(void) { return g_fb_base; }
int screen_pages(void) { return g_fb_pages; }

void screen_release(int tid) {
    if (tid < 0 || g_owner == tid) {
        g_owner = -1;
    }
}
