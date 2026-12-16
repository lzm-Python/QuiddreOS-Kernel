#include "k.h"
#include "io.h"
#include <limine.h>

volatile uint64_t limine_base_revision[3] = LIMINE_BASE_REVISION(3);

static volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST_ID,
    .revision = 0,
};

static char g_line[128];
static int g_len;
static int g_echo;

static int str_eq(const char *a, const char *b);

static void banner(void) {
    kprintf("\n");
    kprintf("==============================================\n");
    kprintf("  Quiddre Kernel " QK_VERSION " (" QK_CODENAME ")\n");
    kprintf("  microkernel bring-up image\n");
    kprintf("==============================================\n\n");
}

static void cmd_info(void) {
    kprintf("kernel      : QK " QK_VERSION " " QK_CODENAME "\n");
    kprintf("arch        : x86_64, long mode\n");
    kprintf("hhdm offset : %p\n", (void *)(hhdm_request.response ? hhdm_request.response->offset : 0));
    kprintf("pmm         : %lu pages total, %lu free (%lu MiB free)\n",
            pmm_total_pages(), pmm_free_pages(), pmm_free_pages() * 4096 / 1024 / 1024);
    kprintf("ticks       : %lu at %lu Hz\n", timer_ticks(), 1000UL);
    kprintf("framebuffer : %d\n", fb_ready());
}

static int str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static void exec_line(void) {
    g_line[g_len] = 0;
    kprintf("\n");
    if (g_len > 0) {
        if (str_eq(g_line, "help")) {
            kprintf("commands: help  info  clear  halt  fault\n");
        } else if (str_eq(g_line, "info")) {
            cmd_info();
        } else if (str_eq(g_line, "clear")) {
            fb_clear();
        } else if (str_eq(g_line, "halt")) {
            kprintf("halt requested, stopping cpu\n");
            panic("halted by user");
        } else if (str_eq(g_line, "fault")) {
            kprintf("deliberate page fault in 3.. 2.. 1..\n");
            volatile uint64_t *bad = (volatile uint64_t *)0xdead0000ULL;
            (void)*bad;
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
    (void)g_echo;
}

void kmain(void) {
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

    kprintf("[boot] gdt\n");
    gdt_init();
    kprintf("[boot] idt + pic\n");
    idt_init();
    kprintf("[boot] physical memory\n");
    pmm_init();
    kprintf("[boot] timer + keyboard\n");
    timer_init();
    keyboard_init();

    kprintf("\n[boot] interrupts on\n");
    cpu_sti();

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
