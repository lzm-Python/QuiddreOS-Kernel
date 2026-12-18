# QK 0.2 第八批：服务注册表、第一个 ring3 设备驱动

第七批已经把"谁等谁"这件事交给内核。这一批开始把硬件往外搬：内核不再解释键盘，
只把原始扫描码丢给一个用户态进程，翻译、Shift、字符映射全在 ring3 做。
它要能被别的进程找到，于是先得有一张"名字 → 端点"的表。

## 一、服务注册表

`kernel/file.c` 里加一张 8 条的静态表：

```c
struct svc { int used; char name[24]; struct kfile h; };
```

- `kfile_register(name, fd)`：把调用者 fd 表里的那个句柄整体搬进注册表。搬，不是复制，
  所以引用计数不动——名字自己算一个持有者。
- `kfile_connect(name)`：按名字找端点，复制一份进当前任务的 fd 表，管道端加引用计数，
  返回新 fd。找不到返回 -1。
- `kfile_give_pipe(p, writing, to_tid)`：内核把**自己**的一条管道装进某个任务，
  优先落到 fd 3。这是"内核把硬件交给驱动"的那只手。

系统调用 11 `svc_register(name, fd)`、12 `svc_connect(name)`，名字都先 `user_str` 拷进内核。

## 二、键盘驱动模式

`kernel/keyboard.c` 加两态：`keyboard_to_pipe()` 建一条内核管道并切到驱动模式，
`keyboard_driver_mode()` 查状态。中断里变成：

```c
if (g_pipe_mode && g_pipe && pipe_readers(g_pipe) > 0) {
    pipe_write(g_pipe, &sc, 1);   /* 原始扫描码，含松开位 */
    sched_wake(g_pipe);
    return;                        /* 内核不再碰字符缓冲 */
}
```

没有读者（驱动退出、崩溃）就自动落回内核自己的字符缓冲——这是"驱动挂了不至于没键盘"。

## 三、控制台 svc 命令与两个用户程序

```
svc F    run F with the raw keyboard scancode pipe as fd 3
```

`kbdsvc.qe` 是驱动本身：建管道、`svc_register("kbd", p[0])`、`spawn("kbcli.qe")`，
然后循环读 fd 3 的扫描码，自己在 ring3 做 Shift 与字符映射，写进服务管道。
`kbcli.qe` 完全不关心 fd 号，只 `svc_connect("kbd")` 拿字符流。

驱动怎么知道该收工？一条 shm（key `0x4B44`）：客户端收到 `q` 置 1，驱动每轮扫一眼，
看到就退出，键盘随即落回内核。为了能"每轮扫一眼"，这一批顺手补了两个系统调用：

- 13 `set_nonblock(fd, on)`：管道没数据就返回 0，不睡。
- 14 `sleep(ms)`：`sched_sleep_from()` 直接把任务标成睡眠再让出，回来就是"睡完了"，
  不走 rip-2 重试那套（这次系统调用已经算完成）。

## 四、顺带修掉的两个真 bug

1. **内核管道立刻 EOF**：`keyboard_to_pipe()` 只建管道、没有写者引用，驱动第一读就拿到
   EOF，于是刚起来就退出。补 `pipe_add_writer()`——内核自己算这一端。
2. **任务槽耗尽**：`all` 跑完全部场景后 12 个槽位被死任务占满，`spawn` 直接返回 -1。
   让 `sched_spawn_user()` 优先用空槽、没有就回收 `T_DEAD` 槽；同时在 `sched_exit()`
   里 `vmm_destroy_space()` 把该任务的用户页与页表还给 PMM。

## 五、地址空间回收

用户映射的 PTE 上用了一个软件位 `PTE_OWN`（bit 9）：内核替用户分配的页都打上，
共享内存那种"别人的页"用 `vmm_map_user_shared()` 映射、不打标。
`vmm_destroy_space(cr3)` 只扫 PML4 的用户半边，把带 OWN 的页和页表逐级还回去，
内核映射共享，一个都不动。

## 六、验收

`python3 tools/smoke05.py svc`：

```
[svc] kernel pipe handed to task 4 as fd 3
[drv] kbdsvc: I own the keyboard now, kernel only forwards scancodes
[svc] register "kbd" from fd 4
[drv] spawned a client that will connect by name: task 5
[svc] connect "kbd" -> fd 3
[cli] 'a'
[cli] 'b'
[cli] 'q'
[drv] client is done, giving the keyboard back to the kernel
```

敲 `a`、`b` 有字符，敲 `q` 客户端退出、驱动收工，随后 `ls` 正常——键盘确实回到了内核。
`python3 tools/smoke05.py all` 十一个场景一次过，`EXCEPTION` 计数 0。

## 七、这一批之后内核还剩什么在 ring0

调度、IPC、内存、中断转发，加上暂时还在内核里的 GUI、ATA/QFS、鼠标。
键盘是第一个搬出去的，下一批照同一条路搬鼠标与 ATA。
