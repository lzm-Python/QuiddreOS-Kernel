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

/* ------------------------- 第五批：写路径 -------------------------
 * 没有空闲位图：表本身就能推出占用（每个文件一段连续扇区），分配时把表按
 * start 排序扫空隙，第一次够大就落。扇区数最多几百个，这点开销比维护位图
 * 再加一层一致性检查划算得多。
 */

static uint32_t sec_of(const struct qfs_entry *e) {
    return (e->size + 511) / 512;
}

static int tbl_write_ata(void) {
    static uint8_t buf[QFS_TABLE_LEN * 512] __attribute__((aligned(16)));
    for (int i = 0; i < QFS_MAX_FILES; i++) {
        const uint8_t *src = (const uint8_t *)&g_table[i];
        for (int k = 0; k < 64; k++) {
            buf[i * 64 + k] = src[k];
        }
    }
    if (ata_write(QFS_TABLE_SEC, QFS_TABLE_LEN, buf) != 0) {
        return -1;
    }
    if (ata_write(0, 1, &g_sb) != 0) {
        return -2;
    }
    ata_flush();
    return 0;
}

int qfs_sync(void) {
    if (g_backend != QFS_ATA) {
        return -1; /* 内存后端是只读的 ISO 模块 */
    }
    g_sb.file_count = 0;
    for (int i = 0; i < QFS_MAX_FILES; i++) {
        if (g_table[i].name[0]) {
            g_sb.file_count++;
        }
    }
    return tbl_write_ata();
}

/* 在 [QFS_DATA_SEC, total) 里找 need 个连续空闲扇区；skip 指向即将被替换的
 * 那一项（它的旧区间算空闲），传 0 表示纯新增。 */
static int find_free_run(uint32_t need, struct qfs_entry *skip, uint32_t *out) {
    uint32_t total = g_sb.total_sectors;
    uint32_t cursor = QFS_DATA_SEC;
    if (need == 0) {
        need = 1;
    }
    for (;;) {
        /* 找一个起点不比 cursor 小的已占用区间 */
        uint32_t best = 0;
        uint32_t best_end = 0xFFFFFFFFu;
        for (int i = 0; i < QFS_MAX_FILES; i++) {
            struct qfs_entry *e = &g_table[i];
            if (!e->name[0] || e == skip || e->size == 0) {
                continue;
            }
            if (e->start >= cursor && e->start < best_end) {
                best = e->start;
                best_end = e->start;
            }
        }
        if (best_end == 0xFFFFFFFFu) {
            if (cursor + need <= total) {
                *out = cursor;
                return 0;
            }
            return -1;
        }
        if (best > cursor && best - cursor >= need) {
            *out = cursor;
            return 0;
        }
        /* 跳过这个区间 */
        for (int i = 0; i < QFS_MAX_FILES; i++) {
            struct qfs_entry *e = &g_table[i];
            if (!e->name[0] || e == skip || e->size == 0) {
                continue;
            }
            if (e->start == best) {
                uint32_t end = e->start + sec_of(e);
                if (end > cursor) {
                    cursor = end;
                }
            }
        }
    }
}

static struct qfs_entry *slot_for(const char *name) {
    struct qfs_entry *e = qfs_find(name);
    if (e) {
        return e;
    }
    for (int i = 0; i < QFS_MAX_FILES; i++) {
        if (!g_table[i].name[0]) {
            return &g_table[i];
        }
    }
    return 0;
}

static void entry_set_name(struct qfs_entry *e, const char *name) {
    int i = 0;
    for (; name[i] && i < 39; i++) {
        e->name[i] = name[i];
    }
    e->name[i] = 0;
    for (i = i + 1; i < 40; i++) {
        e->name[i] = 0;
    }
}

/* 写整个文件（覆盖同名）。返回 0 成功。 */
int qfs_write_file(const char *name, const void *data, uint32_t len, uint32_t flags) {
    if (g_backend != QFS_ATA) {
        return -1;
    }
    if (!name || !name[0] || len > g_sb.total_sectors * 512u) {
        return -2;
    }
    struct qfs_entry *e = slot_for(name);
    if (!e) {
        return -3;
    }
    uint32_t need = (len + 511) / 512;
    uint32_t start = 0;
    if (e->name[0] && need <= sec_of(e)) {
        start = e->start; /* 原位覆盖，短了也不搬家 */
    } else {
        if (find_free_run(need, e->name[0] ? e : 0, &start) != 0) {
            return -4;
        }
    }
    if (len) {
        const uint8_t *s = (const uint8_t *)data;
        uint32_t done = 0;
        while (done < len) {
            uint32_t chunk = len - done > 512 ? 512 : len - done;
            static uint8_t pad[512] __attribute__((aligned(16)));
            for (uint32_t k = 0; k < 512; k++) {
                pad[k] = (k < chunk) ? s[done + k] : 0;
            }
            int wrc = ata_write(start + done / 512, 1, pad);
            if (wrc != 0) {
                kprintf("[qfs] ata_write lba %lu failed rc=%d\n",
                        (unsigned long)(start + done / 512), wrc);
                return -5;
            }
            done += chunk;
        }
        ata_flush();
    }
    entry_set_name(e, name);
    e->start = start;
    e->size = len;
    e->flags = flags;
    e->reserved[0] = e->reserved[1] = e->reserved[2] = 0;
    return qfs_sync();
}

int qfs_delete(const char *name) {
    if (g_backend != QFS_ATA) {
        return -1;
    }
    struct qfs_entry *e = qfs_find(name);
    if (!e) {
        return -2;
    }
    for (int i = 0; i < 64; i++) {
        ((uint8_t *)e)[i] = 0;
    }
    return qfs_sync();
}

/* 内核里自己格式化一块 ATA 盘：空表 + 新超级块 */
int qfs_mkfs(void) {
    if (!ata_present()) {
        return -1;
    }
    g_backend = QFS_ATA;
    for (int i = 0; i < QFS_MAX_FILES; i++) {
        for (int k = 0; k < 64; k++) {
            ((uint8_t *)&g_table[i])[k] = 0;
        }
    }
    g_sb.magic = QFS_MAGIC;
    g_sb.version = 1;
    g_sb.block_size = 512;
    g_sb.file_count = 0;
    g_sb.table_sector = QFS_TABLE_SEC;
    g_sb.data_sector = QFS_DATA_SEC;
    g_sb.total_sectors = ata_sectors();
    g_sb.reserved[0] = g_sb.reserved[1] = g_sb.reserved[2] = 0;
    uint8_t *sb = (uint8_t *)&g_sb;
    for (unsigned i = sizeof(g_sb); i < 512; i++) {
        sb[i] = 0;
    }
    return tbl_write_ata();
}
