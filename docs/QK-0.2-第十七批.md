# QK 0.2 (Basis) 第十七批：三层缺口一次补齐，微内核收口

本批按"机制层 / 硬件层 / 安全层"三层推进，目标是让 QK 落到一个能交出去的微内核状态：
内核只留机制，一切服务在 ring 3，安全上有硬的隔离，硬件上能读时钟、能枚举总线、能关机。

## 一、机制层

### 1. 内核不再有文件客户端

上一批收尾留了一个尾巴：`sys_spawn` 还要按名字从 QFS 读 ELF。本批直接砍掉。

- 新增 `tools/genblobtab.py`，扫描 `build/uc/*.qe` 生成 `build/uc/blobtab.c`：`struct kblob{name,start,end}` 数组 + `kblob_find(name,&len)`，符号来自 `objcopy -I binary` 的 `_binary_<name>_qe_start/end`。
- `Makefile` 删掉旧的四个 fsd/kbd/msd/wm blob 规则，改成 `EMBED_NAMES := $(UC_PROGS) hello spin fault`，全部程序一律内嵌；汇编程序先拷进 `build/uc/` 再内嵌。
- `kernel/elf.c` 删掉按名读盘的 `elf_load`，`elf_run(name)` 改成查内存表，新增 `elf_run_image(name, img, len)`。
- `kernel/file.c` 的 `kfile_open` / `kfile_unlink` 直接返回 `-38 ENOSYS`，`kfile_read/write/close` 只剩管道。
- `kernel/init.c` 改成 `kblob_find` + `blob_task(name, feed, feed_fd)`。
- `kernel/fsrpc.c` 里 `qfs_find` / `qfs_read_range` / `qfs_write_file` / `qfs_delete` / `qfs_mkfs` / `qfs_sync` / `qfs_at` / `qfs_mount_*` 全部删除，内核里没有任何代码再翻文件表。

结果：内核装载一个程序不需要 fsd 在场，也不碰磁盘。

### 2. 进程生命周期

`struct task` 增加 `parent`、`exit_code`、`prio`、`char args[64]`。

新增调度侧接口：`sched_parent` / `sched_exit_code` / `sched_exit_code_set` / `sched_reap` / `sched_wait_chan` / `sched_set_prio` / `sched_set_args` / `sched_args`。`sched_exit()` 存退出码并唤醒 `CHAN_CHILD(parent)`。

### 3. 优先级

`prio` 0..3，数字越大越优先。`sched_switch_from` 改成扫全部 `T_RUNNABLE` 取 `prio` 最大者，同优先级按原有顺序。`sys_setprio` 让任务自报身价。

### 4. futex

`sys_futex(addr, op, val, ms)`：op 0 = 值等于 `val` 就睡，op 1 = 叫醒。等待通道由用户地址、页表物理地址、固定前缀混出来，跨进程同一地址落到同一通道，不同进程不会误撞。`sched_wake` 现在也能叫醒 `T_SLEEPING` 且通道匹配的任务。

### 5. 参数、brk、ASLR

- `sys_spawn_image(img, len, args)`：把整份 ELF 从用户缓冲区拷进内核再装载，`args` 一行字符串落到 `task.args`，子进程用 `sys_args(buf, max)` 读。
- `sys_brk(addr)`：堆顶查询，按需分页，堆区间扩到 1 MiB（`USER_HEAP_END 0x3100000`）。
- 栈基址开机随机：`USER_STACK_TOP - rdtsc 低 8 位 × 4 KiB`（0..15 页），每次装载都不一样。
- `SCHED_TASKS` 12 → 20。

### 6. 新增系统调用

| 号 | 名字 | 作用 |
| --- | --- | --- |
| 23 | `spawn_image(img,len,args)` | 从内存镜像起进程，带参数 |
| 24 | `wait(tid,&code)` | 收尸，回 `(tid<<8|code)`，没收的就 `-11` |
| 25 | `setprio(p)` | 改自己优先级 |
| 26 | `futex(addr,op,val,ms)` | 用户态锁的基础 |
| 27 | `args(buf,max)` | 取 spawn 时带的参数 |
| 28 | `time(&v[7])` | 年 月 日 时 分 秒 星期 |
| 29 | `power(0/1)` | 关机 / 重启，只认 wm、init |
| 30 | `pci(buf,max)` | 总线枚举文本 |
| 31 | `cap_admin(&v)` | 取管理能力，只认 wm、init |
| 32 | `cap_check(v)` | 让内核替服务核验能力 |
| 33 | `brk(addr)` | 堆顶 |
| 34 | `fs_key(&v)` | 取写盘授权字，只认 fsd、wm、init |

## 二、硬件层

- `kernel/rtc.c`：CMOS 0x70/0x71，等 UIP 清零后连读，BCD 转二进制，处理 12/24 小时制。`time` 命令回的就是它。
- `kernel/acpi.c`：在 EBDA 与 `0xE0000` 找 RSDP，走 RSDT/XSDT 到 FADT，取 `PM1a_CNT_BLK` 与 `SLP_TYPa`。关机写 `SLP_TYPa<<10 | 1<<13`；重启先走 8042 `0xFE` 再 `0xCF9`。`main.c` 开机 `acpi_init()`。
- `kernel/pci.c`：0xCF8/0xCFC 扫 bus 0..7、slot 0..31、func 0..7，按多功能位决定是否继续扫，输出 `PCI bb:ss.f vvvv:dddd class cccc`。

实机（QEMU pc）枚举结果：`8086:1237` 主机桥、`8086:7000` ISA 桥、`8086:7010` IDE、`8086:7113` 电源管理、`1234:1111` 显示。

## 三、安全层

1. **NX / W^X**：`vmm.c` 打开 `EFER.NXE`，加 `PTE_NX` 与 `vmm_map_user_flags()`。ELF 按 phdr 的 `PF_W` / `PF_X` 决定页属性：代码页只读可执行，数据页可写不可执行。栈、堆、共享窗口一律 NX。
2. **SMEP**：`CPUID.1:ECX[7]` 支持就置 `CR4[20]`，内核态执行用户页直接 `#PF`。QEMU 6.2 的 TCG 不暴露这一位，测试机上会打印 `smep: cpu does not expose it, skipped`；真实机器（VMware / 物理机）会打印 `smep on`。
3. **栈保护**：内核与用户程序都开 `-fstack-protector-strong -mstack-protector-guard=global`。`kernel/stackguard.c` 提供 `__stack_chk_guard`（初值非零，`stackguard_init()` 用 TSC 换随机值）与 `__stack_chk_fail()`（直接 `panic("stack smashing detected")`）；用户态由 `libc.c` 提供同名的守卫与失败处理（打一行字后 `exit(127)`）。
4. **硬编码口令下线**：`fsd.c` / `wm.c` 里写死的 `FS_ADMIN_TOKEN 0x5A17` 全部删除，改成开机向内核领 `sys_fs_key()`。值来自 `cap_init()` 的 xorshift64* 派生、裁到 16 位、只在 fsd / wm / init 之间可见，不打印、不进日志、每次开机都不同。

## 四、本批修的错

- **W^X 把 wm 打死了**。第一版按 phdr 给页上权限，结果 `wm.qe` 一启动就连续 `PAGE FAULT err=0x7`（用户态写只读页），init 反复重启界面。根因是用户链接脚本把所有东西塞进一个 PT_LOAD，`.data` / `.bss` 落在代码段尾页里，被映射成只读。修法两条：`boot/usr/usr.ld` 把 `.text` / `.rodata` 与 `.data` / `.bss` 按 4 KiB 对齐切开，变成两个 PT_LOAD；段映射按 phdr 的 `PF_W` / `PF_X` 分别给 `RW` / `X`。
- **授权字位宽不齐**。`fsreq.flags` 只有低 16 位放令牌，内核却派了个 32 位随机值，fsd 拿整值比较永远不等，写盘全部 `-13 EACCES`。改成内核直接把值裁到 16 位（避开 0 和 0xFFFF），fsd 比较时也 `& 0xFFFF`。
- **PCI 文本里的 `\n` 是字面量**。`kernel/pci.c` 里写成了 `"\\n"`，界面上把反斜杠吞掉、只显示成 `N`，五条设备信息糊成一行。改成真正的换行。
- **`fs_call` 被误删**。清 `qfs_*` 薄壳时把它一起删了，`fs_list` 链接失败；补回一个只服务于 `fs_list` 的瘦包装。

## 五、验证

`tools/qrun.py` 一条链一条链跑，串口日志零 `PAGE FAULT`、零 `stack smashing`：

- `ls` → 17 个文件（b16 行为保持）
- `time` → `RTC 2026-12-19 06:57:28`（CMOS 原值，UTC）
- `pci` → 5 条设备
- `write t9.txt hello` + `cat t9.txt` → 回读 `HELLO`（授权字链路通）
- `tasks` → `0 BOOT / 1 INIT / 2 FSD / 3 KBDSVC / 4 MOUSED / 5 WM`

`tools/qrun.py` 顺带加了 `--cpu` 参数，方便换 CPU 模型验 SMEP。

## 六、还没做（如实记账）

- `futex` 只做了睡与叫，`ms` 超时参数接受但未启用（没有定时唤醒队列）。
- `sys_setprio` 只作用于调用者自己，不能替别的任务调优先级。
- `run FILE` 仍然走老的 `sys_spawn`；"读整份镜像 → `spawn_image` 带参数"的通路已经在内核里，但 wm 还没接。
- wm 还没有对子进程 `wait` 收尸，死掉的任务要等 init 统一处理。
- SMAP、KASLR（内核基址随机化）、SMP、APIC/IOAPIC、USB、AHCI DMA、网卡一个都没动。本批的"三层补齐"指的是上一批列出的缺口清单，不是整个现代内核的特性面。
- 图形化留给上层：内核里没有一行绘制代码，`wm.qe` 是纯粹的 ring 3 客户端。

© 2026 Quiddre (LZM). All Rights Reserved. 30 年不闭源。
