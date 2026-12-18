#include "k.h"
#include "io.h"

/*
 * QK 0.2 第五批 D：文件描述符层
 *
 * 用户态看到的 open/read/write/close/unlink 都落到这里。读走 qfs 现成的
 * qfs_read_range；写是"攒在堆里、关的时候一次性刷盘"，因为 QFS 的文件是
 * 一段连续扇区，边写边扩会反复搬家，攒齐再落最简单也最不容易半截文件。
 */

#define MAX_FD 8
#define FD_BASE 3

enum { FK_FILE = 0, FK_PIPE_R = 1, FK_PIPE_W = 2 };

struct kfile {
    int used;
    int kind;
    struct pipe *p;      /* 管道两端：指向 pipe.c 里的对象 */
    int writing;
    char name[40];
    struct qfs_entry *e; /* 读模式：指向表项 */
    uint32_t pos;
    uint32_t len;
    uint32_t cap;
    uint8_t *buf;        /* 写模式：堆缓冲 */
};

static struct kfile g_fd[MAX_FD];

void kfile_init(void) {
    for (int i = 0; i < MAX_FD; i++) {
        g_fd[i].used = 0;
        g_fd[i].kind = FK_FILE;
        g_fd[i].p = 0;
        g_fd[i].buf = 0;
        g_fd[i].pos = g_fd[i].len = g_fd[i].cap = 0;
    }
}

static struct kfile *at(int fd);

int kfile_kind(int fd) {
    struct kfile *f = at(fd);
    return f ? f->kind : -1;
}

static struct kfile *at(int fd) {
    int i = fd - FD_BASE;
    if (i < 0 || i >= MAX_FD || !g_fd[i].used) {
        return 0;
    }
    return &g_fd[i];
}

static void name_copy(char *dst, const char *src) {
    int i = 0;
    for (; src[i] && i < 39; i++) {
        dst[i] = src[i];
    }
    dst[i] = 0;
}

int kfile_open(const char *name, int writing) {
    if (!name || !name[0]) {
        return -1;
    }
    struct qfs_entry *e = qfs_find(name);
    if (!writing && !e) {
        return -2;
    }
    if (writing && qfs_backend() != QFS_ATA) {
        return -3; /* ISO 内存盘只读 */
    }
    int slot = -1;
    for (int i = 0; i < MAX_FD; i++) {
        if (!g_fd[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return -4;
    }
    struct kfile *f = &g_fd[slot];
    f->used = 1;
    f->kind = FK_FILE;
    f->p = 0;
    f->writing = writing ? 1 : 0;
    f->pos = 0;
    f->len = 0;
    f->cap = 0;
    f->buf = 0;
    f->e = writing ? 0 : e;
    name_copy(f->name, name);
    kprintf("[fs] open %s fd=%d %s\n", name, slot + FD_BASE, writing ? "wo" : "ro");
    return slot + FD_BASE;
}

/* 把一个管道端点挂成 fd，给 pipe() 系统调用用 */
int kfile_attach_pipe(struct pipe *p, int writing) {
    for (int i = 0; i < MAX_FD; i++) {
        if (!g_fd[i].used) {
            struct kfile *f = &g_fd[i];
            f->used = 1;
            f->kind = writing ? FK_PIPE_W : FK_PIPE_R;
            f->p = p;
            f->writing = 0;
            f->e = 0;
            f->pos = f->len = f->cap = 0;
            f->buf = 0;
            name_copy(f->name, writing ? "pipe-w" : "pipe-r");
            if (writing) {
                pipe_add_writer(p);
            } else {
                pipe_add_reader(p);
            }
            return i + FD_BASE;
        }
    }
    return -1;
}

int kfile_read(int fd, void *dst, uint32_t len) {
    struct kfile *f = at(fd);
    if (!f) {
        return -1;
    }
    if (f->kind == FK_PIPE_R) {
        return pipe_read(f->p, dst, len);
    }
    if (f->writing || !f->e) {
        return -1;
    }
    int got = qfs_read_range(f->e, f->pos, dst, len);
    if (got > 0) {
        f->pos += (uint32_t)got;
    }
    return got;
}

int kfile_write(int fd, const void *src, uint32_t len) {
    struct kfile *f = at(fd);
    if (!f) {
        return -1;
    }
    if (f->kind == FK_PIPE_W) {
        return pipe_write(f->p, src, len);
    }
    if (!f->writing) {
        return -1;
    }
    if (f->len + len > f->cap) {
        uint32_t want = f->cap ? f->cap : 4096;
        while (want < f->len + len) {
            want *= 2;
        }
        uint8_t *nb = (uint8_t *)kmalloc(want);
        if (!nb) {
            return -2;
        }
        for (uint32_t i = 0; i < f->len; i++) {
            nb[i] = f->buf[i];
        }
        if (f->buf) {
            kfree(f->buf);
        }
        f->buf = nb;
        f->cap = want;
    }
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0; i < len; i++) {
        f->buf[f->len + i] = s[i];
    }
    f->len += len;
    return (int)len;
}

int kfile_close(int fd) {
    struct kfile *f = at(fd);
    if (!f) {
        return -1;
    }
    int rc = 0;
    if (f->kind == FK_PIPE_R || f->kind == FK_PIPE_W) {
        pipe_close_end(f->p, f->kind == FK_PIPE_W);
        f->used = 0;
        f->p = 0;
        return 0;
    }
    if (f->writing) {
        rc = qfs_write_file(f->name, f->buf ? f->buf : (const void *)"", f->len, 0);
        kprintf("[fs] close %s, %lu bytes -> %s\n", f->name,
                (unsigned long)f->len, rc == 0 ? "written" : "FAILED");
    } else {
        kprintf("[fs] close %s at %lu\n", f->name, (unsigned long)f->pos);
    }
    if (f->buf) {
        kfree(f->buf);
    }
    f->used = 0;
    f->buf = 0;
    f->len = f->cap = f->pos = 0;
    return rc;
}

int kfile_unlink(const char *name) {
    int rc = qfs_delete(name);
    kprintf("[fs] unlink %s -> %s\n", name, rc == 0 ? "gone" : "FAILED");
    return rc;
}

/* 从用户地址拷一个 NUL 结尾的路径进内核缓冲 */
int user_str(uint64_t uva, char *dst, int max) {
    if (max <= 0) {
        return -1;
    }
    uint64_t cr3 = read_cr3();
    for (int i = 0; i < max; i++) {
        uint64_t pa = vmm_user_phys_at(cr3, uva + (uint64_t)i);
        if (pa == 0) {
            dst[i] = 0;
            return i > 0 ? i : -1;
        }
        char c = *(const char *)(pa + hhdm_offset());
        dst[i] = c;
        if (c == 0) {
            return i;
        }
    }
    dst[max - 1] = 0;
    return max - 1;
}
