#include "k.h"
#include "io.h"

struct gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t base_mid;
    uint8_t access;
    uint8_t granularity;
    uint8_t base_high;
} __attribute__((packed));

struct gdt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static struct gdt_entry g_gdt[3];
static struct gdt_ptr g_gdtr;

extern void gdt_load(void *gdtr);

static void set_entry(int i, uint8_t access, uint8_t gran) {
    g_gdt[i].limit_low = 0xFFFF;
    g_gdt[i].base_low = 0;
    g_gdt[i].base_mid = 0;
    g_gdt[i].access = access;
    g_gdt[i].granularity = gran;
    g_gdt[i].base_high = 0;
}

void gdt_init(void) {
    set_entry(0, 0x00, 0x00); /* null */
    set_entry(1, 0x9A, 0xAF); /* ring0 code, 64-bit, 4K granularity */
    set_entry(2, 0x92, 0xCF); /* ring0 data */
    g_gdtr.limit = sizeof(g_gdt) - 1;
    g_gdtr.base = (uint64_t)&g_gdt[0];
    gdt_load(&g_gdtr);
}
