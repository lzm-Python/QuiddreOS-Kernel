#include "k.h"
#include "io.h"
#include <limine.h>

volatile uint64_t limine_base_revision[3] = LIMINE_BASE_REVISION(3);

static volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST_ID,
    .revision = 0,
};

/* 第四批：整盘 qfs.img 作为模块被引导器读进内存，ISO 因此自带文件系统 */
static volatile struct limine_module_request module_request = {
    .id = LIMINE_MODULE_REQUEST_ID,
    .revision = 0,
};

static char g_line[128];
static int g_len;

static void cmd_tasks(void);
static char *arg_of(char *line);

static void fs_boot(void) {
    if (ata_init()) {
        kprintf("[boot] ata  : %s, %lu MiB, lba28 read\n", ata_model(),
                (unsigned long)(ata_sectors() * 512 / 1024 / 1024));
    } else {
        kprintf("[boot] ata  : primary master empty\n");
    }
    int rc = qfs_mount_ata();
    if (rc == 0) {
        kprintf("[boot] qfs  : mounted from ata, %lu files\n",
                (unsigned long)qfs_files());
        return;
    }
    if (ata_present()) {
        kprintf("[boot] qfs  : ata present but not qfs (rc %d)\n", rc);
    }
    if (module_request.response && module_request.response->module_count > 0) {
        struct limine_file *f = module_request.response->modules[0];
        int r = qfs_mount_mem(f->address, f->size);
        if (r == 0) {
            kprintf("[boot] qfs  : mounted from module %s (%lu KiB), %lu files\n",
                    f->path ? f->path : "?", (unsigned long)(f->size / 1024),
                    (unsigned long)qfs_files());
        } else {
            kprintf("[boot] qfs  : module present but bad image (rc %d)\n", r);
        }
    } else {
        kprintf("[boot] qfs  : no module, filesystem unavailable\n");
    }
}

uint64_t hhdm_offset(void) {
    return hhdm_request.response ? hhdm_request.response->offset : 0;
}

static void banner(void) {
    kprintf("\n");
    kprintf("==============================================\n");
    kprintf("  Quiddre Kernel " QK_VERSION " (" QK_CODENAME ")\n");
    kprintf("  own page tables, own TSS, own desktop\n");
    kprintf("==============================================\n\n");
}

static void cmd_info(void) {
    kprintf("kernel      : QK " QK_VERSION " " QK_CODENAME "\n");
    kprintf("arch        : x86_64, long mode, ring0 threads + ring3 tasks\n");
    kprintf("user map    : 0x400000 code, 0x3ff000 stack, int 0x80 syscalls\n");
    kprintf("sched       : %lu tasks, %lu switches\n", sched_count(), sched_switches());
    kprintf("hhdm offset : %p\n", (void *)hhdm_offset());
    kprintf("cr3         : %p (ours, not the bootloader's)\n", (void *)read_cr3());
    kprintf("hhdm covers : %lu MiB at %p\n",
            vmm_limit() / 1024 / 1024, (void *)hhdm_offset());
    kprintf("kernel map  : %p -> %p, %lu KiB\n",
            (void *)vmm_kvirt(), (void *)vmm_kphys(), vmm_klen() / 1024);
    kprintf("pt pages    : %lu\n", vmm_tables());
    kprintf("heap        : %lu KiB used of %lu KiB mapped at %p\n",
            (unsigned long)(heap_used() / 1024), (unsigned long)(heap_mapped() / 1024),
            (void *)VMM_HEAP_BASE);
    kprintf("pmm         : %lu pages total, %lu free (%lu MiB free)\n",
            pmm_total_pages(), pmm_free_pages(), pmm_free_pages() * 4096 / 1024 / 1024);
    kprintf("tss         : %p  rsp0 %p  ist1 %p\n",
            (void *)gdt_tss_base(), (void *)gdt_rsp0(), (void *)gdt_ist1());
    kprintf("ticks       : %lu at %lu Hz\n", timer_ticks(), 1000UL);
    kprintf("framebuffer : %d  gfx %d  %lux%lu\n",
            fb_ready(), gfx_ready(), gfx_width(), gfx_height());
}

static void cmd_vmm(void) {
    kprintf("cr3        : %p\n", (void *)read_cr3());
    kprintf("pml4       : %p\n", (void *)vmm_pml4());
    kprintf("hhdm base  : %p  covers %lu GiB\n",
            (void *)hhdm_offset(), vmm_limit() / (1UL << 30));
    kprintf("kernel     : virt %p phys %p len %lu KiB\n",
            (void *)vmm_kvirt(), (void *)vmm_kphys(), vmm_klen() / 1024);
    kprintf("page tables: %lu pages (%lu KiB)\n", vmm_tables(), vmm_tables() * 4);
    kprintf("probe 0x1000 %s\n", vmm_mapped(0x1000) ? "MAPPED (bad)" : "unmapped");
    kprintf("probe 0x100000 %s\n", vmm_mapped(0x100000) ? "MAPPED (bad)" : "unmapped");
    kprintf("probe kernel %s\n", vmm_mapped(0xffffffff80000000ULL) ? "mapped" : "MISSING (fatal)");
    kprintf("probe hhdm+0 %s\n", vmm_mapped(hhdm_offset()) ? "mapped" : "MISSING (fatal)");
}

static char *arg_of(char *line) {
    while (*line && *line != ' ') {
        line++;
    }
    while (*line == ' ') {
        line++;
    }
    return *line ? line : 0;
}

static void cmd_disk(void) {
    if (ata_present()) {
        kprintf("ata  : %s, %lu sectors (%lu MiB), lba28 read only\n", ata_model(),
                (unsigned long)ata_sectors(),
                (unsigned long)(ata_sectors() * 512 / 1024 / 1024));
    } else {
        kprintf("ata  : primary master empty\n");
    }
    if (qfs_mounted()) {
        kprintf("qfs  : %s, %lu files, %lu KiB\n",
                qfs_backend() == QFS_ATA ? "ata disk" : "limine module",
                (unsigned long)qfs_files(),
                (unsigned long)(qfs_total_sectors() * 512 / 1024));
    } else {
        kprintf("qfs  : not mounted\n");
    }
}

static void cmd_ls(void) {
    if (!qfs_mounted()) {
        kprintf("ls: no filesystem mounted\n");
        return;
    }
    for (int i = 0; i < 128; i++) {
        struct qfs_entry *e = qfs_at(i);
        if (!e) {
            continue;
        }
        kprintf("%-32s %lu B\n", e->name, (unsigned long)e->size);
    }
}

static void cmd_cat(const char *name) {
    struct qfs_entry *e = qfs_find(name);
    if (!e) {
        kprintf("cat: no such file: %s\n", name);
        return;
    }
    static uint8_t buf[4096];
    int n = qfs_read_range(e, 0, buf, sizeof(buf));
    if (n < 0) {
        kprintf("cat: read error %d\n", n);
        return;
    }
    for (int i = 0; i < n; i++) {
        kputc((char)buf[i]);
    }
    if (n == 0 || buf[n - 1] != '\n') {
        kputc('\n');
    }
}

/* 按词比较，"cat FILE" 也能命中 cat 分支 */
static int word_eq(const char *line, const char *w) {
    while (*w && *line == *w) {
        line++;
        w++;
    }
    return *w == 0 && (*line == 0 || *line == ' ');
}

static void exec_line(void) {
    g_line[g_len] = 0;
    kprintf("\n");
    if (g_len > 0) {
        char *arg = arg_of(g_line);
        if (word_eq(g_line, "help")) {
            kprintf("help  info  vmm  probe  ist  tasks  disk  ls  cat  run  user  userbad  clear  halt\n");
            kprintf("  disk      ata drive + qfs state\n");
            kprintf("  ls        list files in qfs root\n");
            kprintf("  cat FILE  dump a file (up to 4 KiB)\n");
            kprintf("  run FILE  load ELF64 from qfs and run it at ring3\n");
            kprintf("  user      built-in ring3 program, prints via syscall, exits\n");
            kprintf("  userbad   same, but starts with cli: CPL3 must fault and get killed\n");
            kprintf("  tasks     task list with states\n");
            kprintf("  vmm       dump our page tables\n");
            kprintf("  probe     read address 0x1000, expect page fault (identity map gone)\n");
            kprintf("  ist       break the stack and raise #BP, expect double fault on IST\n");
        } else if (word_eq(g_line, "info")) {
            cmd_info();
        } else if (word_eq(g_line, "disk")) {
            cmd_disk();
        } else if (word_eq(g_line, "ls")) {
            cmd_ls();
        } else if (word_eq(g_line, "cat")) {
            if (!arg) {
                kprintf("usage: cat FILE\n");
            } else {
                cmd_cat(arg);
            }
        } else if (word_eq(g_line, "run")) {
            if (!arg) {
                kprintf("usage: run FILE\n");
            } else if (!qfs_mounted()) {
                kprintf("run: no filesystem mounted\n");
            } else {
                elf_run(arg);
            }
        } else if (word_eq(g_line, "vmm")) {
            cmd_vmm();
        } else if (word_eq(g_line, "tasks")) {
            cmd_tasks();
        } else if (word_eq(g_line, "user")) {
            proc_run_user(0);
        } else if (word_eq(g_line, "userbad")) {
            proc_run_user(1);
        } else if (word_eq(g_line, "clear")) {
            fb_clear();
        } else if (word_eq(g_line, "halt")) {
            kprintf("halt requested, stopping cpu\n");
            panic("halted by user");
        } else if (word_eq(g_line, "fault")) {
            kprintf("deliberate page fault in 3.. 2.. 1..\n");
            volatile uint64_t *bad = (volatile uint64_t *)0xdead0000ULL;
            (void)*bad;
        } else if (word_eq(g_line, "probe")) {
            kprintf("reading 0x1000 through a tree with no identity map...\n");
            volatile uint64_t *zero = (volatile uint64_t *)0x1000ULL;
            kprintf("value %lx  <- if you see this, the identity map still exists\n", *zero);
        } else if (word_eq(g_line, "ist")) {
            kprintf("breaking rsp and raising breakpoint, expecting double fault...\n");
            dfault_trip(0xdead0000ULL);
        } else {
            kprintf("unknown command: %s (try help)\n", g_line);
        }
    }
    g_len = 0;
    kprintf("qk> ");
}

static void shell_poll(void) {
    int c;
    while ((c = keyboard_getchar()) >= 0) {
        if (c == '\n') {
            exec_line();
        } else if (c == '\b') {
            if (g_len > 0) {
                g_len--;
                kputc('\b');
            }
        } else if (c >= 32 && c < 127) {
            if (g_len < (int)sizeof(g_line) - 1) {
                g_line[g_len++] = (char)c;
                kputc((char)c);
            }
        }
    }
}

static void cmd_tasks(void) {
    kprintf("id  name        state\n");
    for (int i = 0; i < 8; i++) {
        if (sched_state(i) == 0) {
            continue;
        }
        kprintf("%u   %s    %s%s\n", (unsigned)i, sched_name(i),
                sched_state_name(sched_state(i)),
                i == sched_current() ? "  *" : "");
    }
}

/* 没有帧缓冲时的退路：纯文字 shell */
static void text_shell(void) {
    kprintf("qk> ");
    uint64_t last = 0;
    for (;;) {
        cpu_halt();
        uint64_t t = timer_ticks();
        if (t - last >= 5000) {
            last = t;
            if (g_len == 0) {
                kprintf("\n[tick %lu] alive, %lu MiB free\n", t, pmm_free_pages() * 4096 / 1024 / 1024);
                kprintf("qk> ");
            }
        }
        shell_poll();
    }
}

/* 开机 1.2 秒后放一个 ring3 任务进去，桌面一打开就有用户态程序在跑 */
static void demo_task(void) {
    sched_sleep(1200);
    proc_spawn_user("ring3", 0);
    for (;;) {
        sched_sleep(5000);
    }
}

void kmain_main(void) {
    serial_init();
    serial_write("\n[QK] serial console up, 115200 8N1\n");

    if (!LIMINE_BASE_REVISION_SUPPORTED(limine_base_revision)) {
        serial_write("[QK] unsupported limine base revision\n");
        for (;;) {
            cpu_halt();
        }
    }

    fb_init();
    banner();

    kprintf("[boot] physical memory\n");
    pmm_init();
    kprintf("[boot] gdt + tss\n");
    gdt_init();
    kprintf("[boot] idt + pic (ist wired)\n");
    idt_init();
    kprintf("[boot] own page tables, switching cr3\n");
    vmm_init();
    kprintf("[boot] page tables live, cr3=%p\n", (void *)read_cr3());
    heap_init();
    kprintf("[boot] kernel heap at %p, %lu KiB mapped\n",
            (void *)VMM_HEAP_BASE, (unsigned long)(heap_mapped() / 1024));
    kprintf("[boot] timer + keyboard\n");
    timer_init();
    keyboard_init();
    fs_boot();
    kfile_init();
    pipe_init();
    shm_init();

    kprintf("\n[boot] interrupts on\n");
    cpu_sti();

    if (!fb_ready()) {
        kprintf("[boot] no framebuffer, text shell fallback\n");
        text_shell();
    }

    kprintf("[boot] scheduler online\n");
    sched_boot();

    gui_init();
    kprintf("[boot] desktop up %lux%lu, drawn by the kernel itself\n",
            gfx_width(), gfx_height());
    kprintf("[boot] ps/2 mouse on irq12\n");
    mouse_init();

    kprintf("[boot] spawning gui task\n");
    if (sched_spawn("gui", gui_task) < 0) {
        panic("cannot spawn gui task");
    }
    sched_spawn("demo", demo_task);

    kprintf("[boot] %lu tasks ready, yielding to scheduler\n", sched_count());
    sched_yield();

    /* 这条执行流从此就是 0 号任务：只在没人可跑的时候被唤醒 */
    for (;;) {
        sched_sleep(200);
    }
}
