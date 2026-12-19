#include "k.h"
#include "io.h"

/*
 * QK 0.2 第二批：ring3 与系统调用
 *
 * 这一批只做一件事：让 CPU 真的降权到 CPL3 去跑一段代码，跑完还能安安静静
 * 回到 ring0，中间靠 int 0x80 说话。没有进程、没有调度，只有一个固定布局的
 * 用户地址空间：
 *
 *   0x400000  用户代码页（4 KiB，U|W）
 *   0x401000  预留数据页（这批未用）
 *   0x7ff000  用户栈（4 KiB，U|W），rsp 从 0x800000 往下长
 *
 * 用户程序不是编译器编出来的，是这里按字节拼的机器码，只为验证链路：
 *   write(1, msg, len) -> int 0x80, eax=1
 *   exit(0)            -> int 0x80, eax=2
 */

#define USER_CODE       0x400000ull
#define USER_STACK      0x7ff000ull
#define USER_STACK_TOP  0x800000ull
#define MSG_OFFSET      0x800u

static uint8_t g_syscall_stack[16384] __attribute__((aligned(16)));

static uint8_t g_code[4096] __attribute__((aligned(4096)));

/* 注意：这里不能标 noreturn —— 标了编译器会把 call 之后的代码当死代码删掉，
 * proc_leave 靠 ret 回到 call 的下一条，删了就跳进填充字节里。 */
extern void proc_enter(uint64_t rip, uint64_t rsp, uint64_t rflags);
extern void proc_leave(void) __attribute__((noreturn));

static const char g_msg[] =
    "[ring3] hello from CPL3 - this line was printed by a usermode program\n"
    "[ring3] it owns no privilege; the kernel did the actual writing\n"
    "[ring3] syscall path: int 0x80 -> idt gate 0x80 (DPL3) -> rsp0 swap -> C\n";

/* 手搓的机器码：write(1, msg, len) 然后 exit(0) */
static int build_program(uint8_t *p, uint64_t msg_va, uint32_t len, int probe_priv) {
    int i = 0;
    if (probe_priv) {
        p[i++] = 0xFA; /* cli：特权指令，CPL3 执行必然 #GP，用来证明真的降权了 */
    }
    p[i++] = 0xB8; p[i++] = 1; p[i++] = 0; p[i++] = 0; p[i++] = 0; /* mov eax,1 */
    p[i++] = 0xBF; p[i++] = 1; p[i++] = 0; p[i++] = 0; p[i++] = 0; /* mov edi,1 */
    p[i++] = 0x48; p[i++] = 0xBE;                                   /* movabs rsi,msg */
    for (int k = 0; k < 8; k++) {
        p[i++] = (uint8_t)(msg_va >> (8 * k));
    }
    p[i++] = 0xBA;                                                  /* mov edx,len */
    p[i++] = (uint8_t)(len & 0xFF);
    p[i++] = (uint8_t)((len >> 8) & 0xFF);
    p[i++] = (uint8_t)((len >> 16) & 0xFF);
    p[i++] = (uint8_t)((len >> 24) & 0xFF);
    p[i++] = 0xCD; p[i++] = 0x80;                                   /* int 0x80 */
    p[i++] = 0xB8; p[i++] = 2; p[i++] = 0; p[i++] = 0; p[i++] = 0;  /* mov eax,2 */
    p[i++] = 0x31; p[i++] = 0xFF;                                   /* xor edi,edi */
    p[i++] = 0xCD; p[i++] = 0x80;                                   /* int 0x80 */
    p[i++] = 0xEB; p[i++] = 0xFE;                                   /* jmp $ */
    return i;
}

static void zero_page(uint64_t phys) {
    uint8_t *p = (uint8_t *)(phys + hhdm_offset());
    for (int i = 0; i < 4096; i++) {
        p[i] = 0;
    }
}

void proc_run_user(int probe_priv) {
    uint64_t code_phys = pmm_alloc_page();
    uint64_t stack_phys = pmm_alloc_page();
    if (code_phys == 0 || stack_phys == 0) {
        kprintf("[user] out of memory, cannot build address space\n");
        if (code_phys) {
            pmm_free_page(code_phys);
        }
        if (stack_phys) {
            pmm_free_page(stack_phys);
        }
        return;
    }

    zero_page(code_phys);
    zero_page(stack_phys);

    for (unsigned i = 0; i < sizeof(g_code); i++) {
        g_code[i] = 0;
    }
    int n = build_program(g_code, USER_CODE + MSG_OFFSET, (uint32_t)(sizeof(g_msg) - 1), probe_priv);
    for (unsigned i = 0; i < sizeof(g_msg) - 1; i++) {
        g_code[MSG_OFFSET + i] = (uint8_t)g_msg[i];
    }
    uint8_t *dst = (uint8_t *)(code_phys + hhdm_offset());
    for (int i = 0; i < 4096; i++) {
        dst[i] = g_code[i];
    }

    vmm_map_user(USER_CODE, code_phys);
    vmm_map_user(USER_STACK, stack_phys);

    /* 用户态进来的中断落在自己的栈上，不压在 shell 的递归深度上 */
    gdt_set_rsp0((uint64_t)g_syscall_stack + sizeof(g_syscall_stack));

    kprintf("[user] code  %p <- phys %p, %d bytes\n", (void *)USER_CODE, (void *)code_phys, n);
    kprintf("[user] stack %p <- phys %p, top %p\n",
            (void *)USER_STACK, (void *)stack_phys, (void *)USER_STACK_TOP);
    kprintf("[user] rsp0  %p (dedicated syscall stack)\n", (void *)gdt_rsp0());
    kprintf("[user] iretq -> cs=0x2b ss=0x33 rflags=0x202, dropping to CPL3\n");
    if (probe_priv) {
        kprintf("[user] program starts with cli: CPL3 must refuse it\n");
    }

    proc_enter(USER_CODE, USER_STACK_TOP, 0x202);

    /* 只有 exit 系统调用会走到这里，考题是回来以后 ring0 还完整 */
    vmm_unmap_user(USER_CODE);
    vmm_unmap_user(USER_STACK);
    pmm_free_page(code_phys);
    pmm_free_page(stack_phys);
    kprintf("[user] pages unmapped and freed, cr3 untouched: %p\n", (void *)read_cr3());
}

/* 调度器起来以后，用户程序不再是"借 ring0 跑一趟"，而是真任务：
 * 退出和被杀都交给 sched_exit，换栈离开，不会回到任何内核调用点。 */
void proc_kill(const char *why) {
    kprintf("\n[user] killed: %s\n", why);
    kfile_close_all(sched_current());
    if (keyboard_owner() != 0) {
        keyboard_set_owner(0); /* 死掉的任务不能把键盘带走 */
    }
    if (sched_on()) {
        sched_exit();
    }
    gdt_set_rsp0((uint64_t)kstack_top);
    proc_leave();
}

void proc_exit(int code) {
    kprintf("\n[user] exit(%d) accepted, ring3 is gone\n", code);
    kfile_close_all(sched_current()); /* 句柄、管道引用、写缓冲都在这里还掉 */
    if (keyboard_owner() != 0) {
        keyboard_set_owner(0);
    }
    if (sched_on()) {
        sched_exit();
    }
    gdt_set_rsp0((uint64_t)kstack_top);
    proc_leave();
}

/* 调度模式下的用户任务：每个 slot 一个 4 MiB 的地址窗口
 *   代码 = base, 消息 = base+0x800, 栈 = base+0x3ff000, rsp 从 base+0x400000 往下 */
int proc_spawn_user(const char *name, int slot) {
    uint64_t base = USER_CODE + (uint64_t)slot * 0x400000ull;
    uint64_t code_va = base;
    uint64_t stack_va = base + 0x3ff000ull;
    uint64_t stack_top = stack_va + 0x1000ull;

    uint64_t code_phys = pmm_alloc_page();
    uint64_t stack_phys = pmm_alloc_page();
    if (code_phys == 0 || stack_phys == 0) {
        kprintf("[user] out of memory, cannot build address space for %s\n", name);
        if (code_phys) { pmm_free_page(code_phys); }
        if (stack_phys) { pmm_free_page(stack_phys); }
        return -1;
    }
    zero_page(code_phys);
    zero_page(stack_phys);

    uint8_t *dst = (uint8_t *)(code_phys + hhdm_offset());
    for (unsigned i = 0; i < sizeof(g_code); i++) {
        g_code[i] = 0;
    }
    int n = build_program(g_code, code_va + MSG_OFFSET, (uint32_t)(sizeof(g_msg) - 1), 0);
    for (unsigned i = 0; i < sizeof(g_msg) - 1; i++) {
        g_code[MSG_OFFSET + i] = (uint8_t)g_msg[i];
    }
    for (int i = 0; i < 4096; i++) {
        dst[i] = g_code[i];
    }
    for (int i = 0; i < 4096; i++) {
        ((uint8_t *)(stack_phys + hhdm_offset()))[i] = 0;
    }

    vmm_map_user(code_va, code_phys);
    vmm_map_user(stack_va, stack_phys);

    kprintf("[user] %s: code %p <- phys %p, %d bytes\n", name, (void *)code_va, (void *)code_phys, n);
    kprintf("[user] %s: stack %p <- phys %p, top %p\n", name, (void *)stack_va, (void *)stack_phys, (void *)stack_top);

    int t = sched_spawn_user(name, code_va, stack_top);
    if (t < 0) {
        kprintf("[user] no free task slot for %s\n", name);
        return -1;
    }
    kprintf("[user] %s: task %d queued, cs=0x2b ss=0x33\n", name, t);
    return t;
}

/* 从当前任务的地址空间拷 len 字节到内核缓冲 */
static int user_mem(uint64_t uva, void *dst, uint32_t len) {
    uint64_t cr3 = read_cr3();
    uint8_t *d = (uint8_t *)dst;
    for (uint32_t i = 0; i < len; i++) {
        uint64_t pa = vmm_user_phys_at(cr3, uva + i);
        if (pa == 0) {
            return -1;
        }
        d[i] = *(const uint8_t *)(pa + hhdm_offset());
    }
    return 0;
}

static int user_mem_out(uint64_t uva, const void *src, uint32_t len) {
    uint64_t cr3 = read_cr3();
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0; i < len; i++) {
        uint64_t pa = vmm_user_phys_at(cr3, uva + i);
        if (pa == 0) {
            return -1;
        }
        *(uint8_t *)(pa + hhdm_offset()) = s[i];
    }
    return 0;
}

/* 系统调用里睡一觉：把返回地址退回 int 0x80 那条指令，让出 CPU。
 * 被调度回来时用户态会重新执行这条 int 0x80，等于"再调一次"，内核这边不用
 * 保存任何中间状态。 */
static void block_retry(struct regs *r, uint64_t chan) {
    r->rip -= 2;             /* CD 80：回来时用户态重发这次系统调用 */
    sched_block_from(r, chan); /* 进阻塞态，不在可运行集合里空转 */
}

void syscall_dispatch(struct regs *r) {
    switch (r->rax) {
    case 0: { /* read(fd, buf, len)：fd 0 是键盘，fd>=3 是文件或管道 */
        int fd = (int)r->rdi;
        uint64_t len = r->rdx;
        if (len > 4096) {
            len = 4096;
        }
        if (len == 0) {
            r->rax = 0;
            return;
        }
        if (fd == 0) {
            /* 谁读键盘，键盘就归谁：GUI 控制台在这一回合不碰输入 */
            keyboard_set_owner(sched_current() + 1);
            int c = keyboard_getchar();
            if (c < 0) {
                block_retry(r, KBD_CHAN);
                return;
            }
            keyboard_set_owner(0);
            unsigned char ch = (unsigned char)c;
            if (user_mem_out(r->rsi, &ch, 1) != 0) {
                r->rax = (uint64_t)-1;
                return;
            }
            r->rax = 1;
            return;
        }
        if (fd < 3) {
            r->rax = 0;
            return;
        }
        uint8_t *tmp = (uint8_t *)kmalloc(len ? len : 1);
        if (!tmp) {
            r->rax = (uint64_t)-1;
            return;
        }
        int is_pipe = kfile_kind(fd) == 1;
        int got = kfile_read(fd, tmp, (uint32_t)len);
        if (is_pipe && got == 0) {
            if (kfile_nonblock(fd)) {
                kfree(tmp);
                r->rax = 0; /* 非阻塞：没数据就直说 */
                return;
            }
            /* 暂时没数据：挂到这条管道的等待队列上，有写入时被叫醒 */
            kfree(tmp);
            block_retry(r, (uint64_t)kfile_pipe(fd));
            return;
        }
        if (got > 0 && user_mem_out(r->rsi, tmp, (uint32_t)got) != 0) {
            got = -1;
        }
        if (got < 0) {
            got = 0; /* 管道 EOF 对用户就是 0 字节 */
        }
        kfree(tmp);
        r->rax = (uint64_t)(int64_t)got;
        return;
    }
    case 3: { /* open(path, flags)：flags 1 = 写(建/截) */
        char name[40];
        if (user_str(r->rdi, name, sizeof(name)) <= 0) {
            r->rax = (uint64_t)-1;
            return;
        }
        r->rax = (uint64_t)(int64_t)kfile_open(name, (int)(r->rsi & 1));
        return;
    }
    case 4: /* close(fd) */
        r->rax = (uint64_t)(int64_t)kfile_close((int)r->rdi);
        return;
    case 5: { /* unlink(path) */
        char name[40];
        if (user_str(r->rdi, name, sizeof(name)) <= 0) {
            r->rax = (uint64_t)-1;
            return;
        }
        r->rax = (uint64_t)(int64_t)kfile_unlink(name);
        return;
    }
    case 1: { /* write(fd, buf, len)：fd 1/2 是控制台，>=3 是文件 */
        uint64_t len = r->rdx;
        if (r->rdi >= 3) {
            if (len > 4096) {
                len = 4096;
            }
            uint8_t *tmp = (uint8_t *)kmalloc(len ? len : 1);
            if (!tmp) {
                r->rax = (uint64_t)-1;
                return;
            }
            int is_pipe = kfile_kind((int)r->rdi) == 2;
            int rc = user_mem(r->rsi, tmp, (uint32_t)len);
            if (rc == 0) {
                rc = kfile_write((int)r->rdi, tmp, (uint32_t)len);
            }
            if (is_pipe && rc == 0) {
                /* 缓冲满了：等读端腾出空间 */
                kfree(tmp);
                block_retry(r, (uint64_t)kfile_pipe((int)r->rdi));
                return;
            }
            kfree(tmp);
            r->rax = (uint64_t)(int64_t)rc;
            return;
        }
        if (len > 512) {
            len = 512;
        }
        uint64_t done = 0;
        while (done < len) {
            /* 每任务独立地址空间：按当前 CR3 翻译，不能用内核 PML4 */
            uint64_t pa = vmm_user_phys_at(read_cr3(), r->rsi + done);
            if (pa == 0) {
                kprintf("[syscall] write: bad user pointer %p\n", (void *)(r->rsi + done));
                r->rax = (uint64_t)-1;
                return;
            }
            char ch = *(const char *)(pa + hhdm_offset());
            kputc(ch); /* fb_putc 在图形模式下会自己转到 Console 窗口里，这里不要重复 */
            done++;
        }
        r->rax = done;
        return;
    }
    case 6: { /* pipe(int fds[2]) */
        struct pipe *p = pipe_create();
        if (!p) {
            r->rax = (uint64_t)-1;
            return;
        }
        int rf = kfile_attach_pipe(p, 0);
        int wf = kfile_attach_pipe(p, 1);
        if (rf < 0 || wf < 0) {
            pipe_close_end(p, 0);
            pipe_close_end(p, 1);
            r->rax = (uint64_t)-1;
            return;
        }
        int pair[2];
        pair[0] = rf;
        pair[1] = wf;
        if (user_mem_out(r->rdi, pair, sizeof(pair)) != 0) {
            r->rax = (uint64_t)-1;
            return;
        }
        kprintf("[ipc] pipe created: read fd=%d write fd=%d\n", rf, wf);
        r->rax = 0;
        return;
    }
    case 7: { /* shm(key, pages) -> 用户地址 */
        uint64_t va = shm_attach((int)r->rdi, (uint32_t)r->rsi);
        r->rax = va;
        return;
    }
    case 8: { /* spawn(path, inherit_fd) -> 任务号；inherit_fd 落在子进程 fd 3 */
        char name[40];
        if (user_str(r->rdi, name, sizeof(name)) <= 0) {
            r->rax = (uint64_t)-1;
            return;
        }
        int fd = (int)r->rsi;
        int t = elf_run(name);
        if (t >= 0 && fd >= 3) {
            kfile_inherit(fd, t);
        }
        kprintf("[ipc] spawn %s -> task %d (inherit fd %d)\n", name, t, fd);
        r->rax = (uint64_t)(int64_t)t;
        return;
    }
    case 15: /* surface(w, h)：把一块像素内存映射到 0x7000000 */
        r->rax = (uint64_t)(int64_t)surface_create((int)sched_current(), (int)r->rdi, (int)r->rsi);
        return;
    case 18: { /* fs_list(buf, max)：把文件表按 "name size\n" 交给用户态 */
        int max = (int)r->rsi;
        if (max <= 0 || max > 8192) {
            r->rax = (uint64_t)(int64_t)-9;
            return;
        }
        uint64_t pml4 = sched_cr3((int)sched_current());
        if (!pml4 || !fs_ready()) {
            r->rax = (uint64_t)(int64_t)-1;
            return;
        }
        char tmp[4096];
        int n = 0;
        for (int i = 0; i < FS_MAX_FILES; i++) {
            struct qfs_entry *e = qfs_at(i);
            if (!e) {
                continue;
            }
            int len = 0;
            while (e->name[len] && len < 39) {
                len++;
            }
            if (n + len + 14 > 4000) {
                break;
            }
            for (int k = 0; k < len; k++) {
                tmp[n++] = e->name[k];
            }
            tmp[n++] = ' ';
            char num[16];
            int m = 0;
            uint32_t v = e->size;
            if (!v) {
                num[m++] = '0';
            }
            while (v) {
                num[m++] = (char)('0' + (v % 10));
                v /= 10;
            }
            while (m > 0) {
                tmp[n++] = num[--m];
            }
            tmp[n++] = '\n';
        }
        if (n > max) {
            n = max;
        }
        if (n && vmm_copy_to_user(pml4, r->rdi, tmp, (uint32_t)n) < 0) {
            r->rax = (uint64_t)(int64_t)-12;
            return;
        }
        r->rax = (uint64_t)n;
        return;
    }
    case 19: { /* fs_read(name, buf, len) */
        char name[41];
        uint64_t pml4 = sched_cr3((int)sched_current());
        if (!pml4 || !fs_ready() || user_str(r->rdi, name, 40) < 0) {
            r->rax = (uint64_t)(int64_t)-1;
            return;
        }
        struct qfs_entry *e = qfs_find(name);
        if (!e) {
            r->rax = (uint64_t)(int64_t)-3;
            return;
        }
        int len = (int)r->rdx;
        if (len > (int)e->size) {
            len = (int)e->size;
        }
        if (len > 4096) {
            len = 4096;
        }
        char buf[4096];
        int got = qfs_read_range(e, 0, buf, (uint32_t)len);
        if (got <= 0) {
            r->rax = (uint64_t)(int64_t)-4;
            return;
        }
        if (vmm_copy_to_user(pml4, r->rsi, buf, (uint32_t)got) < 0) {
            r->rax = (uint64_t)(int64_t)-12;
            return;
        }
        r->rax = (uint64_t)got;
        return;
    }
    case 20: { /* fs_stat(name) -> 大小，找不到给 -3 */
        char name[41];
        if (!fs_ready() || user_str(r->rdi, name, 40) < 0) {
            r->rax = (uint64_t)(int64_t)-1;
            return;
        }
        struct qfs_entry *e = qfs_find(name);
        r->rax = e ? (uint64_t)e->size : (uint64_t)(int64_t)-3;
        return;
    }
    case 16: /* screen_map(info)：帧缓冲整段映射到 0x8000000 */
        r->rax = (uint64_t)screen_map((int)sched_current(), r->rdi);
        return;
    case 17: /* screen_release() */
        screen_release((int)sched_current());
        r->rax = 0;
        return;
    case 13: /* set_nonblock(fd, on) */
        r->rax = (uint64_t)(int64_t)kfile_set_nonblock((int)r->rdi, (int)r->rsi);
        return;
    case 14: /* sleep(ms) */
        r->rax = 0;
        sched_sleep_from(r, r->rdi);
        return;
    case 11: { /* svc_register(name, fd)：把端点挂到名字上 */
        char name[24];
        if (user_str(r->rdi, name, sizeof(name)) <= 0) {
            r->rax = (uint64_t)-1;
            return;
        }
        r->rax = (uint64_t)(int64_t)kfile_register(name, (int)r->rsi);
        return;
    }
    case 12: { /* svc_connect(name) -> fd */
        char name[24];
        if (user_str(r->rdi, name, sizeof(name)) <= 0) {
            r->rax = (uint64_t)-1;
            return;
        }
        r->rax = (uint64_t)(int64_t)kfile_connect(name);
        return;
    }
    case 9: { /* sendfd(pipe_write_fd, fd)：把句柄塞给对面 */
        r->rax = (uint64_t)(int64_t)kfile_send((int)r->rdi, (int)r->rsi);
        return;
    }
    case 10: { /* recvfd(pipe_read_fd)：取对面的句柄，没有就阻塞 */
        int fd = kfile_recv((int)r->rdi);
        if (fd == -1) {
            block_retry(r, (uint64_t)kfile_pipe((int)r->rdi));
            return;
        }
        r->rax = (uint64_t)(int64_t)fd;
        return;
    }
    case 2: /* exit(code) */
        proc_exit((int)r->rdi);
        return;
    default:
        kprintf("[syscall] unknown nr %lu from cs=%p rip=%p\n",
                r->rax, (void *)r->cs, (void *)r->rip);
        r->rax = (uint64_t)-1;
        return;
    }
}
