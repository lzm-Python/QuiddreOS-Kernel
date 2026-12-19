# QK 0.2 (Basis) 第十六批：内核里一个界面都不留

本批只做一件事：把"界面"从内核里彻底赶出去，顺手把上一批剩下的微内核缺口补齐。

## 一、内核退到只剩机制

| 留在 ring 0（QK） | 搬去 ring 3 |
| --- | --- |
| 分页、中断、定时器、调度、IPC（管道 + 共享内存） | 桌面、窗口、终端、输入回显 → `wm.qe` |
| ELF 装载、按名字的 ring3 服务注册表、屏幕交给谁 | 扫描码 → 字符 → `kbdsvc.qe` |
| 内存盘模块的接收 | PS/2 三字节包 → 绝对坐标 → `moused.qe` |
| 无界面、无 shell、无字模绘制、无键位表 | 文件系统 → `fsd.qe`（上一批已搬） |

- `kernel/gui.c`、`kernel/gfx.c`、`kernel/event.c` 整文件移到 `legacy/`，不再编译。
- `kernel/fb.c` 重写成"只报显存信息"：`fb_init` / `fb_clear` / `fb_ready` / `fb_phys_range` / `fb_get_screen`，一个字都不画。
- `kernel/keyboard.c`、`kernel/mouse.c` 只剩 IRQ 把原始字节塞进管道；键位表、ASCII 映射、光标解包全部删除。
- `kernel/main.c` 重写：初始化完只 `sched_spawn("init", init_task)`，然后空转。`exec_line` / `shell_poll` / `text_shell` / `demo_task` / `cmd_*` 全部删除。
- 内核唯一的输出是串口（`format.c` 的 `kputc`）。

## 二、init 变成进程监督者

新增 `kernel/init.c`，开机只做启动顺序与看护：

1. `fs_service_start()`（把内存盘/ATA 交给 `fsd.qe`），等 `fs_ready()`；
2. `kbdsvc.qe` → 交键盘管道；`moused.qe` → 交鼠标管道；
3. `wm.qe` → 交屏幕；
4. 之后死循环监管：谁死了就重新拉起并打一行 `[init] wm.qe is gone, bringing the interface back`。

## 三、输入链路变成两个驱动服务

- `kbdsvc.qe`：读内核键盘管道里的扫描码，处理 Shift，翻译成字符后写进自己开的管道，登记为 `kbd`。
- `moused.qe`：读内核鼠标管道的原始字节，解三字节包、算绝对坐标、用 `sys_display()` 拿屏幕尺寸夹边界，按 16 字节记录写进自己的管道，登记为 `mouse`。
- `wm.qe` 用 `sys_connect("kbd")` / `sys_connect("mouse")`，不再依赖任何内核事件队列。

## 四、新增两个系统调用

| 号 | 名字 | 作用 |
| --- | --- | --- |
| 21 | `sys_display(void *info)` | 回 `{int w; int h;}`，服务自己算边界用 |
| 22 | `sys_tasks(char *buf, int max)` | 每行 `id name state`，最多 2048 B |

## 五、控制台也变成服务

`wm.qe` 开一条管道、把写端登记成 `console`；libc 的 `printf` / `puts` / `putchar` 改成先连 `console`，连上就写进去，连不上退回串口。

于是 `run hi.qe` 的输出直接出现在 wm 的终端窗口里，这才是"界面在上层"该有的样子。wm 自己调 `sys_console_off()`，日志只走串口，不回灌自己的窗口。

## 六、fsd 开放受口令保护的写路径

`op 4 WRITE` / `op 5 DEL` / `op 6 MKFS` 都要求 `fsreq.flags` 低 16 位等于 `0x5A17`，否则 `-13 EACCES`。wm 终端因此有了：

`write FILE TEXT`、`rm FILE`、`mkfs`

## 七、本批修的错

- **键盘字符被别人读走**：`pipe_init()` 排在 `keyboard_init()` 后面，把开机时创建的键盘/鼠标管道清零，槽位随后被 fsd 的请求管道复用，结果 fsd 在读扫描码、wm 一个键都收不到。改成 `kfile_init → pipe_init → shm_init → keyboard_init → mouse_init`。这是本批最隐蔽的一个 bug。
- `clear_out()` 只把行数清零、没清行缓冲，`clear` 后残留旧字。
- `push_out()` 按 63 字节截断而不折行，长行被吃掉；改成 50 列自动折行。
- `disk` 命令原来把答复正文当文本打印，INFO 的字段在答复头里，读出来是空；改成直接格式化 `model / files / used / total`。
- 字体里没有 `+`、`/` 的字形，界面上会显示成空格，文案改用空格与 `OF`。

## 八、验证

`tools/smoke08.py` 一条链跑完：开机 → 纯 wm 桌面 → `ls` → `cat readme.txt` → `write t9.txt hello from wm` → `cat t9.txt`（回读 HELLO FROM WM）→ `ls` → `run hi.qe`（控制台服务收到三行）→ `tasks`（0 BOOT / 1 INIT / 2 FSD / 3 KBDSVC / 4 MOUSED / 5 WM）→ `disk` → 鼠标拖窗 → `quit` 后 init 把 wm 重新拉起（新任务号 7）。

截图：`build/s8-2-ls.png`、`s8-3-cat.png`、`s8-4-write.png`、`s8-5-run.png`、`s8-6-tasks.png`、`s8-7-disk.png`、`s8-8-drag.png`、`s8-9-again.png`。

## 九、还没做

内核里还留着 `fsrpc.c`（按文件名从 QFS 装程序，`sys_spawn` 要用）和 `file.c` 的按名打开。要彻底干净，下一步是把所有程序都做成预置 blob / limine module，`sys_spawn` 只从内存映像起进程，内核就完全不需要文件客户端。

© 2026 Quiddre (LZM). All Rights Reserved. 30 年不闭源。
