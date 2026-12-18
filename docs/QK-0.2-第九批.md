# QK 0.2 第九批：第二个驱动下沉，鼠标进 ring3

第八批把键盘搬出去之后，内核里还剩一段"认识硬件协议"的代码：PS/2 的三字节包。
这一批把它一起搬走。麻烦在于鼠标和键盘不一样——键盘的输出是给应用的字符流，
鼠标的输出是**给内核的光标位移**。所以这次要两条通道。

## 一、两条通道

```
AUX 字节 ──fd 3──▶ moused.qe ──fd 4──▶ 内核（只做挪光标）
                        └──服务 "mouse"──▶ 应用（二进制增量记录）
```

- fd 3：内核在中断里把 8042 收到的**原始字节**原样灌进管道，不认识包边界。
- fd 4：驱动自己解出 `dx dy btn`，写成 6 字节记录交回来，内核只做加法与夹边界。
- 服务 `"mouse"`：同一批记录再复制一份给订阅者，`mousecli.qe` 用名字连上来。

内核这边为此新增：

- `mouse_to_pipe()` / `mouse_driver_mode()`：和键盘同一套"驱动模式"，中断里若
  `pipe_readers(g_pipe) > 0` 就把字节转发并 `sched_wake`，否则落回内核自己的解析。
- `mouse_sink_pipe()`：光标汇流管道。它同时挂一个写端（驱动）和一个读端（内核自己），
  否则驱动一写就被判"没人读"。
- `mouse_apply(dx, dy, btn)`：内核唯一剩下的鼠标逻辑——累加、夹到屏幕内、记按钮。
- `kfile_give_pipe_at(p, writing, tid, want_fd)`：内核交管道时能指定落点，
  `ms` 命令才能把"原始字节"和"光标汇流"分别塞进 fd 3 / fd 4。

## 二、控制台 ms 命令

```
ms F    run F with mouse irq bytes on fd 3, cursor sink on fd 4
```

`moused.qe` 干的事：注册 `"mouse"` 服务、spawn 一个订阅者、非阻塞读 fd 3、
自己攒三字节包（bit3 校验、溢出位、符号扩展全在 ring3）、把结果同时写给 fd 4 和服务。
攒够 4 个包就退出，鼠标随即落回内核。

## 三、踩到的两个坑

1. **fd 编号**：`kfile_give_pipe()` 的"默认 fd 3"写成了 `FD_BASE + 3`，而 `FD_BASE` 本来就是 3，
   于是管道落在 fd 6。驱动按约定读 fd 3，读的是自己的服务管道，永远没数据。
2. **汇流管道没有读端**：`pipe_write` 在 `readers == 0` 时直接返回 -1，内核虽然自己在读，
   却没登记成读者，驱动写的每一个包都被丢掉——表现就是"包都解出来了，光标纹丝不动"。

## 四、验收

`python3 tools/smoke05.py mouse`：

```
ms task 4: irq bytes on fd 3, cursor sink on fd 4
[msd] packet 1: dx=40 dy=24 btn=0
[msc] dx=40 dy=24 btn=0
[msd] 4 packets forwarded, mouse back to the kernel
[msc] service closed (0)
```

注入 (40,24)×2 与 (-16,-8)×2 之后，状态栏从 `mice 512, 400 pkt 0` 变成 `mice 592, 448 pkt 2`，
光标确实跟着走了；驱动退出后光标留在原处，不再动。`smoke05.py all` 十二个场景一次过，
`EXCEPTION` 计数 0。

## 五、现在 ring0 还剩下什么

调度、IPC、内存、中断转发、GUI 与 ATA/QFS。键盘、鼠标两个 PS/2 驱动都已经是用户态进程，
内核不再认识任何一条设备协议——除了 8042 的"读一个字节"。
