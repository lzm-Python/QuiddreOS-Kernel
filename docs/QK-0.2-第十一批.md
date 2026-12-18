# QK 0.2 第十一批：ring3 画布（像素通路打通）

内核名：`QK 0.2 (Basis)`　系统名：Quiddre VEK OS 0.2 Vertex

## 这一批想干什么

前十批把中断、键盘、鼠标、磁盘、文件系统一个个从 ring0 搬到 ring3。剩下的最后一大块就是图。
这一批只做第一步，也是最关键的一步：**让用户程序自己拥有一块像素内存，直接往里写**。
画什么、怎么动由用户程序决定；内核只剩"把这块内存贴到屏幕上"这一件事。

图形合成器与 shell 本身仍留在内核里——那是下一步。先把通路打通、东西看得见，再谈搬家。

## 新增的东西

- `kernel/surface.c`：每个任务一块画布，最多 96 页（384 KiB），固定映射在用户地址空间 `0x7000000`。
  - `sys_surface(w, h)`（系统调用 15）按 `w*h*4` 字节分页，逐页 `pmm_alloc_page` + 零填 + `vmm_map_user_at`。
  - 页表项带 `PTE_OWN` 软件位，任务退出时由 `vmm_destroy_space` 一并回收，不用额外 free 路径。
  - `surface_row(tid, y)` 按页偏移取行指针，跨页的行也能安全取（不假设物理连续）。
- `kernel/gui.c`：新增第四个窗口 `App (ring3 surface)`（820,520 420×220）。
  - 有画布就把像素逐点贴进去，底部写 `surface 400x200 of task N`；没画布时写 `no ring3 surface yet / run paint.qe`。
  - 主循环里只要存在画布就 `mark_win(3)`，整窗每帧重贴。
- `kernel/k.h`：把任务槽数量公开成 `SCHED_TASKS`（`sched.c` 的 `MAX_TASKS` 直接引用它），surface 表据此定长。
- `boot/usr/c/libc.c|libc.h`：`sys_surface(w, h)`。
- `boot/usr/c/paint.c`：ring3 演示程序，拿 400×200 画布，往 `0x7000000` 写流动的彩色方块 + 一条滚动亮条，`sys_sleep(40)` 节流。

## 验收

```
run paint.qe
[elf] paint.qe: 9840 bytes, entry 0x1000000, 4 phdrs
[elf] task 5 queued for paint.qe, cr3 0x19e000
[paint] sys_surface(400, 200) = 0
[paint] writing pixels at 0x7000000, the kernel only composites
```

截图 `build/s5-28-paint.png`：右下 `App (ring3 surface)` 窗口里是程序自己画的彩色方块，底部 `surface 400x200 of task 5`；
任务栏出现 `paint`，Tasks 窗口里 `05 paint sleep`。两张相隔 1 秒的截图逐像素差 71698 点，画面确实在动。

回归：`smoke05.py all` 十二场景跑完，`EXCEPTION` 0、`panic` 0。

## 下一步

合成器（窗口表、任务栏、拖拽、焦点）与 shell 变成 `wm.qe` / `sh.qe`：窗口位置、层叠、绘制全部走这块画布，
内核只保留"贴屏 + 键鼠事件转发"。到那时内核里就一条图形原语都不剩了。
