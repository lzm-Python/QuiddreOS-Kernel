#include "k.h"

/* b19：dmesg 环形日志。串口照旧，另外留最近 LOG_BYTES 字节给 ring3 读。 */
#define LOG_BYTES 8192
static char g_log[LOG_BYTES];
static uint32_t g_log_head;  /* 下一个写入位置 */
static uint32_t g_log_used;

void kputc(char c) {
    serial_putc(c);
    g_log[g_log_head] = c;
    g_log_head = (g_log_head + 1) % LOG_BYTES;
    if (g_log_used < LOG_BYTES) {
        g_log_used++;
    }
}

uint32_t klog_read(char *buf, uint32_t max) {
    uint32_t n = g_log_used < max ? g_log_used : max;
    uint32_t start = (g_log_head + LOG_BYTES - g_log_used) % LOG_BYTES;
    if (n < g_log_used) { /* 只要最新的 n 字节 */
        start = (start + (g_log_used - n)) % LOG_BYTES;
    }
    for (uint32_t i = 0; i < n; i++) {
        buf[i] = g_log[(start + i) % LOG_BYTES];
    }
    return n;
}

void kputs(const char *s) {
    while (*s) {
        kputc(*s++);
    }
}

static void put_uint(uint64_t v, unsigned base, int width, char pad, int upper) {
    char buf[32];
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;
    if (v == 0) {
        buf[n++] = '0';
    } else {
        while (v) {
            buf[n++] = digits[v % base];
            v /= base;
        }
    }
    while (n < width) {
        kputc(pad);
        width--;
    }
    while (n--) {
        kputc(buf[n]);
    }
}

static void put_int(int64_t v, int width, char pad) {
    if (v < 0) {
        kputc('-');
        put_uint((uint64_t)(-v), 10, width - 1, pad, 0);
    } else {
        put_uint((uint64_t)v, 10, width, pad, 0);
    }
}

void kvprintf(const char *fmt, va_list ap) {
    while (*fmt) {
        if (*fmt != '%') {
            kputc(*fmt++);
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0;
        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        while (*fmt == 'l' || *fmt == 'z') {
            fmt++;
        }
        switch (*fmt) {
        case 'd':
        case 'i':
            put_int(va_arg(ap, int), width, pad);
            break;
        case 'u':
            put_uint(va_arg(ap, unsigned), 10, width, pad, 0);
            break;
        case 'x':
            put_uint(va_arg(ap, unsigned), 16, width, pad, 0);
            break;
        case 'X':
            put_uint(va_arg(ap, unsigned), 16, width, pad, 1);
            break;
        case 'p':
            kputs("0x");
            put_uint((uint64_t)va_arg(ap, void *), 16, 16, '0', 0);
            break;
        case 'c':
            kputc((char)va_arg(ap, int));
            break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            kputs(s ? s : "(null)");
            break;
        }
        case '%':
            kputc('%');
            break;
        case 0:
            return;
        default:
            kputc('%');
            kputc(*fmt);
            break;
        }
        if (*fmt) {
            fmt++;
        }
    }
}

void kprintf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    kvprintf(fmt, ap);
    va_end(ap);
}
