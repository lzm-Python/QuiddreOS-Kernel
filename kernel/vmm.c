#include "k.h"
#include "io.h"

/*
 * QK 0.2: our own 4-level page tables.
 *
 * The bootloader leaves a tree behind that maps everything identity-mapped and
 * also at the HHDM offset. We build a fresh tree with only two things in it:
 *   1. HHDM: all physical memory at hhdm_offset, 1 GiB pages, RW
 *   2. kernel image at its link address, 4 KiB pages
 * Then we load CR3. Address 0 stops being readable at that moment.
 */

extern char __kernel_end[];

#define PAGE 4096ull
#define GiB  (1ull << 30)

#define PTE_P     (1ull << 0)
#define PTE_W     (1ull << 1)
#define PTE_U     (1ull << 2)
#define PTE_PS    (1ull << 7)
#define PTE_ADDR  0x000ffffffffff000ull

static uint64_t g_hhdm;
static uint64_t g_pml4_phys;
static uint64_t g_tables;
static uint64_t g_limit;
static uint64_t g_kvirt, g_kphys, g_klen;

static inline uint64_t *at(uint64_t phys) {
    return (uint64_t *)(phys + g_hhdm);
}

static uint64_t alloc_table(void) {
    uint64_t p = pmm_alloc_page();
    if (p == 0) {
        panic("vmm: out of memory for page tables");
    }
    uint64_t *t = at(p);
    for (int i = 0; i < 512; i++) {
        t[i] = 0;
    }
    g_tables++;
    return p;
}

static uint64_t next_level(uint64_t *entry) {
    if ((*entry & PTE_P) == 0) {
        uint64_t phys = alloc_table();
        *entry = phys | PTE_P | PTE_W;
    }
    return *entry & PTE_ADDR;
}

static void map_page(uint64_t *pml4, uint64_t virt, uint64_t phys, uint64_t flags) {
    uint64_t *pdpt = at(next_level(&pml4[(virt >> 39) & 511]));
    uint64_t *pd   = at(next_level(&pdpt[(virt >> 30) & 511]));
    uint64_t *pt   = at(next_level(&pd[(virt >> 21) & 511]));
    pt[(virt >> 12) & 511] = (phys & PTE_ADDR) | flags | PTE_P;
}

/* 用户页走的这条链路上，每一级都要带 U 位，否则 CPL3 取指就 #PF */
static uint64_t next_level_user(uint64_t *entry) {
    if ((*entry & PTE_P) == 0) {
        uint64_t phys = alloc_table();
        *entry = phys | PTE_P | PTE_W | PTE_U;
    } else {
        *entry |= PTE_U;
    }
    return *entry & PTE_ADDR;
}

void vmm_init(void) {
    g_hhdm = hhdm_offset();

    /* everything RAM, plus the framebuffer which lives up in MMIO space */
    uint64_t top = pmm_highest_usable();
    uint64_t fb_addr = 0, fb_len = 0;
    if (fb_phys_range(&fb_addr, &fb_len)) {
        uint64_t fb_end = (fb_addr - g_hhdm) + fb_len; /* fb address is a virtual one */
        if (fb_end > top) {
            top = fb_end;
        }
    }

    g_limit = ((top + GiB - 1) / GiB) * GiB;
    if (g_limit > 4 * GiB) {
        g_limit = 4 * GiB; /* the pmm bitmap stops there too */
    }

    g_pml4_phys = alloc_table();
    uint64_t *pml4 = at(g_pml4_phys);

    /* 1. HHDM, 1 GiB per entry */
    {
        uint64_t pdpt_phys = alloc_table();
        uint64_t *pdpt = at(pdpt_phys);
        pml4[(g_hhdm >> 39) & 511] = pdpt_phys | PTE_P | PTE_W;
        for (uint64_t i = 0; i < g_limit / GiB; i++) {
            pdpt[i] = (i * GiB) | PTE_P | PTE_W | PTE_PS;
        }
    }

    /* 2. kernel image */
    {
        uint64_t kphys = 0, kvirt = 0;
        if (!pmm_kernel_phys(&kphys, &kvirt)) {
            panic("vmm: no executable address info");
        }
        g_kvirt = kvirt;
        g_kphys = kphys;
        g_klen = ((uint64_t)__kernel_end - g_kvirt + PAGE - 1) / PAGE * PAGE;
        for (uint64_t off = 0; off < g_klen; off += PAGE) {
            map_page(pml4, g_kvirt + off, g_kphys + off, PTE_W);
        }
    }

    /* 3. no identity map in this tree: address 0 dies here */
    write_cr3(g_pml4_phys);
}

uint64_t vmm_pml4(void)   { return g_pml4_phys; }
uint64_t vmm_tables(void) { return g_tables; }
uint64_t vmm_limit(void)  { return g_limit; }
uint64_t vmm_kvirt(void)  { return g_kvirt; }
uint64_t vmm_kphys(void)  { return g_kphys; }
uint64_t vmm_klen(void)   { return g_klen; }

/* 用户页：4 KiB，U|W，各级表项都带 U */
void vmm_map_user(uint64_t virt, uint64_t phys) {
    uint64_t *pml4 = at(g_pml4_phys);
    uint64_t *pdpt = at(next_level_user(&pml4[(virt >> 39) & 511]));
    uint64_t *pd   = at(next_level_user(&pdpt[(virt >> 30) & 511]));
    uint64_t *pt   = at(next_level_user(&pd[(virt >> 21) & 511]));
    pt[(virt >> 12) & 511] = (phys & PTE_ADDR) | PTE_P | PTE_W | PTE_U;
    invalidate_page(virt);
}

void vmm_unmap_user(uint64_t virt) {
    uint64_t *pml4 = at(g_pml4_phys);
    uint64_t e = pml4[(virt >> 39) & 511];
    if ((e & PTE_P) == 0) {
        return;
    }
    uint64_t *pdpt = at(e & PTE_ADDR);
    e = pdpt[(virt >> 30) & 511];
    if ((e & PTE_P) == 0 || (e & PTE_PS)) {
        return;
    }
    uint64_t *pd = at(e & PTE_ADDR);
    e = pd[(virt >> 21) & 511];
    if ((e & PTE_P) == 0 || (e & PTE_PS)) {
        return;
    }
    uint64_t *pt = at(e & PTE_ADDR);
    pt[(virt >> 12) & 511] = 0;
    invalidate_page(virt);
}

/* 内核替用户读缓冲时要先把用户虚拟地址翻成物理地址，再经 HHDM 访问 */
uint64_t vmm_user_phys(uint64_t virt) {
    uint64_t *pml4 = at(g_pml4_phys);
    uint64_t e = pml4[(virt >> 39) & 511];
    if ((e & PTE_P) == 0) {
        return 0;
    }
    uint64_t *pdpt = at(e & PTE_ADDR);
    e = pdpt[(virt >> 30) & 511];
    if ((e & PTE_P) == 0 || (e & PTE_PS)) {
        return 0;
    }
    uint64_t *pd = at(e & PTE_ADDR);
    e = pd[(virt >> 21) & 511];
    if ((e & PTE_P) == 0 || (e & PTE_PS)) {
        return 0;
    }
    uint64_t *pt = at(e & PTE_ADDR);
    e = pt[(virt >> 12) & 511];
    if ((e & PTE_P) == 0) {
        return 0;
    }
    return (e & PTE_ADDR) | (virt & 0xFFF);
}

int vmm_mapped(uint64_t virt) {
    uint64_t *pml4 = at(g_pml4_phys);
    uint64_t e = pml4[(virt >> 39) & 511];
    if ((e & PTE_P) == 0) {
        return 0;
    }
    uint64_t *pdpt = at(e & PTE_ADDR);
    e = pdpt[(virt >> 30) & 511];
    if ((e & PTE_P) == 0) {
        return 0;
    }
    if (e & PTE_PS) {
        return 1;
    }
    uint64_t *pd = at(e & PTE_ADDR);
    e = pd[(virt >> 21) & 511];
    if ((e & PTE_P) == 0) {
        return 0;
    }
    if (e & PTE_PS) {
        return 1;
    }
    uint64_t *pt = at(e & PTE_ADDR);
    e = pt[(virt >> 12) & 511];
    return (e & PTE_P) != 0;
}
