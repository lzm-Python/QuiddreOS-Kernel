#include "k.h"

/*
 * QK 0.2 第六批 A：管道
 *
 * 一条管道就是一段 4 KiB 环缓冲 + 两个引用计数。读写都不拷贝到内核堆之外：
 * 谁调 read/write，谁就在自己的地址空间里提供缓冲，内核只在这个环上搬字节。
 *
 * 阻塞放在系统调用层做（那里手上有 struct regs，可以让出再回来），这一层
 * 只负责“有没有数据 / 还有没有写端”，返回值说明该不该睡：
 *   读：>0 读到，0 = 暂时没数据，-1 = 写端全关且没数据（EOF）
 *   写：>=0 写进去多少，-1 = 缓冲已满
 */

#define MAX_PIPES  32
#define PIPE_BYTES 8192

struct pipe {
    int used;
    int readers;
    int writers;
    uint32_t head;
    uint32_t tail;
    uint8_t buf[PIPE_BYTES];
};

static struct pipe g_pipes[MAX_PIPES];

void pipe_init(void) {
    for (int i = 0; i < MAX_PIPES; i++) {
        g_pipes[i].used = 0;
        g_pipes[i].readers = g_pipes[i].writers = 0;
        g_pipes[i].head = g_pipes[i].tail = 0;
    }
}

struct pipe *pipe_create(void) {
    for (int i = 0; i < MAX_PIPES; i++) {
        if (!g_pipes[i].used) {
            struct pipe *p = &g_pipes[i];
            p->used = 1;
            p->readers = p->writers = 0;
            p->head = p->tail = 0;
            return p;
        }
    }
    return 0;
}

int pipe_readers(struct pipe *p) { return p ? p->readers : 0; }

void pipe_add_reader(struct pipe *p) {
    if (p) {
        p->readers++;
    }
}

void pipe_add_writer(struct pipe *p) {
    if (p) {
        p->writers++;
    }
}

/* 关一端；两端都关掉就回收整条管道 */
void pipe_close_end(struct pipe *p, int writing) {
    if (!p) {
        return;
    }
    if (writing) {
        if (p->writers > 0) {
            p->writers--;
        }
    } else if (p->readers > 0) {
        p->readers--;
    }
    /* 关掉一端要叫醒对面：读端等的是 EOF，写端等的是"没人读了" */
    sched_wake((uint64_t)p);
    if (p->readers == 0 && p->writers == 0) {
        p->used = 0;
    }
}

static uint32_t pipe_used_bytes(struct pipe *p) {
    return (p->head + PIPE_BYTES - p->tail) % PIPE_BYTES;
}

int pipe_read(struct pipe *p, void *dst, uint32_t len) {
    if (!p || !p->used) {
        return -2;
    }
    uint32_t have = pipe_used_bytes(p);
    if (have == 0) {
        return p->writers == 0 ? -1 : 0; /* -1 就是 EOF */
    }
    if (len > have) {
        len = have;
    }
    uint8_t *d = (uint8_t *)dst;
    for (uint32_t i = 0; i < len; i++) {
        d[i] = p->buf[p->tail];
        p->tail = (p->tail + 1) % PIPE_BYTES;
    }
    sched_wake((uint64_t)p); /* 腾出空间了，写端可以继续 */
    return (int)len;
}

int pipe_write(struct pipe *p, const void *src, uint32_t len) {
    if (!p || !p->used) {
        return -2;
    }
    if (p->readers == 0) {
        return -1; /* 没人读了，写也没意义 */
    }
    uint32_t space = PIPE_BYTES - 1 - pipe_used_bytes(p);
    if (space == 0) {
        return 0; /* 满，让调用者睡一下再来 */
    }
    if (len > space) {
        len = space;
    }
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0; i < len; i++) {
        p->buf[p->head] = s[i];
        p->head = (p->head + 1) % PIPE_BYTES;
    }
    sched_wake((uint64_t)p); /* 有数据了，读端可以醒 */
    return (int)len;
}
