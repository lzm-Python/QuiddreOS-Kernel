#include "k.h"
#include "io.h"

/*
 * 第十七批：ACPI 电源管理
 *
 * 只做两件事：找到 FADT 里的 PM1a 控制寄存器，写 SLP_TYPa 关机；重启走键盘
 * 控制器的 0xFE（老办法，QEMU/真机都认）。
 */

static uint64_t g_pm1a_cnt;
static uint8_t g_slp_typa;

static int sig_eq(const char *a, const char *sig, int n) {
    for (int i = 0; i < n; i++) {
        if (a[i] != sig[i]) {
            return 0;
        }
    }
    return 1;
}

/* RSDP：先在 EBDA 里找，再扫 0xE0000-0xFFFFF */
static uint64_t find_rsdp(void) {
    uint8_t *hhdm = (uint8_t *)hhdm_offset();
    uint32_t ebda = (uint32_t)(*(volatile uint16_t *)(hhdm + 0x40E) << 4);
    if (ebda >= 0xA0000) {
        ebda = 0; /* 段值异常，别去读 */
    }
    uint64_t candidates[2] = { ebda, 0xE0000ull };
    uint64_t lens[2] = { 1024, 0x20000 };
    for (int c = 0; c < 2; c++) {
        if (c == 0 && ebda == 0) {
            continue;
        }
        for (uint64_t off = 0; off + 8 < lens[c]; off += 16) {
            char *p = (char *)(hhdm + candidates[c] + off);
            if (sig_eq(p, "RSD PTR ", 8)) {
                return (uint64_t)(uintptr_t)(hhdm + candidates[c] + off);
            }
        }
    }
    return 0;
}

int acpi_init(void) {
    uint64_t rsdp = find_rsdp();
    if (!rsdp) {
        kprintf("[acpi] no RSDP\n");
        return -1;
    }
    uint8_t *r = (uint8_t *)(uintptr_t)rsdp;
    int rev = r[15];
    uint64_t rsdt = 0;
    if (rev >= 2) {
        rsdt = *(uint64_t *)(r + 24);
    } else {
        rsdt = (uint64_t)(*(uint32_t *)(r + 16));
    }
    if (!rsdt) {
        kprintf("[acpi] no RSDT/XSDT\n");
        return -1;
    }
    uint8_t *t = (uint8_t *)(rsdt + hhdm_offset());
    uint32_t len = *(uint32_t *)(t + 4);
    if (len < 36 || len > 0x10000) {
        return -1;
    }
    uint64_t fadt = 0;
    /* XSDT 的条目是 8 字节，RSDT 是 4 字节：步进必须跟着走，否则会把相邻两项拼成垃圾地址 */
    uint32_t step = (rev >= 2) ? 8 : 4;
    for (uint32_t off = 36; off + step <= len; off += step) {
        uint64_t ent = (rev >= 2) ? *(uint64_t *)(t + off) : (uint64_t)(*(uint32_t *)(t + off));
        if (!ent || ent >= 0x100000000ull) {
            continue; /* 表一定在低 4 GiB，越界的就是坏项 */
        }
        uint8_t *d = (uint8_t *)(ent + hhdm_offset());
        if (sig_eq((char *)d, "FACP", 4)) {
            fadt = ent;
            break;
        }
    }
    if (!fadt) {
        kprintf("[acpi] no FADT\n");
        return -1;
    }
    uint8_t *f = (uint8_t *)(fadt + hhdm_offset());
    g_pm1a_cnt = (uint64_t)(*(uint32_t *)(f + 64)); /* PM1a_CNT_BLK */
    g_slp_typa = *(uint8_t *)(f + 88);              /* SLP_TYPa */
    kprintf("[acpi] revision %d, PM1a_CNT %p, SLP_TYPa %d\n", rev,
            (void *)g_pm1a_cnt, (int)g_slp_typa);
    return 0;
}

int acpi_power(int poweroff) {
    if (poweroff && g_pm1a_cnt) {
        outw((uint16_t)g_pm1a_cnt, (uint16_t)((g_slp_typa << 10) | (1u << 13)));
        for (int i = 0; i < 100000; i++) {
            __asm__ volatile("pause");
        }
    }
    /* 重启：8042 的脉冲复位 */
    for (int i = 0; i < 100; i++) {
        if ((inb(0x64) & 0x02) == 0) {
            break;
        }
    }
    outb(0x64, 0xFE);
    for (int i = 0; i < 200000; i++) {
        __asm__ volatile("pause");
    }
    /* 还不行就三连击（QEMU 的 ACPI 复位端口） */
    outb(0xCF9, 0x06);
    return -1;
}

/* ---------- 第十八批：MADT（APIC 表） ---------- */

int acpi_madt(struct acpi_madt *out) {
    for (int i = 0; i < 16; i++) {
        out->irq_gsi[i] = i;
    }
    out->lapic = 0;
    out->ioapic = 0;
    out->gsi_base = 0;
    out->have_ioapic = 0;

    uint64_t rsdp = find_rsdp();
    if (!rsdp) {
        return -1;
    }
    uint8_t *r = (uint8_t *)(uintptr_t)rsdp;
    int rev = r[15];
    uint64_t rsdt = (rev >= 2) ? *(uint64_t *)(r + 24) : (uint64_t)(*(uint32_t *)(r + 16));
    if (!rsdt) {
        return -1;
    }
    uint8_t *t = (uint8_t *)(rsdt + hhdm_offset());
    uint32_t len = *(uint32_t *)(t + 4);
    if (len < 36 || len > 0x10000) {
        return -1;
    }
    uint64_t madt = 0;
    uint32_t step = (rev >= 2) ? 8 : 4;
    for (uint32_t off = 36; off + step <= len; off += step) {
        uint64_t ent = (rev >= 2) ? *(uint64_t *)(t + off) : (uint64_t)(*(uint32_t *)(t + off));
        if (!ent || ent >= 0x100000000ull) {
            continue;
        }
        uint8_t *d = (uint8_t *)(ent + hhdm_offset());
        if (sig_eq((char *)d, "APIC", 4)) {
            madt = ent;
            break;
        }
    }
    if (!madt) {
        return -1;
    }
    uint8_t *m = (uint8_t *)(madt + hhdm_offset());
    uint32_t mlen = *(uint32_t *)(m + 4);
    if (mlen < 44 || mlen > 0x10000) {
        return -1;
    }
    out->lapic = (uint64_t)(*(uint32_t *)(m + 36));

    /* 44 字节头之后是变长记录：type(1) len(1) ... */
    for (uint32_t off = 44; off + 2 <= mlen;) {
        uint8_t type = m[off];
        uint8_t rlen = m[off + 1];
        if (rlen < 2 || off + rlen > mlen) {
            break;
        }
        if (type == 1 && rlen >= 12) { /* IOAPIC */
            if (!out->have_ioapic) {
                out->ioapic = (uint64_t)(*(uint32_t *)(m + off + 4));
                out->gsi_base = *(uint32_t *)(m + off + 8);
                out->have_ioapic = 1;
            }
        } else if (type == 2 && rlen >= 10) { /* 中断源覆盖：ISA IRQ -> GSI */
            uint8_t src = m[off + 3];
            uint32_t gsi = *(uint32_t *)(m + off + 4);
            if (src < 16) {
                out->irq_gsi[src] = (int)gsi;
            }
        }
        off += rlen;
    }
    return 0;
}
