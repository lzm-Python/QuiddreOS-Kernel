#ifndef QK_K_H
#define QK_K_H

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

#define QK_VERSION "0.1"
#define QK_CODENAME "Origin"

/* serial.c */
void serial_init(void);
void serial_putc(char c);
void serial_write(const char *s);

/* fb.c */
void fb_init(void);
void fb_putc(char c);
void fb_write(const char *s);
void fb_clear(void);
int fb_ready(void);

/* format.c */
void kputc(char c);
void kputs(const char *s);
void kprintf(const char *fmt, ...);
void kvprintf(const char *fmt, va_list ap);

/* gdt.c */
void gdt_init(void);

/* idt.c */
struct regs {
    uint64_t rax, rbx, rcx, rdx, rsi, rdi, rbp;
    uint64_t r8, r9, r10, r11, r12, r13, r14, r15;
    uint64_t vector, err;
    uint64_t rip, cs, rflags, rsp, ss;
};

void idt_init(void);
void isr_dispatch(struct regs *r);
void irq_register(int irq, void (*fn)(struct regs *));

/* pmm.c */
void pmm_init(void);
uint64_t pmm_alloc_page(void);
void pmm_free_page(uint64_t phys);
uint64_t pmm_free_pages(void);
uint64_t pmm_total_pages(void);

/* timer.c */
void timer_init(void);
uint64_t timer_ticks(void);

/* keyboard.c */
void keyboard_init(void);
int keyboard_getchar(void);

/* panic.c */
void panic(const char *fmt, ...) __attribute__((noreturn));
void panic_regs(const char *why, struct regs *r) __attribute__((noreturn));

#endif
