# QK 0.2 (Basis) 第二十批：内核实修 + 桌面壳

日期：2026-12-19

## 一、审计出的四条问题，全部修掉

1. `vmm_user_phys_at()` 只看 PTE 的 P 位，不看 U 位。用户 CR3 里同时挂着内核堆和 MMIO 段，
   ring3 只要把内核虚拟地址传给 read/write 就能读写内核内存。
   现在末尾加 `if ((e & PTE_U) == 0) return 0;`，非用户页一律拒绝。
2. `sched_exit()` 原来只判 `if (g_tasks[me].cr3)` 就 `vmm_destroy_space()`，
   线程退出会把父进程的地址空间拆了。现在加 `&& !g_tasks[me].shared_space`。
3. `FS_MAX_FILES` 名不副实：k.h 写了 512，fsrpc.c 里还留着 128 的本地宏，fsd.c 也是 128。
   现在 fsd.c 的 `QFS_TABLE_LEN` 16→64、`QFS_MAX_FILES` 128→512、`QFS_DATA_SEC` 64→128，
   fsrpc.c 删掉本地宏，tools/mkfs_qfs.py 同步改布局。文件表 512 项是真的了。
4. 编译告警清零：删 `apic.c` 的死函数 `lapic_read`、`vmm.c` 的残留 `ensure_user_page`、
   `wm.c` 的无人用 `slen/top`，`sched_exit` 的 noreturn 路径改成死循环 + `__builtin_unreachable()`。
   现在整盘编译零警告。

## 二、QFS 新布局

| 项 | 旧 | 新 |
|---|---|---|
| 文件表扇区 | 1..16 | 1..64（512 项 × 64 B = 32 KiB） |
| 数据区起始 | 64 | 128 |
| 最大文件数 | 128 | 512 |

改布局后必须 `rm build/qfs.img qk.iso` 再 `make iso`，否则会拿旧盘启动。
重建后启动日志：`[fs] service ready: QEMU HARDDISK, 19 files`，`ls` 正常列出 19 个文件。

## 三、图形化界面：桌面壳（跑在用户态 wm.qe，内核不带界面）

内核仍然只管调度、内存、IPC，一行绘制代码都没有。界面全部在 ring3 的 wm.qe 里：

- 桌面：4 个图标（TERMINAL / INPUT / SYSTEM / SELFTEST），双击打开。
- 任务栏：START 按钮、两个任务按钮（点击最小化/恢复）、右侧时钟（按东八区显示）。
- 开始菜单：7 项 —— TERMINAL / INPUT MONITOR / TASK LIST / KERNEL DMESG / MMAP TEST /
  SELFTEST (THR.QE) / QUIT WM。
- 窗口：可拖动、可最小化，标题栏右侧红点为最小化按钮。
- 命令行新增 `menu`（开关开始菜单）、`desk`（最小化所有窗口看桌面）。

启动画面：`QUIDDRE VEK OS 0.2 - DESKTOP SHELL`。

## 四、构建与启动

```bash
source /home/user/local/env.sh
rm -f build/qfs.img qk.iso
make iso
```

产物：`qk.iso`（21716992 B）、`qk.elf`（586360 B）。QEMU 与 VMware 均可直接引导。

## 五、VMware 实机验证（这次是真机第一次跑起来）

VMware 上第一版直接 #GP 死在 ACPI：XSDT 的条目是 8 字节，但循环按 4 字节步进，
相邻两项被拼成 0x3feeecd800000000 这种垃圾地址去读签名 → 向量 13。
QEMU 上因为表项高 32 位恰好是 0 才侥幸没炸。修法：XSDT 步进 8、RSDT 步进 4，
表项地址必须在低 4 GiB 内，EBDA 段值超过 0xA0000 直接丢弃。

第二轮暴露出显示性能：帧缓冲是 MMIO，UC 逐像素写，1280x800 一帧画不完，
画面只能看到零碎几块。两处一起改：
- 内核把 IA32_PAT 的第 4 项设成 WC（write-combining），帧缓冲页走 PTE_PAT 映射；
- wm 改成离屏画布：在普通内存里画完一帧，再一次 blit 给显存。

第三轮是时钟：VMware 默认 RTC 跟主机本地时间走，wm 再 +8 就跑到第二天。
在 vmx 里写 `rtc.diffFromUTC = "0"` 让 RTC 走 UTC，界面按东八区显示，
实机时钟与主机一致。

## 六、本批边界

仍然不做：SMP 启 AP、ATA DMA/IRQ14、USB、网卡、KASLR、VFS 目录树、fork/COW、
mprotect、文件映射型 mmap、完整信号。这些在第十九批文档第十节已经说明原因。

---
© 2026 Quiddre (LZM). All Rights Reserved. 30 年不闭源。
