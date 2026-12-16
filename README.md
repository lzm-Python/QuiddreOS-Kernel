# Quiddre Kernel (QK)

Quiddre 自研微内核。从零写的 x86_64 内核，不复用 Linux 代码，只借鉴其分层思路。

当前版本：**QK 0.1 "Origin"** — 可引导的最小内核骨架。

## 0.1 已具备

- Limine 引导（BIOS + UEFI 双栈），直接进入 64 位长模式
- 自建 GDT / IDT，异常向量 0-31 全部接管，CPU 异常落到 panic 并打印完整寄存器
- 8259A PIC 重映射，PIT 1000 Hz 时基，PS/2 键盘中断
- 串口 COM1 输出（115200 8N1）与帧缓冲文字终端（8x16 位图字体，深色主题）
- 物理页位图分配器，按 Limine 内存映射初始化，自动保留低 1 MiB 与内核自身
- 内置极简 shell：`help` / `info` / `clear` / `halt` / `fault`

## 构建

依赖：clang、ld.lld、nasm、xorriso、qemu-system-x86_64、python3-pil、fonts-dejavu-core

```
sudo apt-get install -y clang lld nasm xorriso qemu-system-x86 mtools dosfstools python3-pil fonts-dejavu-core
sh tools/fetch-limine.sh   # 首次拉取 Limine 引导器与头文件
make                        # 生成 qk.elf
make iso                    # 生成 qk.iso（BIOS+UEFI 可引导）
make run                    # QEMU 无界面启动，串口直接打到终端
make run-gui                # QEMU 带窗口启动，可看帧缓冲
```

冒烟测试（自动启动、截屏、模拟按键、抓串口日志）：

```
python3 tools/smoke.py
```

产物在 `build/`：`shot-boot.ppm`、`shot-info.ppm`、`shot-fault.ppm`、`serial.log`。

## 目录

```
boot/limine/       引导器二进制与安装工具（fetch-limine.sh 拉取，不入库）
boot/limine.conf   引导菜单（单入口，超时 0 秒）
kernel/main.c      入口、启动顺序、内置 shell
kernel/k.h         内核公共声明
kernel/io.h        端口与指令封装
kernel/gdt.c       全局描述符表
kernel/idt.c       IDT、PIC 重映射、IRQ 分发
kernel/isr.asm     中断桩（含错误码变体）与描述符加载
kernel/pmm.c       物理页位图分配器
kernel/fb.c        帧缓冲文字终端
kernel/format.c    kprintf（串口与屏幕双写）
kernel/serial.c    COM1
kernel/timer.c     PIT
kernel/keyboard.c  PS/2 键盘
tools/genfont.py   从 TTF 生成 8x16 位图字体头
tools/smoke.py     QEMU 冒烟测试
tools/fetch-limine.sh 拉取并编译 Limine
docs/QK-0.1-设计.md 设计说明
```

字体由 `tools/genfont.py` 在构建时生成（`kernel/font8x16.h`），不随仓库携带第三方字体二进制。

## 路线

| 版本 | 目标 |
|---|---|
| 0.1 | 可引导骨架：串口、帧缓冲、中断、物理内存、panic |
| 0.2 | 虚拟内存、内核线程与 ring3 进程、上下文切换、调度 |
| 0.3 | 微内核闭环：同步 IPC + 事件、init 服务、用户态串口驱动，内核不再直接碰硬件 |
| 0.4 | 只读文件系统服务、ELF 加载器、BL 编译器接管一个内核模块 |

内核边界从 0.1 就固定：内核只做**调度、IPC、内存、中断转发**四件事，驱动与文件系统一律 ring3 服务。这是后面加宏内核变体、加异构、加 Linux 兼容层都不需要推倒重来的前提。

Linux 兼容走源码级优先、二进制兼容后置（syscall 翻译层 + ELF 装载钩子），不把 Linux 内核塞进来。

## 版权

© 2026 Quiddre (LZM). All Rights Reserved. 30 年不闭源。

代码以 MIT 许可证开源，见 `LICENSE`。
