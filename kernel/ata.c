#include "k.h"
#include "io.h"

/*
 * QK 0.2 第四批 A：ATA PIO 块设备
 *
 * 只做 primary master、LBA28、扇区读。不写盘：这一批的目标是"能把磁盘上的
 * 文件读进内核"，写回留给第五批（真要做文件写入时再处理 flush 和缓存）。
 *
 * 端口：0x1F0..0x1F7 命令块，0x3F6 控制块，中断关着轮询 DRQ。
 */

#define ATA_DATA   0x1F0
#define ATA_ERROR  0x1F1
#define ATA_SECCNT 0x1F2
#define ATA_LBA0   0x1F3
#define ATA_LBA1   0x1F4
#define ATA_LBA2   0x1F5
#define ATA_DRIVE  0x1F6
#define ATA_STATUS 0x1F7
#define ATA_CMD    0x1F7
#define ATA_CTRL   0x3F6

#define ST_ERR 0x01
#define ST_DRQ 0x08
#define ST_DF  0x20
#define ST_BSY 0x80

static int g_present;
static char g_model[41];
static uint32_t g_sectors;
static uint8_t g_sec[512] __attribute__((aligned(16)));

static inline uint16_t inw(uint16_t port) {
    uint16_t r;
    __asm__ volatile("inw %1, %0" : "=a"(r) : "Nd"(port));
    return r;
}

static void delay400(void) {
    for (int i = 0; i < 4; i++) {
        (void)inb(ATA_CTRL);
    }
}

/* 等 BSY 落下并且 (status & mask) == want；返回 0 表示达成 */
static int wait_status(uint8_t mask, uint8_t want, uint32_t spins) {
    for (uint32_t i = 0; i < spins; i++) {
        uint8_t s = inb(ATA_STATUS);
        if (s == 0xFF) {
            return -1; /* 总线浮空：这个位置没有设备 */
        }
        if ((s & ST_BSY) == 0) {
            if (s & (ST_ERR | ST_DF)) {
                return -2;
            }
            if ((s & mask) == want) {
                return 0;
            }
        }
    }
    return -3;
}

static void read_identify(void) {
    for (int i = 0; i < 256; i++) {
        uint16_t w = inw(ATA_DATA);
        g_sec[i * 2] = (uint8_t)(w & 0xFF);
        g_sec[i * 2 + 1] = (uint8_t)(w >> 8);
    }
    /* word 27..46 是型号，两个字节是一对反的 */
    for (int i = 0; i < 20; i++) {
        g_model[i * 2] = (char)g_sec[54 + i * 2 + 1];
        g_model[i * 2 + 1] = (char)g_sec[54 + i * 2];
    }
    g_model[40] = 0;
    for (int i = 39; i >= 0 && g_model[i] == ' '; i--) {
        g_model[i] = 0;
    }
    uint32_t lo = (uint32_t)g_sec[120] | ((uint32_t)g_sec[121] << 8) |
                  ((uint32_t)g_sec[122] << 16) | ((uint32_t)g_sec[123] << 24);
    uint32_t hi = (uint32_t)g_sec[124] | ((uint32_t)g_sec[125] << 8) |
                  ((uint32_t)g_sec[126] << 16) | ((uint32_t)g_sec[127] << 24);
    if (hi != 0) {
        g_sectors = hi; /* 有 LBA48 就取高 32 位里的容量，LBA28 只用到 2 TiB 以内 */
    } else {
        g_sectors = lo;
    }
}

int ata_init(void) {
    g_present = 0;
    g_sectors = 0;
    g_model[0] = 0;

    outb(ATA_DRIVE, 0xA0);
    delay400();
    outb(ATA_SECCNT, 0);
    outb(ATA_LBA0, 0);
    outb(ATA_LBA1, 0);
    outb(ATA_LBA2, 0);
    outb(ATA_CMD, 0xEC); /* IDENTIFY */
    delay400();

    if (inb(ATA_STATUS) == 0) {
        return 0; /* 主盘位置空着 */
    }
    if (wait_status(0, 0, 200000) < 0) {
        return 0;
    }
    /* 不是 ATA 设备时 LBA1/LBA2 非零（SATA 规范里的 ABORT 标记） */
    if (inb(ATA_LBA1) != 0 || inb(ATA_LBA2) != 0) {
        return 0;
    }
    if (wait_status(ST_DRQ, ST_DRQ, 200000) < 0) {
        return 0;
    }
    read_identify();
    g_present = 1;
    return 1;
}

int ata_present(void)   { return g_present; }
uint32_t ata_sectors(void) { return g_sectors; }
const char *ata_model(void) { return g_model; }

/* 读一个扇区到 g_sec，成功返回 0 */
static int ata_read512(uint32_t lba) {
    if (!g_present) {
        return -1;
    }
    if (wait_status(0, 0, 200000) < 0) {
        return -2;
    }
    outb(ATA_DRIVE, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    delay400();
    outb(ATA_SECCNT, 1);
    outb(ATA_LBA0, (uint8_t)(lba & 0xFF));
    outb(ATA_LBA1, (uint8_t)((lba >> 8) & 0xFF));
    outb(ATA_LBA2, (uint8_t)((lba >> 16) & 0xFF));
    outb(ATA_CMD, 0x20); /* READ SECTORS */
    if (wait_status(ST_DRQ, ST_DRQ, 200000) < 0) {
        return -3;
    }
    for (int i = 0; i < 256; i++) {
        uint16_t w = inw(ATA_DATA);
        g_sec[i * 2] = (uint8_t)(w & 0xFF);
        g_sec[i * 2 + 1] = (uint8_t)(w >> 8);
    }
    return 0;
}

/* 写一个扇区：g_sec 作源缓冲，成功后数据在盘上 */
static int ata_write512(uint32_t lba) {
    if (!g_present) {
        return -1;
    }
    if (wait_status(0, 0, 200000) < 0) {
        return -2;
    }
    outb(ATA_DRIVE, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    delay400();
    outb(ATA_SECCNT, 1);
    outb(ATA_LBA0, (uint8_t)(lba & 0xFF));
    outb(ATA_LBA1, (uint8_t)((lba >> 8) & 0xFF));
    outb(ATA_LBA2, (uint8_t)((lba >> 16) & 0xFF));
    outb(ATA_CMD, 0x30); /* WRITE SECTORS */
    if (wait_status(ST_DRQ, ST_DRQ, 200000) < 0) {
        return -3;
    }
    for (int i = 0; i < 256; i++) {
        uint16_t w = (uint16_t)(g_sec[i * 2] | (g_sec[i * 2 + 1] << 8));
        outw(ATA_DATA, w);
    }
    /* 等设备收完这一扇区，别把下一条命令插进 PIO 周期里 */
    if (wait_status(0, 0, 200000) < 0) {
        return -4;
    }
    return 0;
}

int ata_write(uint32_t lba, uint32_t count, const void *src) {
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0; i < count; i++) {
        for (int k = 0; k < 512; k++) {
            g_sec[k] = s[i * 512 + k];
        }
        int rc = ata_write512(lba + i);
        if (rc < 0) {
            return rc;
        }
    }
    return 0;
}

int ata_flush(void) {
    if (!g_present) {
        return -1;
    }
    if (wait_status(0, 0, 200000) < 0) {
        return -2;
    }
    outb(ATA_DRIVE, 0xE0);
    outb(ATA_CMD, 0xE7); /* FLUSH CACHE */
    if (wait_status(0, 0, 2000000) < 0) {
        return -3;
    }
    return 0;
}

/* 从 lba 起读 count 个扇区到 out（必须是 512 的整数倍缓冲） */
int ata_read(uint32_t lba, uint32_t count, void *out) {
    uint8_t *dst = (uint8_t *)out;
    for (uint32_t i = 0; i < count; i++) {
        int rc = ata_read512(lba + i);
        if (rc < 0) {
            return rc;
        }
        for (int k = 0; k < 512; k++) {
            dst[i * 512 + k] = g_sec[k];
        }
    }
    return 0;
}
