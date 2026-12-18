# QK 0.2 第三批：抢占式多任务 + 内核自带桌面

这一批把 QK 从"能降权跑一段用户程序"推到"能同时跑多个任务，并且自己画出桌面"。

## 一句话结论

- 调度器只有**一条**上下文切换路径：中断帧。
- 桌面**不是**跑在 Linux 上的图形程序：帧缓冲、字体、鼠标驱动、窗口全在内核里。
- 用户态任务也是被调度器排进队列的普通任务，`exit` 后由调度器收回，不需要回到任何内核调用点。

## 一、调度器（kernel/sched.c）

| 项 | 取值 |
| --- | --- |
| 任务槽 | 12 |
| 每任务内核栈 | 16 KiB（静态数组，暂不回收） |
| 时间片 | 12 tick（12 ms，PIT 1000 Hz） |
| 状态 | FREE / RUNNABLE / SLEEPING / DEAD |
| 切换入口 | 定时器 IRQ、`int 0x81` 自愿让出、系统调用返回 |

设计取舍：**不搞第二套上下文切换**。定时器中断、`sched_yield()`（`int 0x81`）、
`sched_sleep()`、`sched_exit()`、用户任务退出，全部落到同一个 `struct regs *` 帧上：

```
interrupt -> isr_common: push 15 regs -> push vector/err -> call isr_dispatch
isr_dispatch -> sched_tick(r) / sched_switch_from(r)
sched_switch_from: cur->rsp = r; switch_to(next->rsp)
switch_to: mov rsp, rdi; jmp isr_return      <- 不再返回，直接在别人的栈上收尾
isr_return: pop 15 regs; add rsp,16; iretq
```

新任务的栈顶伪造一帧（`rip=entry`、`cs/ss` 按 ring0/ring3 选、`rflags=0x202`），
`switch_to` 换栈后，这一帧被 `iretq` 消费，任务就从 `entry` 开始跑。内核线程的
`rsp = kstack_top - 16`；用户线程的 `rsp` 指向用户栈顶，`TSS.rsp0` 指向该任务自己的
内核栈（每次切换都用 `gdt_set_rsp0()` 更新）。

**EOI 必须在调用钩子之前发**：调度器可能在里面换栈离开，永不返回，EOI 发晚了 PIC
就再也不送中断。

## 二、图形层

| 文件 | 职责 |
| --- | --- |
| `gfx.c` | 像素/矩形/边框/8x16 文字/放大字/竖渐变/箭头光标，全部带裁剪区 |
| `mouse.c` | PS/2 AUX（IRQ12），3 字节包，符号扩展、溢出位、坐标钳制 |
| `gui.c` | 桌面、三个可拖动窗口、底栏任务条、控制台、脏矩形调度 |
| `fb.c` | 帧缓冲 + 原文字终端（GUI 起来后关掉，输出转投控制台窗口） |

- 分辨率 1280x800，32bpp，颜色一律经 `fb_color()` 按 limine 给的掩码打包。
- **单缓冲 + 脏矩形**：`gfx_clip_set()` 之后所有基元先与裁剪区求交，
  拖窗口只重画"旧位置 ∪ 新位置"，不整屏刷 100 万像素。
- 窗口交互：点标题栏拖动、点窗口置顶（z 序）、焦点窗口标题栏高亮。
- 控制台命令：`help / info / tasks / clear / spin / user / halt`，另有排障用的 `pkts`。

## 三、踩到并修掉的三个坑

1. **睡眠任务丢帧**：原先只在 `T_RUNNABLE` 时保存 `cur->rsp`，`sched_sleep()` 先把状态
   改成 SLEEPING 再让出，于是帧指针没更新，醒来时跳回早已被自己栈覆盖的旧帧，
   `iretq` 直接 #GP（错误码 0，`rip` 停在 `iretq` 那条指令上）。改成无条件保存。
2. **全场睡眠死锁**：用户任务 `exit` 后进入 `sched_exit()` 循环，系统调用门是中断门、
   IF 被清；此时其它任务都在睡，`sched_switch_from()` 找不到可跑任务直接返回，
   于是死循环里 tick 永远不动，谁也醒不来。改成"没人可跑就 `sti; hlt` 等一个 tick"。
3. **鼠标包首字节没校验**：初始化时 `0xF6/0xF4` 的 ACK（`fa`）残留在 8042 输出缓冲里，
   被当成包首字节，于是坐标乱飞（-10 变成 +38）。修法：初始化后清空残留字节，
   并且包首字节要求 bit3 置位且 bit6/bit7（溢出）为 0。

## 四、验证

`tools/smoke04.py` 通过 QEMU monitor 注入键盘/鼠标，按步骤截 PPM：

| 图 | 内容 |
| --- | --- |
| `s4-1-desktop.ppm` | 开机桌面：顶栏、三窗口、水印、底栏、光标 |
| `s4-2-help.ppm` | 控制台敲 `help`，同时能看到 ring3 任务的输出 |
| `s4-3-user.ppm` | `user` 现场再起一个 ring3 任务 |
| `s4-4-tasks.ppm` | `spawn spin` 后任务表 |
| `s4-5-mouse.ppm` | 鼠标移动（pkt 计数与坐标变化） |
| `s4-6-drag.ppm` | 拖拽 System 窗口并置顶 |
| `s4-7-spin.ppm` | **纯忙循环任务**在跑，桌面仍能响应键盘/鼠标（证明是抢占，不是协作式让步） |

## 五、还没做（下一批）

- 每任务独立地址空间（现在用户页表同一套，slot 用 4 MiB 窗口硬分）
- 任务退出后回收内核栈和用户页
- 窗口内容裁剪到窗口矩形（现在靠绘制顺序，重叠时靠 z 序盖住）
- 键盘 shift/大小写、鼠标滚轮、窗口按钮
- 多核

## 版权

© 2026 Quiddre (LZM). All Rights Reserved. 30 年不闭源。
