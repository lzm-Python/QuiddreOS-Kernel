# QK 0.2 第四批：QFS 文件系统与 ELF 加载

日期：2026-12-18
从这一批开始，QK 能跑的不是“写死在镜像里的机器码”，而是**磁盘上的 ELF 程序**。

## 这一批做了什么

| 子项 | 文件 | 结果 |
|---|---|---|
| ATA PIO 块设备 | `kernel/ata.c` | primary master、LBA28、只读；IDENTIFY 取型号和容量 |
| QFS 格式与挂载 | `kernel/qfs.c` | 512 B 扇区、128 项文件表、单一根目录；ATA 与 limine 模块两个后端 |
| ELF64 加载器 | `kernel/elf.c` | 按 PT_LOAD 逐页分配、填数据、带 U 位映射，用户栈在 0x2000000 下方 |
| 主机侧 mkfs | `tools/mkfs_qfs.py` | 与内核结构体逐字节一致的 QFS 打包器 |
| 用户程序 | `boot/usr/hello.S` `spin.S` | `hello.qe` 四行输出后 exit(0)；`spin.qe` ring3 纯忙循环 |
| 控制台命令 | `kernel/gui.c` `kernel/main.c` | `disk` `ls` `cat FILE` `run FILE` |
| 冒烟测试 | `tools/smoke05.py` | 无盘（模块）/ 有盘（ata）两条路径都跑通 |

## QFS 布局（定死，别再改）

```
扇区 0        超级块 512 B
              magic "QFS1" | version 1 | block_size 512 | file_count
              table_sector 1 | data_sector 64 | total_sectors
扇区 1..16    文件表，128 项 × 64 B = 8192 B
扇区 64 起    文件数据，每个文件一段连续扇区
```

文件表项：`char name[40]; u32 start; u32 size; u32 flags; u32 pad[3];`
没有间接块、没有空闲位图、没有删除，第四批只要求“读得出来”。

## 两个后端，一套读接口

- **ATA**：`-drive file=qfs.img,format=raw,if=ide,index=0`，QEMU 要用 `-M pc`，
  q35 没有 legacy ide 端口 0x1F0。
- **limine 模块**：`module_path: boot():/boot/qfs.img`，引导器把整盘镜像读进内存，
  ISO 因此自带文件系统，只挂 ISO 也能 `ls` / `run`。

`qfs_read_range()` 对上层只暴露“文件 + 偏移 + 长度”，后端差异收在内部。

## 踩到的坑：两个段共用一页

第一版 `run hello.qe` 稳定 #PF，`rip=0x1000000 err=0x4 cr2=0x0`。
原因不是页表没建，而是 `.text`（vaddr 0x1000000，35 B）和 `.rodata`
（vaddr 0x1000023，264 B）落在**同一个 4 KiB 页**：

- 加载 `.text` 时分配页 A、写入、映射；
- 加载 `.rodata` 时又分配页 B、只填后半页、把同一虚拟地址重新映射成页 B；
- 页 A 被顶掉，入口处变成全零，执行 `00 00` 就是 `add [rax], al`，
  于是 cr2=0 的读故障。

修法：加载前先 `vmm_user_phys(vpg)`，已有映射就复用那个物理页，只往里补数据，
不再重新分配。一个页被多个段共用是链接器的正常行为，加载器必须容忍。

## 验证记录

`python3 tools/smoke05.py all`（-M pc + 16 MiB qfs 盘）

| 步骤 | 期望 | 结果 |
|---|---|---|
| 开机 | `ata: QEMU HARDDISK` + `qfs: mounted from ata, 3 files` | 通过 |
| 无盘开机 | `ata: primary master empty` + `qfs: mounted from module` | 通过 |
| `disk` | 型号、扇区数、后端、文件数 | 通过 |
| `ls` | hello.qe / spin.qe / readme.txt | 通过 |
| `cat readme.txt` | 文本完整、换行正常 | 通过 |
| `run hello.qe` | 5 页映射、task 排队、ring3 打四行、exit(0) | 通过 |
| `run spin.qe` | ring3 忙循环期间 `tasks` 仍可执行、桌面照常响应 | 通过（抢占在 CPL3 同样成立） |
| 模块后端 `run hello.qe` | 同上，不挂盘 | 通过 |

截图：`build/s5-1-desktop.png` … `s5-9-spin-mouse.png`。

## 还没做（第五批候选）

- QFS **写**路径：ATA 写扇区、free 位图、`mkfs`/`write` 进内核
- 每任务独立地址空间（现在共用一张 PML4，靠地址窗口错开）
- `argv`、`open/read` 系统调用化（现在读文件只在内核侧）
- 目录层级、文件删除、时间戳
