#include "k.h"
#include "io.h"

/* 第十七批：PCI 枚举（配置空间 0xCF8/0xCFC，只读） */

static uint32_t cfg_read(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off) {
    uint32_t addr = 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)slot << 11) |
                    ((uint32_t)func << 8) | (off & 0xFC);
    outl(0xCF8, addr);
    return inl(0xCFC);
}

static int append(char *buf, int max, int n, const char *s) {
    for (int i = 0; s[i] && n < max - 1; i++) {
        buf[n++] = s[i];
    }
    buf[n] = 0;
    return n;
}

static int append_num(char *buf, int max, int n, uint32_t v, int digits) {
    static const char hex[] = "0123456789abcdef";
    for (int d = digits - 1; d >= 0; d--) {
        if (n >= max - 1) {
            break;
        }
        buf[n++] = hex[(v >> (d * 4)) & 0xF];
    }
    buf[n] = 0;
    return n;
}

int pci_scan(char *buf, int max) {
    int n = 0;
    int found = 0;
    buf[0] = 0;
    for (int bus = 0; bus < 8 && n < max - 80; bus++) {
        for (int slot = 0; slot < 32; slot++) {
            for (int func = 0; func < 8; func++) {
                uint32_t v = cfg_read((uint8_t)bus, (uint8_t)slot, (uint8_t)func, 0);
                uint16_t vendor = (uint16_t)(v & 0xFFFF);
                if (vendor == 0xFFFF) {
                    if (func == 0) {
                        break;
                    }
                    continue;
                }
                uint32_t cls = cfg_read((uint8_t)bus, (uint8_t)slot, (uint8_t)func, 8);
                n = append(buf, max, n, "PCI ");
                n = append_num(buf, max, n, (uint32_t)bus, 2);
                n = append(buf, max, n, ":");
                n = append_num(buf, max, n, (uint32_t)slot, 2);
                n = append(buf, max, n, ".");
                n = append_num(buf, max, n, (uint32_t)func, 1);
                n = append(buf, max, n, " ");
                n = append_num(buf, max, n, vendor, 4);
                n = append(buf, max, n, ":");
                n = append_num(buf, max, n, (v >> 16) & 0xFFFF, 4);
                n = append(buf, max, n, " class ");
                n = append_num(buf, max, n, (cls >> 24) & 0xFF, 2);
                n = append_num(buf, max, n, (cls >> 16) & 0xFF, 2);
                n = append(buf, max, n, "\n");
                found++;
                if (func == 0 && ((cfg_read((uint8_t)bus, (uint8_t)slot, 0, 0x0C) >> 16) & 0x80) == 0) {
                    break; /* 不是多功能设备 */
                }
            }
        }
    }
    return n;
}
