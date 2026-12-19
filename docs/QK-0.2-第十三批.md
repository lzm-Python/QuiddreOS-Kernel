# QK 0.2 第十三批：输入也交给 ring3

内核名：`QK 0.2 (Basis)`　系统名：Quiddre VEK OS 0.2 Vertex

## 这一批干了什么

第十二批把屏幕交出去了，但 wm.qe 只是个动画，摸不着。这一批把**输入**也送出去：
内核把键盘字符和鼠标绝对坐标写成固定 16 字节一条的记录灌进管道，wm.qe 拿着读端，
自己画光标、自己判焦点、自己拖窗口、自己跑命令行。内核里没有任何一行代码知道窗口在哪。

- `kernel/event.c`：事件管道 + `event_arm()`。
  - 记录格式 `{ int type; int a; int b; int c; }`
  - `type 1` = 键盘，`a` 是 ASCII；`type 2` = 鼠标，`a`/`b` 是绝对坐标，`c` 是按键位
  - 内核自己是写端（`pipe_add_writer`），读端永远不该看到 EOF
- `kernel/keyboard.c`：在把字符放进内核队列之前先 `event_key()` 一份
- `kernel/mouse.c`：内核自己解包那条路径（`mouse_irq` 与 `mouse_apply`）算完绝对坐标后 `event_mouse()`
- `kernel/gui.c`：`wm` 命令下发改事件管道（落在 fd 5）并 `event_arm(1)`；wm 退出时 `event_arm(0)`。
  挂起期间内核照样把键盘队列倒空，免得残留字符在 wm 退出后被 shell 当成命令执行
- `boot/usr/c/wm.c` 重写：非阻塞读 fd 5，按下/抬起判定、标题栏拖拽、点击置顶焦点、命令行（help / ver / clear / quit / exit）

## 验收

```
wm
wm: input events on fd 5
wm: kernel painting suspended, task 5 owns 0x8000000
[wm] screen 1280x800 pitch 1280, events on fd 5
（把鼠标移到 INPUT 标题栏、按住拖动）
（敲 help 回车 → 窗口里出现 > HELP 与命令回显）
[wm] quit, screen released
wm: ring3 window manager gone, kernel painting back
```

截图：`build/s5-30-wm.png` 初始桌面，`build/s5-31b-drag.png` INPUT 窗口被拖到新位置并置顶
（DRAG ACTIVE / FOCUS INPUT，按钮显示 100），`build/s5-31-wm.png` 敲完 `help` 的回显，
`build/s5-32-wm-back.png` 输入 `quit` 退出后内核收回屏幕。

## 顺带说清的边界

内核现在只剩三件与图形有关的事：中断里把事件写进管道、把屏幕/画布映射出去、以及 wm 不在时的默认桌面兜底。
窗口位置、层叠、焦点、光标形状、命令行，全在 `wm.qe` 里——换掉 wm.qe 等于换掉整个桌面外观。
