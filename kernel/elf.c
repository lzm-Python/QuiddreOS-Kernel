#include "k.h"

/*
 * QK 0.2 第五批 C：ELF64 加载器（每任务独立地址空间）
 *
 * 从 QFS 读整个文件进内核堆，为这次执行新建一张 PML4，按 PT_LOAD 一页一页
 * 分配物理页、拷数据、带 U 位映射，再在 0x2000000 下面搭三页栈，最后把任务
 * 和它自己的 CR3 一起交给调度器。任务跑在专属地址空间里，0x1000000 不再和
 * 别的程序互相踩。
 */

#define PT_LOAD     1
#define ELF_MAGIC   0x464C457Fu
#define ELFCLASS64  2
#define ELF_MACHINE 62 /* x86-64 */

#define USER_STACK_TOP  0x2000000ull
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

static void page_zero_phys(uint64_t phys) {
    uint8_t *p = (uint8_t *)(phys + hhdm_offset());
    for (int i = 0; i < 4096; i++) {
        p[i] = 0;
    }
}

/* 从一块已经在内存里的镜像装载：给内嵌的 fsd.qe 和普通程序共用 */
int elf_load_blob(const char *name, const uint8_t *blob, uint64_t size, uint64_t *pml4_out) {
    uint8_t *img = (uint8_t *)blob;
    uint64_t fsize = size;
    if (fsize < sizeof(struct elf64_ehdr)) {
        kprintf("[elf] %s: too small (%lu bytes)\n", name, (unsigned long)fsize);
        return -1;
    }

    struct elf64_ehdr *h = (struct elf64_ehdr *)img;
    if (h->magic != ELF_MAGIC || h->cls != ELFCLASS64 || h->machine != ELF_MACHINE) {
        kprintf("[elf] %s: not an ELF64 x86-64 (magic %08lx cls %u machine %u)\n",
                name, (unsigned long)h->magic, h->cls, h->machine);
        return -1;
    }
    if (h->phnum == 0 || h->phoff + (uint64_t)h->phnum * h->phentsize > fsize) {
        kprintf("[elf] %s: program headers outside the file\n", name);
        return -1;
    }

    uint64_t pml4 = vmm_new_space();
    kprintf("[elf] %s: %lu bytes, entry %p, %u phdrs, pml4 %p\n",
            name, (unsigned long)fsize, (void *)h->entry, h->phnum, (void *)pml4);

    int segs = 0;
    uint64_t pages = 0;
    for (uint32_t i = 0; i < h->phnum; i++) {
        struct elf64_phdr *p = (struct elf64_phdr *)(img + h->phoff + (uint64_t)i * h->phentsize);
        if (p->type != PT_LOAD || p->memsz == 0) {
            continue;
        }
        uint64_t vstart = p->vaddr & ~0xFFFull;
        uint64_t vend = (p->vaddr + p->memsz + 0xFFF) & ~0xFFFull;
        kprintf("[elf] seg%u: vaddr %p filesz %lu memsz %lu, %lu pages\n",
                i, (void *)p->vaddr, (unsigned long)p->filesz,
                (unsigned long)p->memsz, (unsigned long)((vend - vstart) / 4096));

        for (uint64_t vpg = vstart; vpg < vend; vpg += 4096) {
            /* 两个段可能共用同一页（.text 尾部接 .rodata 头部），已有映射就复用 */
            uint64_t phys = vmm_user_phys_at(pml4, vpg);
            if (phys == 0) {
                phys = pmm_alloc_page();
                if (phys == 0) {
                    kprintf("[elf] out of memory at %p\n", (void *)vpg);
                    kfree(img);
                    return -1;
                }
                page_zero_phys(phys);
                vmm_map_user_at(pml4, vpg, phys);
            }
            uint64_t lo = vpg > p->vaddr ? vpg : p->vaddr;
            uint64_t hi = (vpg + 4096) < (p->vaddr + p->filesz)
                              ? (vpg + 4096)
                              : (p->vaddr + p->filesz);
            if (hi > lo) {
                const uint8_t *src = img + p->offset + (lo - p->vaddr);
                uint8_t *dst = (uint8_t *)(phys + hhdm_offset());
                for (uint64_t k = 0; k < hi - lo; k++) {
                    dst[(lo - vpg) + k] = src[k];
                }
            }
            pages++;
        }
        segs++;
    }

    for (int i = 0; i < USER_STACK_PGS; i++) {
        uint64_t v = USER_STACK_TOP - 4096ull * (i + 1);
        uint64_t phys = pmm_alloc_page();
        if (phys == 0) {
            kprintf("[elf] out of memory for stack\n");
            return -1;
        }
        page_zero_phys(phys);
        vmm_map_user_at(pml4, v, phys);
        pages++;
    }
    kprintf("[elf] %s: %d segs, %lu pages, stack %p..%p\n",
            name, segs, (unsigned long)pages,
            (void *)(USER_STACK_TOP - 4096ull * USER_STACK_PGS), (void *)USER_STACK_TOP);

    char task[16];
    int k = 0;
    for (; name[k] && k < 15; k++) {
        task[k] = name[k];
    }
    if (k > 3) {
        task[k - 3] = 0;
    }

    int t = sched_spawn_user(task, h->entry, USER_STACK_TOP);
    if (t < 0) {
        kprintf("[elf] no free task slot\n");
        return -1;
    }
    sched_set_cr3(t, pml4);
    if (pml4_out) {
        *pml4_out = pml4;
    }
    kprintf("[elf] task %d queued for %s, cr3 %p\n", t, name, (void *)pml4);
    return t;
}

/* 从文件系统里取镜像再装（走文件服务） */
int elf_load(const char *name, uint64_t *pml4_out) {
    struct qfs_entry *e = qfs_find(name);
    if (!e) {
        kprintf("[elf] no such file: %s\n", name);
        return -1;
    }
    uint8_t *img = (uint8_t *)kmalloc(e->size);
    if (!img) {
        kprintf("[elf] %s: no heap for %lu bytes\n", name, (unsigned long)e->size);
        return -1;
    }
    int got = qfs_read_range(e, 0, img, e->size);
    if (got != (int)e->size) {
        kprintf("[elf] %s: short read (%d of %lu)\n", name, got, (unsigned long)e->size);
        kfree(img);
        return -1;
    }
    int rc = elf_load_blob(name, img, e->size, pml4_out);
    kfree(img);
    return rc;
}

int elf_run(const char *name) {
    return elf_load(name, 0);
}
