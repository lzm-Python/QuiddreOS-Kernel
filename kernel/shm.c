#include "k.h"
#include "io.h"

/*
 * QK 0.2 第六批 B：共享内存
 *
 * 按整型 key 命名。一端先建、别的一端按同一个 key 挂上，同一批物理页在两张
 * PML4 里各映射一次——最快的进程间通道，也最容易搞错（谁写谁看得见）。
 *
 * 每段最多 16 页（64 KiB），最多 8 段。用户侧固定挂在 0x4000000，一个进程同时
 * 只挂一段：这一批只需要"两个程序能对着同一块内存说话"。
 */

#define SHM_MAX_SEC   8
#define SHM_MAX_PAGES 16
#define SHM_BASE      0x4000000ull

struct shm {
    int used;
    int key;
    uint32_t pages;
    uint64_t phys[SHM_MAX_PAGES];
};

static struct shm g_shm[SHM_MAX_SEC];

void shm_init(void) {
    for (int i = 0; i < SHM_MAX_SEC; i++) {
        g_shm[i].used = 0;
        g_shm[i].key = 0;
        g_shm[i].pages = 0;
    }
}

static struct shm *find(int key) {
    for (int i = 0; i < SHM_MAX_SEC; i++) {
        if (g_shm[i].used && g_shm[i].key == key) {
            return &g_shm[i];
        }
    }
    return 0;
}

/* 把 key 的段挂到当前任务的 0x4000000；没有就建。返回用户地址，失败 0。 */
uint64_t shm_attach(int key, uint32_t pages) {
    if (pages == 0) {
        pages = 1;
    }
    if (pages > SHM_MAX_PAGES) {
        pages = SHM_MAX_PAGES;
    }

    struct shm *s = find(key);
    if (!s) {
        for (int i = 0; i < SHM_MAX_SEC; i++) {
            if (!g_shm[i].used) {
                s = &g_shm[i];
                break;
            }
        }
    }
    if (!s) {
        return 0;
    }
    if (!s->used) {
        s->used = 1;
        s->key = key;
        s->pages = pages;
        for (uint32_t p = 0; p < pages; p++) {
            uint64_t phys = pmm_alloc_page();
            if (!phys) {
                s->used = 0;
                return 0;
            }
            uint8_t *z = (uint8_t *)(phys + hhdm_offset());
            for (int k = 0; k < 4096; k++) {
                z[k] = 0;
            }
            s->phys[p] = phys;
        }
    }

    uint64_t pml4 = read_cr3();
    for (uint32_t p = 0; p < s->pages; p++) {
        uint64_t va = SHM_BASE + (uint64_t)p * 4096;
        if (vmm_user_phys_at(pml4, va) == 0) {
            vmm_map_user_shared(pml4, va, s->phys[p]);
        }
    }
    kprintf("[shm] key %d attached at %p, %lu pages (%lu KiB)\n",
            key, (void *)SHM_BASE, (unsigned long)s->pages,
            (unsigned long)(s->pages * 4));
    return SHM_BASE;
}
