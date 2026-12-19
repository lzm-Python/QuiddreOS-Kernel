# QK 0.2 (Basis) 第十八批：把上一批留下的口子全部缝上

第十七批收尾时留了六条"还没做"。本批逐条处理，能做的做完，做不了的给出准确原因，不再挂账。

## 一、futex 超时真的能用了

`sys_futex(addr, op, val, ms)` 的 `ms` 以前只是收下不用，现在接进了调度器：

- 任务上加 `futex_state`（0 没在等 / 1 等着的 / 2 被叫醒 / 3 超时）与 `timed` 标记。
- `sched_block_timed_from(r, chan, ms)`：带超时的阻塞。到点后由 `sched_switch_from` 的扫描把任务放回 `T_RUNNABLE`，并记 `futex_state = 3`。
- `sched_wake` 命中通道时，如果这个任务正在等 futex，记 `futex_state = 2`。

**关键坑**：futex 最初是"阻塞返回后直接写 `r->rax` 就 `return`"。实测第一次调用拿回来的返回值是 `26`——也就是系统调用号本身。原因是阻塞恢复走的是另一条返回路径，那个栈帧里的 `rax` 仍是进入时的值，`r->rax` 的写入不生效。

正确姿势和管道读一样：**醒过来重发这次系统调用**。`r->rip -= 2`（`int $0x80` 是 `CD 80` 两字节），下一次进来时先看 `futex_state`：

- 是 2（被叫醒）→ 清标记，返回 0；
- 是 3（超时）→ 清标记，返回 `-11 EAGAIN`。

这样返回值一定落在真正会 iret 的那一帧里，不再丢。修完连跑两轮，300ms 与 5000ms 都稳定回 `-11`。

用户态 `sc6` / `sc4` 的内联汇编也顺手从 `"=a"(r) : "a"(n)` 改成 `"+a"(rax)` 加 `"rcx","r11"` clobber，避免编译器和调用号抢同一个寄存器。

## 二、setprio 能管别人了

`sys_setprio(tid, prio)`：`tid <= 0` 表示自己，随便改；`tid` 指向别的任务时要求调用者持有管理能力（名字是 `wm` / `init`），否则返回 `-1 EPERM`。`prio` 夹在 0..3。

## 三、wm 的 run 走 spawn_image，带参数，还收尸

以前 `run FILE` 走内核按名装载，镜像必须嵌在内核里。现在：

1. wm 用 `fs READ` 按 3000 字节分块把整份 `.qe` 读进自己的 64 KiB 缓冲；
2. `sys_spawn_image(img, len, args)` 交给内核装载，`args` 是 `run FILE 后面那串`；
3. 子进程用 `sys_args(buf, max)` 取参数。

收尸也补上了：wm 主循环每圈调 4 次 `sys_wait_nb(-1, &code)`（`syscall 24` 的 `rdx != 0` 就是非阻塞），收一个就打印一行 `EXIT TASK nn CODE xx`。

`run hi.qe` 实测：`TASK 06` → hi 的三行经 console 服务进终端 → `EXIT TASK 06 CODE 00`。

## 四、SMAP

`vmm.c` 加 `enable_smap()`：`CPUID.(7,0):EBX[20]` 支持就置 `CR4[21]`，不支持打印 `smap: cpu does not expose it, skipped`。

SMAP 能不能开，取决于内核有没有偷偷碰用户页。本内核在这件事上本来就干净：`vmm_copy_to_user` / `vmm_copy_from_user` 全部走"用户虚拟地址 → 物理地址 → HHDM"的路子，访问的是 supervisor 页；`fsrpc.c` 的窗口读写也是按页拼 HHDM 物理地址。所以打开 SMAP 不需要满天飞 `stac` / `clac`，`stac()` / `clac()` 宏备着但用不上。

QEMU 6.2 的 TCG 不暴露 SMAP，和 SMEP 一样在测试机上跳过，真机才会看到 `smap on`。

## 五、新增自检程序 fut.qe

`boot/usr/c/fut.c` 进 `UC_PROGS`，随镜像内嵌：

- `futex` 等 300ms → 回 `-11`
- `futex` 等 5000ms → 回 `-11`
- `setprio(0, 3)` → 回 3
- `args` → 长度 0
- `brk(0)` → `0x3100000`

`run fut.qe` 的输出就是本批的验收证据。

## 六、做不了的，和为什么

- **内核基址 KASLR**：工程里的 `limine.h` 是老版本，没有 `LIMINE_KASLR_REQUEST`；内核也不是 PIE 链接（`linker.ld` 固定 `0xffffffff80000000`）。要做真 KASLR，得换新 limine 头、改 `-fPIE` + 自重定位、再验一遍 BIOS/UEFI 两条启动链，属于独立一批的活。本批只保证已有的随机化在：用户栈基址、能力值、写盘授权字、栈守卫都是开机随机的。
- **SMP**：要 APIC + IOAPIC + 多核启动序列，先把 8259 拆掉；这是 0.3 的第一件事，不是收尾。
- **USB / AHCI DMA / 网卡**：三个都是驱动工程，各自要 DMA 描述符、队列、超时恢复，跟"补齐内核缺口"不是一回事。
- **APIC/IOAPIC**：本轮没动，系统仍在 8259 + PIT 上跑。理由同上：它是 SMP 的前置，单独做只是把能用的换成更复杂的。

## 七、验证

一条链：开机 → wm 桌面（无 PAGE FAULT、无 stack smashing）→ `run hi.qe`（spawn_image + 收尸）→ `run fut.qe`（futex 超时 / setprio / args / brk）→ `time` / `pci` / `write` + `cat` / `tasks` 全部照旧。

© 2026 Quiddre (LZM). All Rights Reserved. 30 年不闭源。
