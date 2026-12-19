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

struct regs;

/* fb.c */
void fb_init(void);
void fb_putc(char c);
void fb_write(const char *s);
void fb_clear(void);
int fb_ready(void);
int fb_phys_range(uint64_t *start, uint64_t *len);
void fb_text_on(int on);
int fb_text_enabled(void);
void fb_get_screen(uint32_t **px, uint64_t *w, uint64_t *h, uint64_t *pitch_px);
uint32_t fb_color(uint8_t r, uint8_t g, uint8_t b);

/* gfx.c */
int gfx_ready(void);
void gfx_init(void);
void gfx_clip_set(int x, int y, int w, int h);
void gfx_clip_reset(void);
uint64_t gfx_width(void);
uint64_t gfx_height(void);
void gfx_pixel(int x, int y, uint32_t c);
void gfx_rect(int x, int y, int w, int h, uint32_t c);
void gfx_frame(int x, int y, int w, int h, uint32_t c);
void gfx_hline(int x, int y, int w, uint32_t c);
void gfx_vline(int x, int y, int h, uint32_t c);
void gfx_char(int x, int y, char ch, uint32_t c);
void gfx_text(int x, int y, const char *s, uint32_t c);
void gfx_text_n(int x, int y, const char *s, int n, uint32_t c);
void gfx_text_scale(int x, int y, const char *s, uint32_t c, int sc);
int gfx_text_width(const char *s);
void gfx_vgradient(int x, int y, int w, int h, uint32_t top, uint32_t bottom);
void gfx_cursor(int x, int y);

/* mouse.c */
void mouse_init(void);
struct pipe *mouse_to_pipe(void);
int mouse_driver_mode(void);
struct pipe *mouse_sink_pipe(void);
void mouse_apply(int dx, int dy, int btn);
int mouse_x(void);
int mouse_y(void);
int mouse_buttons(void);
int mouse_packets(void);
int mouse_bad(void);
void mouse_last(uint8_t out[3]);
void mouse_set(int x, int y);

/* gui.c */
void gui_init(void);
void gui_task(void);
int gui_suspended(void);
int wm_start(void);
void gui_suspend(int on);
void gui_spin_entry(void);
void gui_capture(char c);
void gui_log(const char *s);
void gui_stream(char c);

/* sched.c */
int sched_on(void);
void sched_boot(void);
int sched_spawn(const char *name, void (*entry)(void));
int sched_spawn_user(const char *name, uint64_t user_entry, uint64_t user_stack);
int sched_set_cr3(int i, uint64_t cr3);
uint64_t sched_cr3(int i);
void sched_tick(struct regs *r);
void sched_switch_from(struct regs *r);
void sched_block_from(struct regs *r, uint64_t chan);
void sched_sleep_from(struct regs *r, uint64_t ms);
int sched_wake(uint64_t chan);
int sched_wake_all(void);
int sched_blocked(int i);
void sched_yield(void);
void sched_sleep(uint64_t ms);
void sched_exit(void) __attribute__((noreturn));
void sched_idle(void) __attribute__((noreturn));
uint64_t sched_switches(void);
uint64_t sched_idle_ticks(void);
int sched_count(void);
int sched_current(void);
const char *sched_name(int i);
int sched_state(int i);
const char *sched_state_name(int st);
extern void switch_to(uint64_t rsp) __attribute__((noreturn));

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
#define VMM_HEAP_BASE 0xffff900000000000ull
void vmm_init(void);
void vmm_map_kernel(uint64_t virt, uint64_t phys);
uint64_t vmm_new_space(void);
void vmm_map_user_at(uint64_t pml4_phys, uint64_t virt, uint64_t phys);
void vmm_map_user_shared(uint64_t pml4_phys, uint64_t virt, uint64_t phys);
void vmm_destroy_space(uint64_t pml4_phys);
uint64_t vmm_user_phys_at(uint64_t pml4_phys, uint64_t virt);
int vmm_copy_from_user(uint64_t pml4_phys, void *dst, uint64_t uva, uint32_t len);
int vmm_copy_to_user(uint64_t pml4_phys, uint64_t uva, const void *src, uint32_t len);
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
int proc_spawn_user(const char *name, int slot);
extern void proc_enter(uint64_t rip, uint64_t rsp, uint64_t rflags); /* 会回来，别标 noreturn */
extern void proc_leave(void);

/* ata.c - primary master, LBA28, read only */
#define SCHED_TASKS 12

#define FS_MAX_FILES 128

/* event.c：输入事件流 */
struct pipe *event_pipe(void);
void event_arm(int on);
int event_armed(void);
void event_key(int ch);
void event_mouse(int x, int y, int btn);

/* screen.c：整块屏幕交给 ring3 */
long screen_map(int tid, uint64_t info_uva);
int screen_owner(void);
uint64_t screen_va(void);
uint64_t screen_phys(void);
int screen_pages(void);
void screen_release(int tid);

/* surface.c：给 ring3 的画布 */
int surface_create(int tid, int w, int h);
uint32_t *surface_row(int tid, int y, int *w_out);
int surface_size(int tid, int *w, int *h);
int surface_first(void);
void surface_drop(int tid);
uint64_t surface_va(void);

/* fsrpc.c：文件服务（ATA + QFS 现在住在 ring3 的 fsd.qe 里） */
int fs_service_start(const void *ramdisk, uint64_t ramdisk_len);
int fs_ready(void);
const char *fs_model(void);
uint32_t fs_sectors(void);
uint32_t fs_used_sectors(void);

/* pipe.c */
struct pipe;
void pipe_init(void);
struct pipe *pipe_create(void);
void pipe_add_reader(struct pipe *p);
void pipe_add_writer(struct pipe *p);
void pipe_close_end(struct pipe *p, int writing);
int pipe_readers(struct pipe *p);
int pipe_read(struct pipe *p, void *dst, uint32_t len);
int pipe_write(struct pipe *p, const void *src, uint32_t len);

/* shm.c */
void shm_init(void);
uint64_t shm_attach(int key, uint32_t pages);

/* file.c */
void kfile_init(void);
int kfile_open(const char *name, int writing);
int kfile_read(int fd, void *dst, uint32_t len);
int kfile_write(int fd, const void *src, uint32_t len);
int kfile_attach_pipe(struct pipe *p, int writing);
int kfile_kind(int fd);
int kfile_set_nonblock(int fd, int on);
int kfile_nonblock(int fd);
struct pipe *kfile_pipe(int fd);
void kfile_close_all(int tid);
int kfile_send(int pipe_fd, int fd);
int kfile_recv(int pipe_fd);
int kfile_inherit(int fd, int to_tid);
int kfile_register(const char *name, int fd);
int kfile_connect(const char *name);
int kfile_give_pipe(struct pipe *p, int writing, int to_tid);
int kfile_give_pipe_at(struct pipe *p, int writing, int to_tid, int want_fd);
int kfile_close(int fd);
int kfile_unlink(const char *name);
int user_str(uint64_t uva, char *dst, int max);

/* qfs.c */
struct qfs_entry { /* 64 B，和 tools/mkfs_qfs.py 逐字节对齐 */
    char name[40];
    uint32_t start;
    uint32_t size;
    uint32_t flags;
    uint32_t reserved[3];
};
enum { QFS_NONE = 0, QFS_ATA = 1, QFS_MEM = 2 };
int qfs_mount_ata(void);
int qfs_mount_mem(const void *addr, uint64_t len);

int qfs_mounted(void);
int qfs_backend(void);
uint32_t qfs_files(void);
uint32_t qfs_total_sectors(void);
struct qfs_entry *qfs_at(int i);
struct qfs_entry *qfs_find(const char *name);
int qfs_read_range(struct qfs_entry *e, uint32_t off, void *buf, uint32_t len);
int qfs_write_file(const char *name, const void *data, uint32_t len, uint32_t flags);
int qfs_delete(const char *name);
int qfs_sync(void);
int qfs_mkfs(void);

/* heap.c */
void heap_init(void);
void *kmalloc(size_t size);
void *kcalloc(size_t n, size_t size);
void kfree(void *ptr);
uint64_t heap_used(void);
uint64_t heap_mapped(void);

/* elf.c */
int elf_run(const char *name);
int elf_load_blob(const char *name, const uint8_t *blob, uint64_t size, uint64_t *pml4_out);

/* main.c */
void kmain_main(void) __attribute__((noreturn));
uint64_t hhdm_offset(void);

/* timer.c */
void timer_init(void);
uint64_t timer_ticks(void);

/* keyboard.c */
void keyboard_init(void);
int keyboard_getchar(void);
void keyboard_set_owner(int tid);
int keyboard_owner(void);
struct pipe *keyboard_to_pipe(void);
int keyboard_driver_mode(void);

/* panic.c */
void panic(const char *fmt, ...) __attribute__((noreturn));
void panic_regs(const char *why, struct regs *r) __attribute__((noreturn));

/* 用户态按需分页区间：两条线的栈各自往下长，用户堆统一从 0x3000000 往上 */
#define USER_DEMO_STACK_TOP 0x800000ull
#define USER_ELF_STACK_TOP  0x2000000ull
#define USER_STACK_BAND     0x10000ull
#define KBD_CHAN            0x4B4244ull /* "KBD"，键盘等待通道 */
#define USER_HEAP_BASE      0x3000000ull
#define USER_HEAP_END       0x3040000ull

#endif
