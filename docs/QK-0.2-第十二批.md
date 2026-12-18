# QK 0.2 第十二批：整块屏幕交给 ring3

内核名：`QK 0.2 (Basis)`　系统名：Quiddre VEK OS 0.2 Vertex

## 这一批干了什么

第十一批把"一块画布"交出去，这一批把**整块屏幕**交出去：用户态程序调一次系统调用，
帧缓冲 1000 页全部映射进它的地址空间，从此屏幕上每一个像素都由它写；内核这边一帧都不画，
等它退出再把画面收回来。

- `kernel/screen.c`：`sys_screen_map(&info)`（系统调用 16）把帧缓冲整段映射到固定地址 `0x8000000`，
  只读元信息（宽 / 高 / 行像素 / 起始偏移 / 页数）通过 `vmm_copy_to_user` 写进调用者给的 `struct screen_info`。
  同一时刻只允许一个进程拥有屏幕，`sys_screen_release()`（17）或进程死亡时自动收回。
- `kernel/gui.c`：加 `gui_suspend()`。挂起期间 `paint()` 直接返回，键盘与鼠标也不再处理；
  主循环发现持有者已死或已释放，就把画面还给自己并整屏重绘。
- 控制台新命令 `wm`：先挂起内核绘制，再 `elf_run("wm.qe")`。
- `boot/usr/c/wm.c`：ring3 窗口管理器。自带 5×7 点阵字库，画出顶栏、两个窗口、帧计数器、
  进度条、底部任务栏，共 240 帧（约 17 秒）后调 `sys_screen_release` 退出。

## 踩到的坑

`fb_phys_range()` 返回的是 **HHDM 虚拟地址**（`0xffff8000fd000000`），不是物理地址。
直接拿它填页表，页表项里的物理地址超出 MAXPHYADDR，CPU 报的不是"未映射"而是
`err=0xf`（P|W|U|RSVD）的保留位缺页——而且因为页表项 P 位是 1，缺页处理里的按需分页也不会补。
减去 `hhdm_offset()` 之后立刻正常。

## 验收

```
wm
wm: kernel painting suspended, task 5 owns 0x8000000
[wm] sys_screen_map = 0, 1280x800 pitch 1280
[wm] framebuffer at 0x8000000, 1000 pages, every pixel from ring3
[wm] base 0 134217728, w 1280 h 800 pt 1280 of 0
（17 秒后）
[wm] screen released, kernel painting back
wm: ring3 window manager gone, kernel painting back
```

截图：`build/s5-30-wm.png` / `s5-31-wm.png` 是 wm.qe 画的整屏桌面（顶栏、TERMINAL 窗口、
帧计数器、进度条、任务栏），`build/s5-32-wm-back.png` 是它退出后内核原样收回的桌面。
两张 wm 截图差 756 个像素（计数器与进度条在动）。

回归：`smoke05.py all` 十三场景，`EXCEPTION` 0、`panic` 0。

## 现在的分工

| 谁 | 管什么 |
| --- | --- |
| 内核 | 分页、调度、系统调用、中断、贴屏能力、把屏幕/画布映射给用户 |
| fsd.qe | 磁盘与文件系统 |
| kbdsvc.qe / moused.qe | 键盘、鼠标驱动 |
| wm.qe | 整屏合成（可以整套换掉，内核不管长什么样） |

内核里还剩的图形代码只有 `gfx.c` / `gui.c` 这套默认桌面，它现在只是一个"没被 wm 接管时的兜底"。
下一批把窗口拖拽、焦点和 shell 也交给 wm.qe，内核里的默认桌面就可以整段删掉。
