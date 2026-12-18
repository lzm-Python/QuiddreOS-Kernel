# QK 0.2 第五批：内核堆、独立地址空间、文件系统写路径、用户态 libc

这一批不加图形，只补内核该有的四件事。前三块是内核能力，第四块让"用 C 写用户程序"变成可能，
顺带把文件系统从只读变成读写。

## 一、内核堆 `kernel/heap.c`

- 虚拟区固定在 `0xffff900000000000`（`VMM_HEAP_BASE`），与内核映像、HHDM 的 PML4 索引都不重叠。
- 物理页按需从 `pmm_alloc_page()` 拿，`vmm_map_kernel()` 一页一页接上去，`g_end` 往后推。
- 块头 32 字节：`size`（不含头）、`free`、`next`/`prev`；首次适配，`kfree` 时前后相邻就合并。
- `kmalloc` 的循环是"扫描 → 装不下就长一页 → 再扫"，所以一个大请求连长八页也能满足。
  第一版写成只长一页就重扫一次，9608 B 的 `fsw.qe` 直接返回 0，是这一批唯一一个当场暴露的 bug。
- 上限 32 MiB。物理页永不归还——回收只到"块"这一级，对内核足够。

启动日志：`[boot] kernel heap at 0xffff900000000000, 4 KiB mapped`；`info` 里多一行 heap。

## 二、每任务独立地址空间

- `vmm_new_space()`：新建一张 PML4，把 HHDM 巨页、内核堆、`PML4[511]`（内核映像走这里）三类条目
  复制过去，下级表共享。也就是说每个任务有自己的用户区，内核区仍然同一份。
- `vmm_map_user_at(pml4, va, pa)` / `vmm_user_phys_at(pml4, va)`：显式指定地址空间的映射与翻译。
- `vmm_copy_from_user` / `vmm_copy_to_user(pml4, ...)`：逐页拷，跨页安全。
- `struct task` 增加 `cr3`：0 表示内核地址空间，非 0 是任务自己的 PML4 物理地址。
  `sched_switch_from` 在 `switch_to` 之前比对 `read_cr3()` 与目标任务的 cr3，不一致就 `write_cr3`。
- `elf.c` 改成：整个文件先 `kmalloc` 进内核堆 → `vmm_new_space()` → 按 `PT_LOAD` 逐页
  `vmm_map_user_at` → 三页栈 → `sched_spawn_user` → `sched_set_cr3`。
- 系统调用里的用户指针翻译一律改成 `vmm_user_phys_at(read_cr3(), ...)`。原来写死内核 PML4，
  换了地址空间以后 `write` 立刻报 `bad user pointer 0x1000023`——这是第二个当场暴露的 bug。

### 按需分页

`isr_dispatch` 里 CPL3 的 #PF 不再无条件杀进程：

- 地址落在两条栈各自往下的 64 KiB 窗口里，或落在用户堆 `0x3000000..0x3040000`，
  且 `err & 1 == 0`（不是权限错）→ 分配一页、清零、带 U 位映射，`iret` 回去重跑那条指令。
- 其它情况照旧打印 `PAGE FAULT at ...` 并杀进程。

验证程序 `boot/usr/fault.S`：往 `0x1ff1000`（没映射的栈页）和 `0x3000000`（用户堆）各写一个值，
再读回来比对，最后打印两行。日志里能看到它没被杀、值也没丢。

## 三、文件系统写路径

- `ata.c`：`ata_write()`（命令 0x30 WRITE SECTORS）、`ata_flush()`（0xE7 FLUSH CACHE）。
  写一个扇区后要等 BSY 落下再发下一条命令，否则 PIO 周期被插队。
  这里踩了个老坑：`wait_status(mask, want, spins)` 的语义是"BSY 落下且 `(s & mask) == want`"，
  写成 `wait_status(0, ST_BSY, ...)` 永远不成立，一直超时到返回 -3。正确写法是 `wait_status(0, 0, ...)`。
- `qfs.c`：`qfs_write_file()` / `qfs_delete()` / `qfs_sync()` / `qfs_mkfs()`。
  - **没有空闲位图**：QFS 每个文件是一段连续扇区，文件表本身就是占用表。分配时按 `start` 扫空隙，
    第一次够大就落（`find_free_run`）。表最多 128 项，这点开销比维护位图再加一致性检查划算。
  - 覆盖同名文件时，新长度装得下就原位写，装不下才重新找区间。
  - `qfs_sync()` 重算 `file_count`、写回扇区 1..16 的文件表与扇区 0 的超级块，再 flush。
  - 内存后端（ISO 里的 limine 模块）是只读的，写操作直接返回 -1。
- 控制台新命令：`write FILE TEXT`（建/覆盖）、`mkfs`（把 ATA 盘格式化成空 QFS1）。

持久化验证 `tools/smoke06.py`：同一块盘开两次机。第一次 `run fsw.qe` 写 682 B 的 `t1.txt`，
关机；第二次不换盘直接开，`ls` 里出现 `t1.txt 682 B`，`cat t1.txt` 内容和写进去的一字不差。

## 四、用户态最小 libc 与 C 用户程序

`boot/usr/c/`：

- `crt0.S`：`_start` 清 `rbp`，`argc/argv` 传 0（内核 iret 过来只给栈），`call main`，把返回值交给 `exit`。
- `libc.c`：`int 0x80` 包出 `write/read/open/close/unlink`；
  `printf`（`%d %u %x %p %c %s %%`，支持 `%0Nd` 补零与 `l` 长度）、`puts`、`putchar`；
  `malloc` 是从 `0x3000000` 起往上顶的 bump 指针，`free` 空实现，页由内核 #PF 补；
  `strlen/strcmp/strcpy/memcpy/memset`。
- `fsw.c`：只用我们自己的 syscall 跑一遍 open→write（三行文本 + 600 字节 `malloc` 缓冲）→close→
  重新 open→read→打印→close，再建一个 `t2.txt` 立刻 `unlink`，最后 `unlink nope.txt` 确认负返回。

系统调用表现状（`proc.c syscall_dispatch`）：

| nr | 名字 | 说明 |
|----|------|------|
| 0 | read(fd, buf, len) | fd=0 暂无键盘，返回 0；fd≥3 走 `kfile_read` |
| 1 | write(fd, buf, len) | fd 1/2 写控制台；fd≥3 攒进堆缓冲 |
| 2 | exit(code) | 杀当前任务，回调度器 |
| 3 | open(path, flags) | flags 1 = 建/截写，0 = 读 |
| 4 | close(fd) | 写模式在关的时候一次性刷盘 |
| 5 | unlink(path) | 清表项 + 重写表 |

文件描述符层 `kernel/file.c`：8 个槽（fd 从 3 起），写模式在堆里攒数据、`close` 时调
`qfs_write_file` 一次落盘。QFS 文件是连续扇区，边写边扩会反复搬家，攒齐再落最省事，
也不会留半截文件。

## 构建

`make iso` 现在会先编 `boot/usr/*.S`（汇编用户程序）再编 `boot/usr/c/*.c`（C 用户程序），
两批产物分别落在 `build/usr/` 与 `build/uc/`，一起打进 `build/qfs.img`。

`run fsw.qe` 在控制台里直接跑，输出：

```
[fsw] libc up: printf works, malloc is a bump pointer at 0x3000000
[fs] open t1.txt fd=3 wo
[fsw] open t1.txt = 3
[fs] close t1.txt, 682 bytes -> written
[fsw] close t1.txt = 0
...
[fsw] done, exit(0)
```

## 产物

- `qk.elf` / `qk.iso`（含 `fsw.qe`、`fault.qe`、`hello.qe`、`spin.qe`、`readme.txt`）
- `build/qfs.img` 16 MiB
- 截图：`build/s5-15-write.png`、`s5-18-mkfs.png`、`s6-2.png`（重启后 ls）、`s6-3.png`（重启后 cat）
