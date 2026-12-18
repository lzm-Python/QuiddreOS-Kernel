# QK 0.2 第六批：管道、共享内存、用户态键盘、spawn

第五批把文件系统写通了，但用户程序之间还没有任何通道，`read(0, …)` 也永远返回 0。
这一批补上这四样，任务是"微内核之前必须有 IPC"。

## 一、键盘归用户

`keyboard.c` 加了归属标记：`keyboard_owner()` 返回 0 时输入归内核控制台，非 0 时归某个任务。

- GUI 控制台的取键循环改成 `while (keyboard_owner() == 0 && (c = keyboard_getchar()) >= 0)`，
  任务一旦开始读键盘，敲的字符不会再被 shell 吃掉。
- `read(0, buf, 1)` 第一次进来先 `keyboard_set_owner(sched_current() + 1)`（+1 是为了让 0 专指内核），
  取到字节就写回用户缓冲、把归属还给 0；取不到就睡。
- `proc_exit` / `proc_kill` 里强制把归属清 0——死掉的任务不能把键盘带走。

## 二、系统调用里怎么"睡"

中断/系统调用上下文里没法像内核线程那样调 `sched_yield()` 然后就地继续，因为
`switch_to()` 是把保存的 `struct regs` 帧直接弹回用户态。所以用了"退回重试"这一招：

```c
static void block_retry(struct regs *r) {
    r->rip -= 2;          /* int 0x80 的两个字节：CD 80 */
    sched_switch_from(r); /* 让出 CPU，帧留在任务块里 */
}
```

被调度回来时，用户态从 `int 0x80` 那条指令重新开始，等于又调了一次同一个系统调用。
内核这边不需要保存任何中间状态，也不需要额外的等待队列结构。代价是每次唤醒会多一次
用户/内核往返，在 QK 这个规模上完全值得。

`qk.iso` 里 `kbtest.qe` 就是这条路的验收：`read(0)` 阻塞等键，敲 a/b/c/q 依次回显，
最后把键盘还回 shell，shell 的 `qk>` 立刻能继续用。

## 三、管道 `kernel/pipe.c`

- 8 条管道 × 4 KiB 环缓冲，`head`/`tail` 单向推进，留一个字节区分空和满。
- 两个引用计数：读者、作者。两端都关掉时整条管道回收。
- 返回值约定把"该不该睡"交给调用方：
  - 读：`>0` 读到字节，`0` 暂时没数据（睡），`-1` 写端全关（EOF）
  - 写：`>0` 写进去多少，`0` 缓冲满（睡），`-1` 没人读
- 系统调用层看到 `0` 就 `block_retry`，所以读写两端都不空转。

## 四、共享内存 `kernel/shm.c`

- 按整型 key 命名，最多 8 段、每段最多 16 页（64 KiB）。
- 首次 `shm_attach(key, pages)` 分配物理页并清零，后续同 key 的进程直接复用同一批物理页，
  在各自的 PML4 里映射到 `0x4000000`——两个地址空间指向同一份内存，写立刻可见。
- 一个进程同时挂一段：这一批只需要"两个程序能对着同一块内存说话"。

## 五、spawn

系统调用 8 = `spawn(path)`：直接复用 `elf_load()`，给新程序建自己的地址空间、映射、
塞进调度器，返回任务号。父子之间没有继承关系（fd 表是全局的，管道靠 shm 传 fd 号）。

## 系统调用表

| nr | 名字 | 说明 |
|----|------|------|
| 0 | read(fd, buf, len) | fd 0 = 键盘（阻塞）；fd≥3 文件/管道 |
| 1 | write(fd, buf, len) | 1/2 控制台；≥3 文件或管道写端 |
| 2 | exit(code) | |
| 3 | open(path, flags) | |
| 4 | close(fd) | 管道端关掉会减引用计数 |
| 5 | unlink(path) | |
| 6 | pipe(int fds[2]) | 返回 read/write 两个 fd |
| 7 | shm(key, pages) | 返回 `0x4000000` |
| 8 | spawn(path) | 返回任务号 |

## 验收程序

`ipc.qe` + `ipc-child.qe`：

```
[ipc] parent: creating a pipe
[ipc] pipe created: read fd=3 write fd=4
[shm] key 20816 attached at 0x4000000, 1 pages (4 KiB)
[ipc] spawn ipc-child.qe -> task 8
[child] hello from task, shm at 0x4000000, write fd 4
[child] wrote 34 bytes / 51 bytes / 45 bytes
[child] exit(42)
[ipc] got 130 bytes: ...三段全部经管道到达...
[ipc] read returned 0, end of pipe
[ipc] total 130 bytes through the pipe, child exit code in shm = 42
```

父进程只在 shm 里放了写端 fd 号，子进程靠同一个 key 挂上同一页拿到它；
退出码 42 也是子进程写 shm、父进程读出来的。管道、共享内存、spawn 三条路一起验过。

`kbtest.qe`：

```
[kb] type on the ps/2 keyboard, 'q' quits. this task owns fd 0 now
[kb] 1: 'a'
[kb] 2: 'b'
[kb] 3: 'c'
[kb] 4: 'q'
[kb] 4 keys read, giving the keyboard back to the shell
```

## 回归

`python3 tools/smoke05.py all` 一次跑完 8 个场景（桌面/disk/ls/cat/run/按需分页/fsw 写路径/
控制台 write/ipc/kbd/抢占），串口里没有 EXCEPTION、没有 unknown command。
`mkfs` 会清盘，所以放到最后一个场景（`wipe`）。

## 下一步

驱动搬到 ring3 之前还缺两样：一是"服务端等消息"的机制（现在是忙等式的
`block_retry`，需要真正的等待队列，让睡着的任务不参与调度挑选之外的任何开销），
二是任务间传句柄（把 fd 或 shm 段通过管道传给另一个进程）。
