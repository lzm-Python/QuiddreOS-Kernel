# QK 0.2 "Basis" 第二批：ring3 与系统调用

日期 2026-12-17。第一批解决了"页表和栈是自己的"，这批解决"CPU 肯不肯把权交出去、交出去还能不能收回来"。

## 这一批做到的事

一条完整闭环，QEMU 实跑通过：

```
ring0 shell
  → 建用户地址空间（代码页 0x400000、栈页 0x7ff000，PTE 链每一级带 U 位）
  → TSS.rsp0 换成专用 syscall 栈（16 KiB）
  → iretq 到 CPL3（cs=0x2b, ss=0x33, rflags=0x202）
  → 用户程序 int 0x80 write() 打印三行
  → int 0x80 exit(0)
  → proc_leave：换回内核栈 + sti + ret，回到 shell
  → 撤掉用户映射、归还两个物理页，CR3 全程没换
```

## 系统调用约定（本批最小集）

| eax | 名称 | 参数 | 返回 |
| --- | --- | --- | --- |
| 1 | write | rdi=fd(忽略) rsi=用户缓冲 rdx=长度 | 写入字节数 |
| 2 | exit | rdi=退出码 | 不返回 |

门：IDT 向量 0x80，type_attr=0xEE（64 位中断门，DPL=3），是唯一对 CPL3 开放的门。
内核读用户缓冲不直接解引用，走 `vmm_user_phys()` 翻成物理地址再经 HHDM 访问，用户页表怎么摆都读不串。

## 三个坑（都踩过，记下来）

1. **选择子错位**：GDT 里 TSS 占了 3、4 两项，ring3 code 实际在 5（0x2B）、data 在 6（0x33）。按老注释写 0x23 会在 iretq 时 #GP，错误码 0x20 正好指向 TSS 那半个描述符。
2. **noreturn 删死代码**：`proc_enter` 若声明成 noreturn，clang 会把 `call` 之后的收尾代码当死代码删干净；`proc_leave` 用 `ret` 回到 `call` 的下一条，落进填充字节里，一路跑到 rip=0x1e2d 才 #PF。声明必须不带 noreturn。
3. **中断门清 IF**：int 0x80 是中断门，进内核时 IF=0。如果返回不走 iretq 而是手工换栈 `ret`，必须自己 `sti`，否则回到 shell 以后键盘和时钟全哑，机器看着还活着。

## 验证

`python3 tools/smoke03.py user`，QEMU 自动启动、打字、截屏、抓串口：

- 正常路径：三行 `[ring3]` 输出 + `exit(0) accepted` + `pages unmapped and freed`
- 违规路径：`userbad` 让用户程序第一条就执行 `cli`，CPL3 必然 #GP：

```
[user] EXCEPTION 13 (general protection) at CPL3
[user] rip=0x0000000000400000 err=0x0 cr2=0x0 rsp=0x800000
[user] killed: usermode fault, not a kernel panic
```

内核不 panic、不重启，杀掉越权的用户程序后 shell 继续可用，`info` 里 tick 继续涨、`pt pages` 从 5 涨到 9（多出 4 张用户页表）。

## 已知边界

- 只有一个固定布局的用户地址空间，没有进程、没有调度，跑完就退
- 用户页是 RW 且可执行，还没做 NX / W^X
- 没有 argv/envp，没有文件描述符表，write 的 fd 参数被忽略
- 用户态异常一律"杀任务"，还没有信号、没有错误码回传给父进程

## 产物

- `qk.iso` 4,442,112 字节，sha256 `f48e7d1d8c07fd279ebb8477d18c522a770568675ec33a6274a3cc2dacd38576`
- `qk.elf` 89,384 字节，sha256 `458bc61a9eaf674f6a602d371d7fd51f4d87701e457f13d3a007b4b7c366b89e`
- 截图：`build/s3-user-2-ring3.png`、`s3-user-3-userbad.png`、`s3-user-4-alive.png`

© 2026 Quiddre (LZM). All Rights Reserved. 30 年不闭源
