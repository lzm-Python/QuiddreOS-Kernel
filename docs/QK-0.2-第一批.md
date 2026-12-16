# QK 0.2 第一批：把地基换成自己的

版本 0.2 "Basis"。目标只有两条：内存翻译用自己的页表，崩溃路径有自己的栈。0.1 里这两样是借引导器的。

## 一、自建四级页表（kernel/vmm.c）

0.1 一直跑在 Limine 留下的页表上。那份树是引导器为了"让内核能起来"建的，里面有恒等映射（虚拟地址等于物理地址），什么都能访问。只要它还在，进程隔离就是空话：`0x1000` 能直接读。

0.2 建了一棵全新的树，只放两样东西：

- **HHDM**：所有物理内存按 `hhdm_offset` 整体映射，1 GiB 一个巨页。物理地址怎么找？`phys + hhdm_offset`。整个 4 GiB 只要 1 个 PDPT + 4 个表项。
- **内核映像**：链接地址 `0xffffffff80000000` 映射到它实际的物理基址（本次 `0x0ff16000`），4 KiB 粒度，212 KiB 映像共 53 页。

恒等映射不建。`write_cr3()` 执行完之后，`0x1000` 立刻失效。

实测代价：整棵树 5 个页（20 KiB）。

```
cr3        : 0x0000000000100000
pml4       : 0x0000000000100000
hhdm base  : 0xffff800000000000  covers 4 GiB
kernel     : virt 0xffffffff80000000 phys 0x000000000ff16000 len 212 KiB
page tables: 5 pages (20 KiB)
probe 0x1000 unmapped
probe 0x100000 unmapped
probe kernel mapped
probe hhdm+0 mapped
```

敲 `probe` 去读 `0x1000`，得到 `EXCEPTION 14: page fault`、`cr2 = 0x0000000000001000`。换树之前同一条读指令是能读到东西的——这就是"隔离从这一刻开始有物理基础"的证据。

顺带修掉一个隐患：0.1 的内核栈是引导器给的，位于低内存、靠 HHDM 才够得着（崩溃时 `rsp` 打印出来是 `0xffff80000ff92fc0`）。本批在 `isr.asm` 里加了入口 `kmain` 桩，第一件事就是把 `rsp` 换到自己的 32 KiB 栈（`kstack_top`），之后 `rsp` 是 `0xffffffff800343c0`，落在内核映像里。

## 二、TSS 与 IST（kernel/gdt.c）

GDT 现在六项：null、ring0 代码、ring0 数据、TSS（16 字节占两项）、ring3 代码、ring3 数据。ring3 两项先建好但不进，留给下一批。

TSS 填了三样：`rsp0` 指向内核栈顶（将来从 ring3 陷进内核时的落点）、`ist1` 指向 16 KiB 双重错误栈、`ist2` 指向 8 KiB NMI 栈。IDT 里 8 号门挂 `ist=1`，2 号门挂 `ist=2`。

为什么非要独立栈：异常处理要靠栈压返回帧。如果栈本身就坏了，压帧失败会再触发一次异常，而第二次异常同样压不上——CPU 判定双重错误，再失败就三重故障，整机复位，界面直接黑掉，什么也看不到。给了 IST 之后，CPU 无论当前 `rsp` 多烂，都会切到 IST 指定的那块干净栈上，于是我们还有机会把寄存器打出来。

## 三、对照实验

同一份内核、同一个输入（`ist`：把 `rsp` 改成 `0xdead0000` 再 `int3`），只改 8 号门的 `ist` 位：

| 8 号门 ist | 结果 |
|---|---|
| 0（无 IST） | 串口停在 `breaking rsp and raising breakpoint, expecting double fault...` 之后再无输出，QEMU 因三重故障复位退出（`-no-reboot`），屏幕全黑 |
| 1（IST1） | 打印 `EXCEPTION 8: double fault (caught on IST stack)`，带上 `rip`、`cs`、`rsp = 0xdead0000`、`cr2 = 0xdeacfff8`，然后停机等人工处理 |

`cr2` 是 `0xdead0000` 下方的地址，说明第一次失败就发生在压栈那一刻，判断无误。

## 四、这一批没做的事

- 单核、无线程、无调度。抢占留给第四步。
- 内核页表项暂时全是 RW + 可执行，没有 NX 与只读代码段。
- 用户态映射一个都没有，ring3 门建好了但没人进。
- HHDM 封顶 4 GiB，因为 PMM 位图只到 4 GiB。
- 旧的引导器页表不回收，物理页就这么泄漏 5 个左右，等有统一内存管理再说。

## 五、下一批的口径

内核线程 + 上下文切换。先做被动切换（`yield` 主动让出），跑通了再挂 PIT 做抢占，最后才让 ring3 进来。每一步都要能在 QEMU 里用一条命令复现现象，不能靠"看起来没崩"。
