# QK 0.2 (Basis) 第十九批：把缺口清账

这一批的目标是"能补的全补上，补不了的写清楚为什么"，不再留一张空头缺口清单。

## 一、中断从 8259 换到 APIC / IOAPIC

- `acpi.c` 新增 `acpi_madt()`，解析 MADT：本地 APIC 地址、IOAPIC 地址与 GSI 基址、ISA 中断源覆盖表（IRQ→GSI）。
- 新文件 `apic.c`：LAPIC 打开（SVR=0x1FF）、LVT 全屏蔽、IOAPIC 逐条路由（`apic_route_irq`）、`apic_eoi()` 走 LAPIC 的 0xB0。
- `idt.c`：`irq_register` 在 APIC 模式下改走 IOAPIC，不碰 8259 的屏蔽字；EOI 分支按模式分流。
- `vmm.c`：新增 `vmm_map_mmio(phys,len)`，把 MMIO 物理页映射到 `VMM_MMIO_BASE` 的独立 64 KiB 槽位（PCD 关缓存、NX），并让每个用户地址空间共享这一段 PML4 项——中断在用户 CR3 下也要能写 LAPIC。
- 实测：`[apic] lapic 0xfee00000 ioapic 0xfec00000, 24 lines, gsi base 0, irq0->gsi2`，键盘、鼠标、定时器全部正常，`--cpu qemu64` 与 `-cpu Skylake-Client` 都能起。

踩过的两个坑记在这儿，免得下次重犯：

1. `vmm_map_mmio` 早期用 `base = VMM_MMIO_BASE + (phys & 0xFFFFF)`，IOAPIC 又被硬加了 0x1000 偏移，结果写到没映射的第二页，开机 tick 0 就 page fault。改成"每次调用领一个 64 KiB 槽、返回槽首地址"，调用方不再自己做偏移。
2. 用户页表只共享了 HHDM / 堆 / 内核映像三段 PML4 项，MMIO 那段忘了共享。APIC 初始化全在内核 CR3 下完成，看不出问题；一到第一次时钟中断（用户 CR3）写 EOI 就 `cr2=0xffffb000000000b0`。补上 `np[(VMM_MMIO_BASE>>39)&511] = kp[...]` 即好。

## 二、内核自旋锁

`k.h` 里加了 `spin_t`、`irq_save/irq_restore`、`spin_lock/spin_unlock`、`spin_lock_irq/spin_unlock_irq`。当前是单核，实现为"关中断 + 原子测试置位"，语义已经是多核可用的形状，等 SMP 起来只需换掉关中断那一半。

先落地到最要紧的地方：内核堆（`kmalloc/kfree`）全程持锁。原来 `kmalloc` 在多任务下并发增长堆链表是有隐患的。

## 三、dmesg 环形日志

- `format.c` 的 `kputc` 在写串口的同时记进 8 KiB 环（`g_log/g_log_head/g_log_used`），新增 `klog_read(buf,max)` 只取最新的一段。
- 新系统调用 35 `klog(buf,max)`：把环里的尾巴拷到用户态，返回字节数。`wm` 加了 `dmesg` 命令。
- 踩坑：`malloc(4096)` 拿到的是没碰过的堆页，内核 `copy_to_user` 走页表发现 `pa==0` 直接返回 -1，界面显示 `DMESG: EMPTY`。最后选了不动页表的做法——用户态先 `memset` 把页碰热，内核只做纯拷贝。中间试过在 `copy_to_user` 里按需补页，结果整个 wm 起来后黑屏（补页路径和用户页表共享关系打架），已回退。

## 四、匿名 mmap / munmap

- 新系统调用 36 `mmap(len, prot)`：在 `USER_MMAP_BASE..USER_MMAP_END`（0x4000000..0x8000000，64 MiB）里找连续空洞，立即补零页并映射；`prot` bit0 读、bit1 写、bit2 执行（执行位才清 NX）。
- 新系统调用 37 `munmap(addr,len)`：逐页摘 PTE、还物理页，返回归还页数。
- `vmm.c` 新增 `vmm_unmap_in(pml4, virt)`，能在指定地址空间里摘页（原来的 `vmm_unmap_user` 只认内核页表）。
- `wm` 加了 `mmap` 命令做自检：`MMAP AT 0000000004000000 / MMAP RW OK / MUNMAP PAGES 3`。

## 五、线程

- `sched_spawn_thread(name, entry, stack, arg)`：新任务直接继承父任务的 CR3（不新建地址空间），`shared_space=1`，入口参数走 `rdi`。
- 系统调用 40 `thread(entry, stack, arg)` 返回任务号。
- 自检程序 `thr.qe`：`sys_mmap` 出 2 页当线程栈，线程写共享变量后 `exit`，主线程睡等到标志位，校验共享内存与 uid 一致。实测 `THR SPAWNED AS TASK 7 / THR SHARED MEM OK`。

## 六、凭证：uid / setuid

- 任务结构加 `uid`：内核与 init 派生的系统进程是 0，其余默认 1000（`spawn` 继承父任务）。
- 系统调用 38 `getuid`、39 `setuid`：非 0 身份只能"保持自己"，不能升权。
- 实测：`THR UID 0` → `SETUID 1000 -> 0, NOW 1000` → `THR ESCALATE DENIED`。

## 七、信号（第一版：终止型）

- 系统调用 41 `kill(tid, sig)`。非 0 身份只能杀同 uid 的任务。
- 当前只实现终止型语义：`SIGKILL(9)` / `SIGTERM(15)` 直接把目标任务置为 DEAD、退出码 128+sig，并叫醒它的父进程收尸；其它信号收下不递送（没有用户态 handler，也没有信号栈）。
- 这条要写明白：这是"能杀进程"的信号，不是 POSIX 信号。用户态 handler、屏蔽字、待决队列都还没做。

## 八、TSC 时钟

- 系统调用 42 `clock()` 返回 `rdtsc`，上层自己算差值。`thr.qe` 用它量线程唤醒延迟：`THR TSC DELTA 12`（毫秒）。
- 内核启动期用 PIT 校准 TSC 频率的代码试过：`kmain` 阶段中断还没开、tick 不动，量不出来，已移除调用，函数留在 `timer.c` 备后续放到 init 任务里跑。

## 九、资源上限

| 项 | 旧 | 新 |
|---|---|---|
| 文件表 FS_MAX_FILES | 128 | 512 |
| 单任务句柄 MAX_FD | 8 | 16 |
| 管道数 MAX_PIPES | 16 | 32 |
| 管道容量 PIPE_BYTES | 4096 | 8192 |
| 任务槽 SCHED_TASKS | 20 | 32 |

顺手修了个真 bug：`file.c` 的 `FD_TASKS` 写死 12，而任务已有 20 个槽，任务 12 以后一开 fd 就越界。现在 `FD_TASKS` 直接跟 `SCHED_TASKS` 走。

## 十、这一批明确没做、以及为什么

- **SMP 真启动 AP**：MADT 已经能给出 APIC ID 列表，但没有 AP 引导（INIT-SIPI-SIPI）、没有 per-CPU 段、没有 per-CPU 调度队列。核多了会抢同一个 `g_current`，得先把调度器改造成 per-CPU 才能开。现在按单核跑，`-smp >1` 不承诺。
- **ATA DMA / 中断 I/O**：ATA 现在是用户态 fsd 用 PIO 轮询（`gdt.c` 只放行 0x1F0..0x1F7 与 0x3F6..0x3F7）。上 UDMA 要 PRDT、Bus Master 寄存器、IRQ14 与用户态等待管道一整套，属于"要新写一个块设备子系统"，不是补丁级改动。
- **USB**：没有 xHCI/EHCI 驱动，也没有 USB 栈（枚举、描述符、HID 类驱动）。键盘鼠标走的是 PS/2。
- **网卡**：没有 PCI 网卡驱动，没有 ARP/IP/UDP/TCP。`pci` 命令只能枚举。
- **KASLR**：硬阻塞。工程的 `limine.h` 是老版本，没有 `LIMINE_KASLR_REQUEST`；内核链接在固定基址 `0xffffffff80000000` 且非 PIE。要做必须换新 limine 头 + `-fPIE` + 自重定位 + 重验 BIOS/UEFI 两条链。
- **VFS 路径树**：文件系统仍是单层命名空间（名字 40 字节、无目录、无挂载点）。真做目录要改 QFS 格式与 fsd 协议，属于 0.3 的活。
- **SMEP/SMAP 真机验证**：QEMU 6.2 TCG 不暴露这两位，日志里是 `skipped`。只有 VMware 实机能验。

## 十一、产物

- `qk.iso` 21712896 B、`qk.elf` 581856 B
- 17 个 `.qe`（新增 `thr.qe`）
- 内核源 29 个 `.c`（新增 `apic.c`）
