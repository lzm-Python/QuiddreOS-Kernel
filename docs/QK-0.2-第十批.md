# QK 0.2 第十批：文件系统下沉，内核里没有 ATA 也没有 QFS 了

前两批搬走了键盘和鼠标。这一批搬的是最大的一块：ATA 端口编程和 QFS 的磁盘布局。
搬完之后内核不再认识"扇区""超级块""文件表"这些词，它只会发一条 44 字节的请求、
收一条 64 字节的答复、在 64 KiB 窗口里搬数据。

## 一、前提：给 ring3 开 IO 位图

用户态进程默认 `in`/`out` 一律 #GP。要让驱动自己敲端口，得在 TSS 里放一张 IO 位图：

```c
struct tss_block { struct tss t; uint8_t iopb[8192]; };
```

`iomap_base = sizeof(struct tss)`，TSS 的 limit 把位图一起盖住（8192 字节覆盖 65536 个端口）。
默认每位都是 1（禁止），只把 `0x1F0..0x1F7` 与 `0x3F6..0x3F7` 清零。
键盘的 `0x60/0x64` 不在里面——那是内核自己的。

## 二、请求 / 答复 / 窗口

```
内核 ──44 B 请求──▶ req 管道(fd 3) ──▶ fsd.qe ──▶ ATA 端口 / QFS 表
内核 ◀─64 B 答复── rep 管道(fd 4) ◀── fsd.qe
内核 ◀───── 64 KiB 共享窗口 @0x5000000 ─────▶ fsd.qe
```

请求：`op, off, len, flags, name[40], pad`；答复：`status, len, files, total, used, model[41]`。
六个 op：INFO / LIST / READ / WRITE / DEL / MKFS。

窗口是 16 张独立物理页，内核按页访问（`win_read` / `win_write`）——第一版把它们当成一整
块连续内存，结果超过 4 KiB 的部分读到的是"第一页后面的物理内存"，`ls` 里冒出两条乱码
文件，ELF 也会被读坏。这是这一批最大的坑。

内核上下文不能"阻塞"，所以等答复是 `sti; hlt` 自旋：定时器照常走，fsd 照常被调度，
超时 4 秒就报错返回。

## 三、自举：fsd 不能从盘上加载

文件服务要靠自己读盘，就不能先读盘再启动它。办法是把 `fsd.qe` 用 `objcopy` 编成
二进制对象链进内核镜像，`elf_load_blob()` 直接从内存装载。ISO 里那张 `qfs.img`
仍然由引导器读进内存，但内核只是把它作为"内存盘"映射到 fsd 的 `0x6000000`，
解析还是 fsd 的事。

## 四、API 名字没变，实现全换

`qfs_mounted / qfs_at / qfs_find / qfs_read_range / qfs_write_file / qfs_delete / qfs_mkfs`
这些名字都还在，所以 `gui.c`、`elf.c`、`file.c` 基本没动——只是背后从"直接读盘"变成 RPC。
内核侧新增 `fsrpc.c`（约 330 行），删掉 `ata.c`（224 行）与 `qfs.c`（376 行）。

控制台的 `disk` 现在写的是 `served by fsd.qe`，`ls` 写的是 `qfs via fsd.qe (ring3)`。

## 五、验收

- `smoke05.py all` 十二场景一次过，`EXCEPTION` 0；写 t1.txt 682 B 走的是
  "用户程序 → 系统调用 → 内核 RPC → fsd → ATA"，读回来一字不差。
- `smoke06.py` 跨重启仍是同一份盘：第二次开机 `ls` 有 `t1.txt 682 B`，
  `cat t1.txt` 两行正文 + A 块完整。
- 内核 `.text` 从 78 KB 降到 73.8 KB，`qk.elf` 320872 → 333568 B（涨的是内嵌的 fsd 与
  请求/答复代码，减的是 ATA/QFS）。

## 六、现在 ring0 还剩什么

调度、IPC、内存、中断转发、GUI（含窗口合成与 shell）。设备侧只剩 8042 的"读一个字节"、
PIC、定时器、帧缓冲这些无法绕开的部分。下一个能搬的是 GUI：需要先把帧缓冲以只写方式
映射给用户态合成器，再把 shell 挪成一个终端服务。
