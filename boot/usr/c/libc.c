#include "libc.h"

static inline long sc6(long n, long a, long b, long c) {
    long r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c) : "memory");
    return r;
}

long sys_write(int fd, const void *buf, size_t len) { return sc6(1, fd, (long)buf, (long)len); }
long sys_read(int fd, void *buf, size_t len) { return sc6(0, fd, (long)buf, (long)len); }
long sys_open(const char *path, int flags) { return sc6(3, (long)path, flags, 0); }
long sys_close(int fd) { return sc6(4, fd, 0, 0); }
long sys_unlink(const char *path) { return sc6(5, (long)path, 0, 0); }
long sys_pipe(int fds[2]) { return sc6(6, (long)fds, 0, 0); }
void *sys_shm(int key, int pages) { return (void *)sc6(7, key, pages, 0); }
long sys_spawn(const char *path, int inherit_fd) { return sc6(8, (long)path, inherit_fd, 0); }
long sys_sendfd(int pipe_fd, int fd) { return sc6(9, pipe_fd, fd, 0); }
long sys_recvfd(int pipe_fd) { return sc6(10, pipe_fd, 0, 0); }
long sys_register(const char *name, int fd) { return sc6(11, (long)name, fd, 0); }
long sys_connect(const char *name) { return sc6(12, (long)name, 0, 0); }
long sys_set_nonblock(int fd, int on) { return sc6(13, fd, on, 0); }
void sys_sleep(int ms) { sc6(14, ms, 0, 0); }
long sys_surface(int w, int h) { return sc6(15, w, h, 0); }
long sys_screen_map(void *info) { return sc6(16, (long)info, 0, 0); }
long sys_screen_release(void) { return sc6(17, 0, 0, 0); }
long sys_fs_list(char *buf, int max) { return sc6(18, (long)buf, max, 0); }
long sys_fs_read(const char *name, char *buf, int len) { return sc6(19, (long)name, (long)buf, len); }
long sys_fs_stat(const char *name) { return sc6(20, (long)name, 0, 0); }

size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

char *strcpy(char *d, const char *s) {
    char *r = d;
    while ((*d++ = *s++)) {
    }
    return r;
}

void *memcpy(void *d, const void *s, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    for (size_t i = 0; i < n; i++) {
        dd[i] = ss[i];
    }
    return d;
}

void *memset(void *d, int c, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    for (size_t i = 0; i < n; i++) {
        dd[i] = (unsigned char)c;
    }
    return d;
}

/* 用户堆：从 0x3000000 起往上顶，页由内核的 #PF 按需补。
 * 不做 free 合并——这一批只要"能 malloc 出东西来"。 */
#define USER_HEAP_START 0x3000000UL
static unsigned long g_brk = USER_HEAP_START;

void *malloc(size_t n) {
    unsigned long p = (g_brk + 15) & ~15UL;
    g_brk = p + n;
    return (void *)p;
}

void free(void *p) {
    (void)p;
}

static char g_out[128];

int putchar(int c) {
    char ch = (char)c;
    sys_write(1, &ch, 1);
    return c;
}

int puts(const char *s) {
    sys_write(1, s, strlen(s));
    sys_write(1, "\n", 1);
    return 0;
}

static void fmt_uint(char **p, unsigned long v, int base, int pad) {
    char tmp[24];
    int n = 0;
    if (v == 0) {
        tmp[n++] = '0';
    }
    while (v) {
        int d = (int)(v % (unsigned long)base);
        tmp[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= (unsigned long)base;
    }
    while (n < pad) {
        *(*p)++ = '0';
        pad--;
    }
    while (n) {
        *(*p)++ = tmp[--n];
    }
}

int printf(const char *fmt, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    char *p = g_out;
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            *p++ = *fmt;
            continue;
        }
        fmt++;
        int pad = 0;
        while (*fmt >= '0' && *fmt <= '9') {
            pad = pad * 10 + (*fmt - '0');
            fmt++;
        }
        if (*fmt == 'l') {
            fmt++;
        }
        switch (*fmt) {
        case 'd': {
            long v = __builtin_va_arg(ap, long);
            if (v < 0) {
                *p++ = '-';
                fmt_uint(&p, (unsigned long)(-v), 10, pad);
            } else {
                fmt_uint(&p, (unsigned long)v, 10, pad);
            }
            break;
        }
        case 'u':
            fmt_uint(&p, __builtin_va_arg(ap, unsigned long), 10, pad);
            break;
        case 'x':
            fmt_uint(&p, __builtin_va_arg(ap, unsigned long), 16, pad);
            break;
        case 'p':
            *p++ = '0';
            *p++ = 'x';
            fmt_uint(&p, __builtin_va_arg(ap, unsigned long), 16, 0);
            break;
        case 'c':
            *p++ = (char)__builtin_va_arg(ap, int);
            break;
        case 's': {
            const char *s = __builtin_va_arg(ap, const char *);
            while (s && *s) {
                *p++ = *s++;
            }
            break;
        }
        case '%':
            *p++ = '%';
            break;
        default:
            *p++ = '?';
            break;
        }
    }
    __builtin_va_end(ap);
    long n = (long)(p - g_out);
    sys_write(1, g_out, (size_t)n);
    return (int)n;
}
