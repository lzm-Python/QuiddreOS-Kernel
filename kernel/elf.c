#include "k.h"

/*
 * QK 0.2 第四批 C：ELF64 加载器
 *
 * 从 QFS 里读一个真正的可执行文件，按 PT_LOAD 段一页一页分配、填数据、带 U 位
 * 映射进用户地址空间，然后在 0x2000000 下面搭三页栈，交给调度器当 ring3 任务跑。
 *
 * 这一批不支持动态链接、不支持 argc/argv、不支持 bss 以外的重定位——
 * 用户程序是 -nostdlib -static 编出来的，段地址 0x1000000 起。
 */

#define PT_LOAD     1
#define ELF_MAGIC   0x464C457Fu
#define ELFCLASS64  2
#define ELF_MACHINE 62 /* x86-64 */

#define USER_STACK_TOP  0x2000000ull
#define USER_STACK_PAGE 4096ull
#define USER_STACK_PGS  3

struct elf64_ehdr {
    uint32_t magic;
    uint8_t  cls, data, version, osabi;
    uint8_t  pad[8];
    uint16_t type, machine;
    uint32_t version2;
    uint64_t entry, phoff, shoff;
    uint32_t flags;
    uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
} __attribute__((packed));

struct elf64_phdr {
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
} __attribute__((packed));

static uint8_t g_hdr[64] __attribute__((aligned(16)));
static uint8_t g_phs[512] __attribute__((aligned(16)));
static uint8_t g_page[4096] __attribute__((aligned(16)));

static void page_zero(uint64_t phys) {
    uint8_t *p = (uint8_t *)(phys + hhdm_offset());
    for (int i = 0; i < 4096; i++) {
        p[i] = 0;
    }
}

/* 返回加载的段数，失败返回 -1 */
int elf_run(const char *name) {
    struct qfs_entry *e = qfs_find(name);
    if (!e) {
        kprintf("[elf] no such file: %s\n", name);
        return -1;
    }
    if (e->size < sizeof(struct elf64_ehdr)) {
        kprintf("[elf] %s: too small (%lu bytes)\n", name, (unsigned long)e->size);
        return -1;
    }

    int got = qfs_read_range(e, 0, g_hdr, sizeof(g_hdr));
    if (got != (int)sizeof(g_hdr)) {
        kprintf("[elf] %s: header read failed (%d)\n", name, got);
        return -1;
    }
    struct elf64_ehdr *h = (struct elf64_ehdr *)g_hdr;
    if (h->magic != ELF_MAGIC) {
        kprintf("[elf] %s: not an ELF (magic %08lx)\n", name, (unsigned long)h->magic);
        return -1;
    }
    if (h->cls != ELFCLASS64 || h->machine != ELF_MACHINE) {
        kprintf("[elf] %s: want ELF64 x86-64, got cls=%u machine=%u\n",
                name, h->cls, h->machine);
        return -1;
    }
    if (h->phnum == 0 || (uint32_t)h->phnum * h->phentsize > sizeof(g_phs)) {
        kprintf("[elf] %s: program headers out of range (phnum=%u)\n", name, h->phnum);
        return -1;
    }
    if (qfs_read_range(e, (uint32_t)h->phoff, g_phs, (uint32_t)h->phnum * h->phentsize) < 0) {
        kprintf("[elf] %s: cannot read program headers\n", name);
        return -1;
    }

    kprintf("[elf] %s: %lu bytes, entry %p, %u phdrs\n",
            name, (unsigned long)e->size, (void *)h->entry, h->phnum);

    int segs = 0;
    uint64_t pages = 0;
    for (uint32_t i = 0; i < h->phnum; i++) {
        struct elf64_phdr *p = (struct elf64_phdr *)(g_phs + i * h->phentsize);
        if (p->type != PT_LOAD || p->memsz == 0) {
            continue;
        }
        uint64_t vstart = p->vaddr & ~0xFFFull;
        uint64_t vend = (p->vaddr + p->memsz + 0xFFF) & ~0xFFFull;
        kprintf("[elf] seg%u: vaddr %p filesz %lu memsz %lu -> %lu pages\n",
                i, (void *)p->vaddr, (unsigned long)p->filesz,
                (unsigned long)p->memsz, (unsigned long)((vend - vstart) / 4096));

        for (uint64_t vpg = vstart; vpg < vend; vpg += 4096) {
            /* 同一页可能被两个段共用（.text 和 .rodata 挨着），第二个段必须
             * 复用已经映射的物理页，否则会把前一个段的内容整页盖掉。 */
            uint64_t phys = vmm_user_phys(vpg);
            if (phys == 0) {
                phys = pmm_alloc_page();
                if (phys == 0) {
                    kprintf("[elf] out of memory at %p\n", (void *)vpg);
                    return -1;
                }
                page_zero(phys);
                vmm_map_user(vpg, phys);
            }

            /* 这个页和文件数据重叠的部分 */
            uint64_t want_lo = vpg > p->vaddr ? vpg : p->vaddr;
            uint64_t want_hi = (vpg + 4096) < (p->vaddr + p->filesz)
                                   ? (vpg + 4096)
                                   : (p->vaddr + p->filesz);
            if (want_hi > want_lo) {
                uint32_t len = (uint32_t)(want_hi - want_lo);
                uint32_t foff = (uint32_t)(p->offset + (want_lo - p->vaddr));
                int n = qfs_read_range(e, foff, g_page, len);
                if (n != (int)len) {
                    kprintf("[elf] read fail at file off %lu (%d)\n",
                            (unsigned long)foff, n);
                    return -1;
                }
                uint8_t *dst = (uint8_t *)(phys + hhdm_offset());
                for (uint32_t k = 0; k < len; k++) {
                    dst[(want_lo - vpg) + k] = g_page[k];
                }
            }
            pages++;
        }
        segs++;
    }

    for (int i = 0; i < USER_STACK_PGS; i++) {
        uint64_t v = USER_STACK_TOP - USER_STACK_PAGE * (i + 1);
        uint64_t phys = pmm_alloc_page();
        if (phys == 0) {
            kprintf("[elf] out of memory for stack\n");
            return -1;
        }
        page_zero(phys);
        vmm_map_user(v, phys);
        pages++;
    }

    kprintf("[elf] entry -> phys %p, stack top -> phys %p\n",
            (void *)vmm_user_phys(h->entry), (void *)vmm_user_phys(USER_STACK_TOP - 8));
    kprintf("[elf] %s: %d segs, %lu pages mapped, stack %p..%p\n",
            name, segs, (unsigned long)pages,
            (void *)(USER_STACK_TOP - USER_STACK_PAGE * USER_STACK_PGS),
            (void *)USER_STACK_TOP);

    char task[16];
    int k = 0;
    for (; name[k] && k < 15; k++) {
        task[k] = name[k];
    }
    if (k > 3) {
        task[k - 3] = 0; /* 去掉 .qe 后缀，任务名短一点 */
    }

    int t = sched_spawn_user(task, h->entry, USER_STACK_TOP);
    if (t < 0) {
        kprintf("[elf] no free task slot\n");
        return -1;
    }
    kprintf("[elf] task %d queued for %s\n", t, name);
    return t;
}
