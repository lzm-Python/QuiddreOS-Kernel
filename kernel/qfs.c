#include "k.h"

/*
 * QK 0.2 第四批 B：QFS —— 我们自己的文件系统
 *
 * 刻意做得小，但格式是定死的，主机侧的 mkfs 工具（tools/mkfs_qfs.py）照着这份
 * 结构体写，两边必须逐字节一致：
 *
 *   扇区 0            超级块（512 B）
 *   扇区 1..16        文件表，128 项 × 64 B = 8192 B
 *   扇区 64 起        文件数据，每个文件一段连续扇区
 *
 * 没有间接块、没有空闲位图、不能删除——第四批只要求"能读"。
 *
 * 后端有两个：ATA 真盘（if=ide）和 limine 模块（整盘镜像由引导器读进内存）。
 * 后者让 ISO 自带文件系统，用户拿 ISO 直接开虚拟机也能有文件可跑。
 */

struct qfs_super {
    uint32_t magic;
    uint32_t version;
    uint32_t block_size;
    uint32_t file_count;
    uint32_t table_sector;
    uint32_t data_sector;
    uint32_t total_sectors;
    uint32_t reserved[3];
};

#define QFS_MAGIC      0x31534651u /* "QFS1" */
#define QFS_TABLE_SEC  1
#define QFS_TABLE_LEN  16 /* 扇区数，正好 128 项 */
#define QFS_MAX_FILES  128
#define QFS_DATA_SEC   64

static struct qfs_super g_sb;
static struct qfs_entry g_table[QFS_MAX_FILES];
static int g_backend;
static const uint8_t *g_mem;
static uint64_t g_mem_len;
static uint8_t g_bounce[512] __attribute__((aligned(16)));

static int super_ok(const struct qfs_super *s) {
    return s->magic == QFS_MAGIC && s->version == 1 && s->block_size == 512 &&
           s->table_sector == QFS_TABLE_SEC && s->data_sector == QFS_DATA_SEC &&
           s->file_count <= QFS_MAX_FILES;
}

static void load_table_from(const uint8_t *src) {
    const uint8_t *p = src;
    for (int i = 0; i < QFS_MAX_FILES; i++) {
        for (int k = 0; k < 64; k++) {
            ((uint8_t *)&g_table[i])[k] = p[i * 64 + k];
        }
    }
}

/* 后端 1：ATA 真盘 */
int qfs_mount_ata(void) {
    if (!ata_present()) {
        return -1;
    }
    if (ata_read(0, 1, &g_sb) != 0) {
        return -2;
    }
    if (!super_ok(&g_sb)) {
        return -3;
    }
    if (ata_read(QFS_TABLE_SEC, QFS_TABLE_LEN, g_table) != 0) {
        return -4;
    }
    g_backend = QFS_ATA;
    return 0;
}

/* 后端 2：limine 模块，整盘镜像已经在内存里 */
int qfs_mount_mem(const void *addr, uint64_t len) {
    g_mem = (const uint8_t *)addr;
    g_mem_len = len;
    if (len < 512) {
        return -1;
    }
    for (unsigned i = 0; i < sizeof(g_sb); i++) {
        ((uint8_t *)&g_sb)[i] = g_mem[i];
    }
    if (!super_ok(&g_sb)) {
        return -2;
    }
    if (len < (uint64_t)(1 + QFS_TABLE_LEN) * 512) {
        return -3;
    }
    load_table_from(g_mem + (uint64_t)QFS_TABLE_SEC * 512);
    g_backend = QFS_MEM;
    return 0;
}

int qfs_mounted(void) { return g_backend != QFS_NONE; }
int qfs_backend(void) { return g_backend; }
uint32_t qfs_files(void) { return g_sb.file_count; }
uint32_t qfs_total_sectors(void) { return g_sb.total_sectors; }

struct qfs_entry *qfs_at(int i) {
    if (i < 0 || i >= QFS_MAX_FILES) {
        return 0;
    }
    if (g_table[i].name[0] == 0) {
        return 0;
    }
    return &g_table[i];
}

static int name_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

struct qfs_entry *qfs_find(const char *name) {
    for (int i = 0; i < QFS_MAX_FILES; i++) {
        if (g_table[i].name[0] && name_eq(g_table[i].name, name)) {
            return &g_table[i];
        }
    }
    return 0;
}

/* 从文件 off 处读 len 字节；返回实际读到的字节数，负数表示失败 */
int qfs_read_range(struct qfs_entry *e, uint32_t off, void *buf, uint32_t len) {
    if (!e || !g_backend) {
        return -1;
    }
    if (off >= e->size) {
        return 0;
    }
    if (off + len > e->size) {
        len = e->size - off;
    }
    uint8_t *dst = (uint8_t *)buf;

    if (g_backend == QFS_MEM) {
        uint64_t base = (uint64_t)e->start * 512 + off;
        if (base + len > g_mem_len) {
            return -2;
        }
        for (uint32_t i = 0; i < len; i++) {
            dst[i] = g_mem[base + i];
        }
        return (int)len;
    }

    uint32_t done = 0;
    while (done < len) {
        uint32_t pos = off + done;
        uint32_t sec = e->start + pos / 512;
        uint32_t in_sec = pos % 512;
        uint32_t chunk = 512 - in_sec;
        if (chunk > len - done) {
            chunk = len - done;
        }
        if (ata_read(sec, 1, g_bounce) != 0) {
            return -3;
        }
        for (uint32_t i = 0; i < chunk; i++) {
            dst[done + i] = g_bounce[in_sec + i];
        }
        done += chunk;
    }
    return (int)done;
}
