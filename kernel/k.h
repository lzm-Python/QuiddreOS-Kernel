#ifndef QK_K_H
#define QK_K_H

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

#define QK_VERSION "0.2"
#define QK_CODENAME "Basis"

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
int fb_phys_range(uint64_t *start, uint64_t *len);

/* format.c */
void kputc(char c);
void kputs(const char *s);
void kprintf(const char *fmt, ...);
void kvprintf(const char *fmt, va_list ap);

/* gdt.c */
void gdt_init(void);
void gdt_set_rsp0(uint64_t rsp0);
uint64_t gdt_tss_base(void);
uint64_t gdt_rsp0(void);
uint64_t gdt_ist1(void);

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

/* isr.asm */
extern void tss_load(uint16_t sel);
extern void dfault_trip(uint64_t bad_rsp) __attribute__((noreturn));

/* pmm.c */
void pmm_init(void);
uint64_t pmm_alloc_page(void);
void pmm_free_page(uint64_t phys);
uint64_t pmm_free_pages(void);
uint64_t pmm_total_pages(void);
uint64_t pmm_highest_usable(void);
int pmm_kernel_phys(uint64_t *phys, uint64_t *virt);

/* vmm.c */
void vmm_init(void);
uint64_t vmm_pml4(void);
uint64_t vmm_tables(void);
uint64_t vmm_limit(void);
uint64_t vmm_kvirt(void);
uint64_t vmm_kphys(void);
uint64_t vmm_klen(void);
int vmm_mapped(uint64_t virt);
void vmm_map_user(uint64_t virt, uint64_t phys);
void vmm_unmap_user(uint64_t virt);
uint64_t vmm_user_phys(uint64_t virt);

/* isr.asm stack */
extern char kstack_top[];
extern char kstack_bottom[];

/* proc.c - ring3 + syscall */
void proc_run_user(int probe_priv);
void proc_exit(int code) __attribute__((noreturn));
void proc_kill(const char *why) __attribute__((noreturn));
void syscall_dispatch(struct regs *r);
extern void proc_enter(uint64_t rip, uint64_t rsp, uint64_t rflags); /* 会回来，别标 noreturn */
extern void proc_leave(void);

/* main.c */
void kmain_main(void) __attribute__((noreturn));
uint64_t hhdm_offset(void);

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
