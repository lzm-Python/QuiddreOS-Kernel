# QK 0.2 第十四批：用户态 shell 接上文件系统，wm.qe 开机接管

内核名：`QK 0.2 (Basis)`　系统名：Quiddre VEK OS 0.2 Vertex

## 这一批补完两件欠账

### 1. 用户态能读文件了

新增三个系统调用，内核只做"把请求转给 fsd.qe"和"把结果拷回用户页"，文件逻辑一行都不在内核：

- `18 fs_list(buf, max)`：按 `name size\n` 把文件表写进用户缓冲，返回字节数
- `19 fs_read(name, buf, len)`：按名字读文件，最多 4096 B（够终端用），返回读到的字节数
- `20 fs_stat(name)`：返回文件大小，找不到给 -3

`wm.qe` 的终端因此多了两个命令：`ls`（列文件，最多 10 行）、`cat FILE`（读文件，超过 44 列自动折行）。
现在整条链路是：**wm.qe（ring3）→ 系统调用 → 内核 fsrpc → fd 请求 → fsd.qe（ring3）→ ATA PIO → 磁盘**。

### 2. 开机直接进 wm.qe

盘上放一个标志文件 `wm.boot`，`gui_task` 起来时如果发现它存在，就把屏幕和输入直接交给 `wm.qe`：

```
[boot] wm.boot found: handing desktop, screen and input to wm.qe
[elf] task 4 queued for wm.qe, cr3 0x136000
[svc] kernel pipe handed to task 4 as fd 5
[wm] screen 1280x800 pitch 1280, events on fd 5
```

`wm.qe` 里 `quit` 退出后，内核收回屏幕、重绘自己的默认桌面（保留成"安全模式"，
因为控制台命令、故障排查都还要用；真正的日常桌面是 wm.qe）。标志文件用
`write wm.boot 1` 写一次就长期有效（QFS 落盘），删掉就回内核桌面。

## 踩到的坑

占屏判定不能用 `screen_owner()` 去猜：`wm_start()` 刚把任务排进队列时，wm.qe 还没跑到
`sys_screen_map`，owner 还是 -1，gui 主循环以为"窗口管理器已经没了"，立刻收回屏幕并
`event_arm(0)`——结果画面还是 wm 画的（它在后面继续写像素），键盘却全被内核 shell 吃掉。
改成记住 `g_wm_tid`，只看这个任务是不是还活着。

## 验收

`smoke07.py` 两阶段：第一次开机 `write wm.boot 1`，关机；第二次开机不换盘，
直接进 wm.qe 桌面，敲 `ls` 列出 10 个文件，敲 `quit` 回内核桌面。

截图：`build/s7-2-autowm.png`（开机即是 wm.qe 桌面）、`build/s7-3-autowm-ls.png`（开机后 ls）、
`build/s7-4-back.png`（quit 后内核桌面）、`build/s5-33-ls.png` 与 `build/s5-34-cat.png`
（控制台 `wm` 进去后的 ls 与 cat readme.txt，文字自动折行）。

回归：`smoke05.py all`（十三场景）、`smoke06.py`（跨重启持久化）、`smoke07.py`（开机自举）全过，
`EXCEPTION` 0、`panic` 0。
