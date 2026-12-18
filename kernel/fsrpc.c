#include "k.h"
#include "io.h"

/*
 * QK 0.2 第十批：文件服务的内核侧客户端
 *
 * 内核里已经没有 ATA 端口编程，也没有 QFS 的磁盘布局了。它们搬到了 ring3 的
 * fsd.qe。内核这边只剩四件事：
 *   1. 起服务：把内嵌的 fsd.qe 装进一个独立地址空间，塞给它两条管道和一块窗口
 *   2. 发请求：一条 44 字节的请求记录走 req 管道
 *   3. 等答复：轮询 rep 管道（内核上下文不能"阻塞"，只能开着中断自旋）
 *   4. 搬数据：文件内容走那块 64 KiB 共享窗口，物理页两边都能摸到
 *
 * qfs_* 这套 API 名字保持不变，所以 gui.c / elf.c / file.c 不用重写——
 * 换掉的只是实现：从"直接读盘"变成"问服务"。
 */

#define FS_WIN_VA   0x5000000ull
#define FS_WIN_PGS  16                 /* 64 KiB 窗口 */
#define FS_WIN_BYTES (FS_WIN_PGS * 4096u)
#define FS_MOD_VA   0x6000000ull       /* ISO 里的 qfs.img 模块，喂给服务当内存盘 */
#define FS_MAX_FILES 128

/* 请求/答复结构必须和 boot/usr/c/fsd.c 里的逐字节一致 */
struct fsreq {
    uint32_t op;
    uint32_t off;
    uint32_t len;
    uint32_t flags;
    char name[40];
    uint32_t pad;
};

struct fsrep {
    int32_t status;
    uint32_t len;
    uint32_t files;
    uint32_t total;
    uint32_t used;
    char model[41];
    uint8_t pad[3];
};

enum {
    FS_OP_INFO = 1,
    FS_OP_LIST = 2,
    FS_OP_READ = 3,
    FS_OP_WRITE = 4,
    FS_OP_DEL = 5,
    FS_OP_MKFS = 6,
};

extern char _binary_uc_fsd_qe_start[];
extern char _binary_uc_fsd_qe_end[];

static uint64_t g_win[FS_WIN_PGS];
static struct pipe *g_req;
static struct pipe *g_rep;
static int g_ready;
static int g_backend;
static struct qfs_entry g_table[FS_MAX_FILES];
static uint32_t g_files, g_total, g_used;
static char g_model[41];
static uint8_t g_rx[256];
static uint32_t g_rx_len;

/* 窗口是 16 张独立物理页，不一定连续：所有访问都必须按页算，不能当成一整块 */
static void win_write(uint32_t off, const void *src, uint32_t len) {
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0; i < len; i++) {
        uint32_t o = off + i;
        uint8_t *p = (uint8_t *)(g_win[o / 4096] + hhdm_offset());
        p[o % 4096] = s[i];
    }
}

static void win_read(uint32_t off, void *dst, uint32_t len) {
    uint8_t *d = (uint8_t *)dst;
    for (uint32_t i = 0; i < len; i++) {
        uint32_t o = off + i;
        const uint8_t *p = (const uint8_t *)(g_win[o / 4096] + hhdm_offset());
        d[i] = p[o % 4096];
    }
}

/* ---------- 请求/答复 ---------- */

static void rx_reset(void) { g_rx_len = 0; }

static int rx_take(struct fsrep *out) {
    if (g_rx_len < sizeof(struct fsrep)) {
        return 0;
    }
    for (unsigned i = 0; i < sizeof(struct fsrep); i++) {
        ((uint8_t *)out)[i] = g_rx[i];
    }
    for (uint32_t i = sizeof(struct fsrep); i < g_rx_len; i++) {
        g_rx[i - sizeof(struct fsrep)] = g_rx[i];
    }
    g_rx_len -= sizeof(struct fsrep);
    return 1;
}

/* 内核上下文里的"等待"：开中断 hlt，让定时器和 fsd 都能跑 */
static int fs_wait(struct fsrep *rep) {
    uint64_t start = timer_ticks();
    for (;;) {
        if (rx_take(rep)) {
            return 0;
        }
        int n = pipe_read(g_rep, g_rx + g_rx_len, sizeof(g_rx) - g_rx_len);
        if (n > 0) {
            g_rx_len += (uint32_t)n;
            continue;
        }
        if (timer_ticks() - start > 4000) {
            kprintf("[fs] service timeout\n");
            return -1;
        }
        __asm__ volatile("sti; hlt" : : : "memory");
    }
}

static int fs_call2(uint32_t op, const char *name, uint32_t off, uint32_t len,
                    const void *in, void *out, struct fsrep *rep_out) {
    if (!g_ready) {
        return -1;
    }
    struct fsreq q;
    uint8_t *qp = (uint8_t *)&q;
    for (unsigned i = 0; i < sizeof(q); i++) {
        qp[i] = 0;
    }
    q.op = op;
    q.off = off;
    q.len = len;
    if (name) {
        int i = 0;
        for (; name[i] && i < 39; i++) {
            q.name[i] = name[i];
        }
        q.name[i] = 0;
    }
    if (in && len) {
        if (len > FS_WIN_BYTES) {
            return -2;
        }
        win_write(0, in, len);
    }
    rx_reset();
    int wrote = 0;
    uint64_t start = timer_ticks();
    while (wrote < (int)sizeof(q)) {
        int n = pipe_write(g_req, qp + wrote, sizeof(q) - wrote);
        if (n > 0) {
            wrote += n;
            continue;
        }
        if (timer_ticks() - start > 4000) {
            return -3;
        }
        __asm__ volatile("sti; hlt" : : : "memory");
    }

    struct fsrep rep;
    if (fs_wait(&rep) != 0) {
        return -4;
    }
    if (rep_out) {
        *rep_out = rep;
    }
    if (rep.status < 0) {
        return rep.status;
    }
    if (out && rep.len) {
        uint32_t n = rep.len < len ? rep.len : len;
        win_read(0, out, n);
    }
    return (int)rep.len;
}

static int fs_call(uint32_t op, const char *name, uint32_t off, uint32_t len,
                   const void *in, void *out) {
    return fs_call2(op, name, off, len, in, out, 0);
}

static void fs_refresh_info(struct fsrep *rep) {
    g_files = rep->files;
    g_total = rep->total;
    g_used = rep->used;
    for (int i = 0; i < 41; i++) {
        g_model[i] = rep->model[i];
    }
}

static int fs_list(void) {
    int rc = fs_call(FS_OP_LIST, 0, 0, 0, 0, 0);
    if (rc < 0) {
        return rc;
    }
    win_read(0, g_table, sizeof(g_table));
    return 0;
}

/* ---------- 起服务 ---------- */

static int fs_map_window(uint64_t pml4, uint64_t va) {
    for (int i = 0; i < FS_WIN_PGS; i++) {
        if (!g_win[i]) {
            g_win[i] = pmm_alloc_page();
            if (!g_win[i]) {
                return -1;
            }
        }
        vmm_map_user_shared(pml4, va + (uint64_t)i * 4096, g_win[i]);
    }
    return 0;
}

int fs_service_start(const void *ramdisk, uint64_t ramdisk_len) {
    uint64_t blob_len = (uint64_t)(_binary_uc_fsd_qe_end - _binary_uc_fsd_qe_start);
    if (blob_len < 64) {
        kprintf("[fs] no embedded fsd.qe\n");
        return -1;
    }
    g_req = pipe_create();
    pipe_add_writer(g_req);
    pipe_add_reader(g_req);
    g_rep = pipe_create();
    pipe_add_writer(g_rep);
    pipe_add_reader(g_rep);

    uint64_t pml4 = 0;
    int t = elf_load_blob("fsd", (const uint8_t *)_binary_uc_fsd_qe_start, blob_len, &pml4);
    if (t < 0) {
        kprintf("[fs] cannot load fsd.qe\n");
        return -1;
    }
    if (fs_map_window(pml4, FS_WIN_VA) != 0) {
        kprintf("[fs] no memory for the window\n");
        return -1;
    }
    if (ramdisk && ramdisk_len) {
        const uint8_t *r = (const uint8_t *)ramdisk;
        uint64_t pgs = (ramdisk_len + 4095) / 4096;
        for (uint64_t i = 0; i < pgs; i++) {
            uint64_t va = (uint64_t)r + i * 4096;
            uint64_t phys = vmm_user_phys(va);
            if (!phys && va >= hhdm_offset()) {
                phys = va - hhdm_offset();
            }
            if (!phys) {
                break;
            }
            vmm_map_user_shared(pml4, FS_MOD_VA + i * 4096, phys);
        }
        kprintf("[fs] ramdisk %lu KiB mapped at %p\n",
                (unsigned long)(ramdisk_len / 1024), (void *)FS_MOD_VA);
    }
    /* 两条管道：fd 3 读请求，fd 4 写答复 */
    kfile_give_pipe_at(g_req, 0, t, 3);
    kfile_give_pipe_at(g_rep, 1, t, 4);
    kprintf("[fs] fsd.qe running as task %d, window %lu KiB\n",
            t, (unsigned long)(FS_WIN_BYTES / 1024));

    g_ready = 1;
    struct fsrep rep;
    int rc = fs_call2(FS_OP_INFO, 0, ramdisk_len ? 1u : 0u, (uint32_t)ramdisk_len, 0, 0, &rep);
    if (rc < 0) {
        kprintf("[fs] fsd did not answer (rc %d)\n", rc);
        g_ready = 0;
        return -1;
    }
    fs_refresh_info(&rep);
    g_backend = QFS_ATA;
    fs_list();
    kprintf("[fs] service ready: %s, %lu files, %lu of %lu sectors used\n",
            g_model[0] ? g_model : "no disk", (unsigned long)g_files,
            (unsigned long)g_used, (unsigned long)g_total);
    return 0;
}

/* ---------- 原来 qfs.c 的那套 API，现在全是 RPC ---------- */

int qfs_mounted(void) { return g_ready && g_backend != QFS_NONE; }
int qfs_backend(void) { return g_backend; }
uint32_t qfs_files(void) { return g_files; }
uint32_t qfs_total_sectors(void) { return g_total; }
uint32_t fs_used_sectors(void) { return g_used; }
const char *fs_model(void) { return g_model; }
uint32_t fs_sectors(void) { return g_total; }
int fs_ready(void) { return g_ready; }

struct qfs_entry *qfs_at(int i) {
    if (i < 0 || i >= FS_MAX_FILES || !g_table[i].name[0]) {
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
    for (int i = 0; i < FS_MAX_FILES; i++) {
        if (g_table[i].name[0] && name_eq(g_table[i].name, name)) {
            return &g_table[i];
        }
    }
    return 0;
}

int qfs_read_range(struct qfs_entry *e, uint32_t off, void *buf, uint32_t len) {
    if (!e || !g_ready) {
        return -1;
    }
    if (off >= e->size) {
        return 0;
    }
    if (off + len > e->size) {
        len = e->size - off;
    }
    uint32_t done = 0;
    while (done < len) {
        uint32_t chunk = len - done;
        if (chunk > FS_WIN_BYTES) {
            chunk = FS_WIN_BYTES;
        }
        int got = fs_call(FS_OP_READ, e->name, off + done, chunk, 0, buf ? (uint8_t *)buf + done : 0);
        if (got <= 0) {
            return done ? (int)done : got;
        }
        done += (uint32_t)got;
        if ((uint32_t)got < chunk) {
            break;
        }
    }
    return (int)done;
}

int qfs_write_file(const char *name, const void *data, uint32_t len, uint32_t flags) {
    if (!g_ready) {
        return -1;
    }
    if (len > FS_WIN_BYTES) {
        return -2;
    }
    int rc = fs_call(FS_OP_WRITE, name, 0, len, data, 0);
    fs_list();
    struct fsrep rep;
    if (fs_call(FS_OP_INFO, 0, 0, 0, 0, 0) >= 0 && rx_take(&rep)) {
        fs_refresh_info(&rep);
    }
    (void)flags;
    return rc < 0 ? rc : 0;
}

int qfs_delete(const char *name) {
    if (!g_ready) {
        return -1;
    }
    int rc = fs_call(FS_OP_DEL, name, 0, 0, 0, 0);
    fs_list();
    return rc < 0 ? rc : 0;
}

int qfs_sync(void) { return g_ready ? 0 : -1; }

int qfs_mkfs(void) {
    if (!g_ready) {
        return -1;
    }
    int rc = fs_call(FS_OP_MKFS, 0, 0, 0, 0, 0);
    fs_list();
    struct fsrep rep;
    if (fs_call(FS_OP_INFO, 0, 0, 0, 0, 0) >= 0 && rx_take(&rep)) {
        fs_refresh_info(&rep);
    }
    return rc < 0 ? rc : 0;
}

/* 老名字留成薄壳，免得别处还要改 */
int qfs_mount_ata(void) { return g_ready ? 0 : -1; }
int qfs_mount_mem(const void *addr, uint64_t len) { (void)addr; (void)len; return -1; }
