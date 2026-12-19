# QK 0.2 第十五批：文件系统成为 ring3 服务

本批目标：把"用户程序怎么读文件"这件事从内核里彻底拿掉，验证内核对文件系统真的没有任何数据通路，
同时修掉上一批交付后暴露的三个错误。

## 一、先修错误

| 现象 | 根因 | 处理 |
| --- | --- | --- |
| 冒烟里 `moused.qe` 报 `[msd] pipe failed`，鼠标场景整段失效 | 管道池只有 8 条，fsd 这轮新开 2 条常驻服务管道后，后面的驱动/测试场景建不出管道 | `MAX_PIPES` 8 → 16 |
| 终端窗口只有 10 行可视区，`ls` 一屏就被撑满，`cat` 长文件被截断且不提示 | 输出环 10 行、窗口 700×400、折行 44 列 | 输出环 18 行、窗口 760×640、折行 58 列；`ls` 超出补 `... MORE`，`cat` 最多 240 行并补 `... TRUNCATED` |
| `fsd` 启动打印把 `g_model` 少传一个参数（`%s` 吃到整数） | 参数表写错 | 修正为 `printf(..., g_model, (int)g_sectors)` |

另外顺手把 wm 里 `cat` 的读取改成**按偏移分块**（每块 1000 B，最多 32 KiB），不再受单次 4 KiB 限制。

## 二、文件系统服务化（本批主菜）

上一批（b14）的做法是内核新开三条系统调用 18/19/20，替用户去问 `fsd.qe` 要文件。
这在能力上够用，但内核里因此留了一条"文件数据通路"——不是微内核该有的东西。

本批改成：**fsd.qe 自己开两条管道，把两端登记成名字，谁想读文件谁自己连。**

```
fsd.qe                          wm.qe
  sys_pipe(req)  ── req[0] 自己读
                 └─ req[1] 登记为 "fs.req"  ←── sys_connect("fs.req") 拿到写端
  sys_pipe(rep)  ── rep[1] 自己写
                 └─ rep[0] 登记为 "fs.rep"  ←── sys_connect("fs.rep") 拿到读端
```

协议仍是 44 字节请求 / 64 字节答复头：

```c
struct fsreq { unsigned op, off, len, flags; char name[40]; unsigned pad; };
struct fsrep { int status; unsigned len, files, total, used; char model[41]; unsigned char pad[3]; };
enum { FS_OP_INFO = 1, FS_OP_LIST = 2, FS_OP_READ = 3 };
```

- `INFO`：只回 64 字节头（文件数、总扇区、已用扇区、ATA 型号）。
- `LIST`：头里给长度，正文是 `name size\n` 拼接的文本（≤ 3100 B），客户端不用再解析 64 字节表项。
- `READ`：`off`/`len` 定位，单次最多 3000 B，客户端循环取完整个文件。
- 写/删/格式化**不开放给普通客户端**（`-5`），仍只走内核那条私有通道——后端写路径还没做权限模型，先不给。

`fsd` 主循环改成两边轮询：`fs.req` 与内核请求管道都设成非阻塞，谁有请求处理谁，都没有就 `sys_sleep(2)`。

内核这一侧：系统调用 **18/19/20 全部废除**，统一返回 `-38`（ENOSYS）；
`libc` 里的 `sys_fs_list` / `sys_fs_read` / `sys_fs_stat` 三个封装一并删除。
也就是说：**内核已经没有任何"替用户读文件"的入口，用户态程序要文件只能找 fsd.qe。**

## 三、内核还剩下什么

内核文件里的 QFS 相关代码在第十批就已经删干净（`ata.c`、`qfs.c` 不在内核里）。
现在内核里和文件有关的只剩 `kernel/fsrpc.c` 这一个**纯 RPC 客户端**，服务对象只有控制台自己的
`ls/cat/write/mkfs` 几条命令（安全模式下的兜底桌面）。它不含任何文件系统结构解析。

## 四、验证

`tools/smoke05.py all`（13 场景）全过，`EXCEPTION` 0、`panic` 0。
关键日志：

```
[fsd] ring3 fs service: fs.req=0 fs.rep=0 self=8
[svc] connect "fs.req" -> fd 3
[svc] connect "fs.rep" -> fd 4
```

- `ls`：10 个文件之后补 `... MORE`
- `cat readme.txt`：560 B 全文折行显示

`tools/smoke06.py`（跨重启持久化）与 `tools/smoke07.py`（开机自举直接进 wm）继续通过。

## 五、下一步

1. 输入也服务化：`kbdsvc` / `moused` 各自登记 `kbd.events` / `mouse.events`，wm 直接连，内核 IRQ 只做"把原始字节塞进驱动管道"。
2. 把兜底桌面的写/删/格式化抽成独立的 `fsadm.qe`（带口令），内核里那条私有通道彻底断掉。
3. 之后才是 `sh.qe`：控制台命令整体搬到用户态。
