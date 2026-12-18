# QK 0.2 第七批：真正的阻塞态、每任务 fd 表、句柄传递

第六批的"睡"其实是重试：任务还是可运行的，只是每次回到用户态再调一次。这一批把它换成
真正的等待队列，同时把 fd 表从全局改成每任务一张，于是"传句柄"才成为一个需要设计的问题。

## 一、阻塞态 T_BLOCKED

`struct task` 加 `chan`，调度器加一个状态：

- `sched_block_from(r, chan)`：把当前任务标成 `T_BLOCKED`、记住通道，然后走同一条
  中断帧切换路径让出。任务立刻从可运行集合里消失，定时器再也不会挑它。
- `sched_wake(chan)`：把阻塞在这个通道上的任务全部放回 `T_RUNNABLE`，返回叫醒几个。
- 通道就是用对象地址当名字：一条管道用 `struct pipe *`，键盘用常量 `KBD_CHAN`。

唤醒点：

| 事件 | 唤醒 |
|------|------|
| 键盘中断收到按键 | `KBD_CHAN` |
| 管道写入 | 该管道（读端在等数据） |
| 管道读出 | 该管道（写端在等空间） |
| 管道任一端关闭 | 该管道（对面等的是 EOF 或"没人读了"） |
| `sendfd` 递出一个句柄 | 该管道（对面在 `recvfd` 上等） |

任务醒回来之后仍然靠"退回 `int 0x80` 重试"接着跑系统调用——状态是干净的，只是不再空转。

`tasks` 窗口里现在能看到 `block`：

```
id  name      state
03  ring3     dead
04  block     block      <- 读一条空管道、写端还开着，永远等下去
```

## 二、每任务 fd 表

`g_fd[MAX_TASKS][MAX_FD]`，`at(fd)` 按 `sched_current()` 取表。两个直接后果：

1. **数字不再是句柄**。子进程的表是空的，父进程的 fd 6 在它那边什么都不是。
2. **必须有人回收**。`kfile_close_all(tid)` 在 `proc_exit` / `proc_kill` 里跑：
   管道端减引用计数（并唤醒对面），写缓冲 `kfree` 回堆。不然读端永远等不到 EOF。

## 三、句柄传递

两件东西：

- `kfile_send(pipe_fd, fd)`：把源表项整块搬进一条"中转槽"（8 个），源表项只置空、
  **不减引用计数**——这是转移所有权，不是关闭。然后唤醒该管道。
- `kfile_recv(pipe_fd)`：从中转槽里取出属于这条管道的表项，装进当前任务的空槽，
  返回新 fd 号；没有就返回 -1，系统调用层据此阻塞。

还有一处"无中生有"是必须的：新进程一个句柄都没有，连"从哪儿收"都不知道。
所以 `spawn(path, inherit_fd)` 多了一个参数——父进程指定一个自己的句柄，内核复制到
子进程的 fd 3 上（管道端会加引用计数）。这是新进程唯一的起点。

## 四、验收

`ipc.qe` + `ipc-child.qe`：ctrl 管道递句柄，data 管道送数据。

```
[ipc] ctrl: read 3 write 4
[ipc] data: read 5 write 6
[ipc] fd 3 inherited by task 5 as fd 3
[ipc] sendfd: fd 6 handed over on a pipe
[ipc] sendfd(ctrl 4, data write 6) = 0
[ipc] writing to the old data write fd now gives: -1 (handle moved)
[child] my only fd is 3, inherited from the parent; calling recvfd(3)
[ipc] recvfd: got a handle as fd 4
[child] recvfd(3) -> 4 (data pipe write end)
[child] wrote 56 / 54 / 49 bytes to fd 4
[child] exit(42)
[ipc] got 159 bytes: ...
[ipc] read returned 0, end of data pipe
[ipc] total 159 bytes, child exit code in shm = 42
```

三处关键证据：父进程递完后往旧 fd 写拿到 -1（句柄真的走了）；子进程是从 fd 3 收的，
不是靠共享内存里的数字；子进程关闭后父进程立刻读到 EOF（引用计数没漏）。

## 五、回归

`smoke05.py all` 九个场景一次过：桌面 / disk / ls / cat / run / 按需分页 / fsw 写路径 /
控制台 write / ipc 句柄 / kbd 键盘 / block 阻塞 / 抢占 / mkfs 清盘（放最后）。
串口里 EXCEPTION 计数为 0。

## 下一步

驱动下 ring3 现在缺的是"服务注册"：一个进程得能被别的进程按名字找到（现在只能靠 spawn 时
继承一个句柄认识一个人）。接着就是把这些服务做成用户态进程（键盘服务、块设备服务、
文件系统服务），内核只留调度、页表、IPC、端口权限。
