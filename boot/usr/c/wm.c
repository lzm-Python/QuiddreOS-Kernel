/* QK 0.2 第十三批：ring3 窗口管理器（带输入）
 *
 * 屏幕：sys_screen_map 拿到 0x8000000 的整块帧缓冲，内核一帧不画。
 * 输入：连 kbdsvc.qe 的 "kbd" 字符流和 moused.qe 的 "mouse" 16 字节事件，内核不碰键盘鼠标。
 * 这里自己画光标、自己判焦点、自己拖窗口、自己跑命令行。
 */
#include "libc.h"

struct screen_info {
    int w, h, pitch_px, off_px, pages;
};

#define SCR_VA 0x8000000

static int W, H, PT, OF;
static unsigned *base;

/* 裁剪框：窗口内容一律不许画到自己外面去 */
static int cx0, cy0, cx1, cy1;

static void clip_all(void) {
    cx0 = 0;
    cy0 = 0;
    cx1 = W;
    cy1 = H;
}

static void clip_win(int x, int y, int w, int h) {
    cx0 = x < 0 ? 0 : x;
    cy0 = y < 0 ? 0 : y;
    cx1 = x + w > W ? W : x + w;
    cy1 = y + h > H ? H : y + h;
}

static void fill(int x, int y, int w, int h, unsigned c) {
    if (x < cx0) { w -= cx0 - x; x = cx0; }
    if (y < cy0) { h -= cy0 - y; y = cy0; }
    if (x + w > cx1) { w = cx1 - x; }
    if (y + h > cy1) { h = cy1 - y; }
    if (w <= 0 || h <= 0) {
        return;
    }
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= H) {
            continue;
        }
        unsigned *row = (unsigned *)&base[yy * PT];
        for (int i = 0; i < w; i++) {
            int xx = x + i;
            if (xx >= 0 && xx < W) {
                row[xx] = c;
            }
        }
    }
}

static const unsigned char *glyph(char c) {
    static const unsigned char tbl[][5] = {
        {0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},
        {0x3E,0x41,0x41,0x41,0x22},{0x7F,0x41,0x41,0x22,0x1C},
        {0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},
        {0x3E,0x41,0x49,0x49,0x7A},{0x7F,0x08,0x08,0x08,0x7F},
        {0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},
        {0x7F,0x08,0x14,0x22,0x41},{0x7F,0x40,0x40,0x40,0x40},
        {0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},
        {0x3E,0x41,0x41,0x41,0x3E},{0x7F,0x09,0x09,0x09,0x06},
        {0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},
        {0x46,0x49,0x49,0x49,0x31},{0x01,0x01,0x7F,0x01,0x01},
        {0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},
        {0x3F,0x40,0x38,0x40,0x3F},{0x63,0x14,0x08,0x14,0x63},
        {0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},
        {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},
        {0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},
        {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},
        {0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
        {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},
        {0x00,0x60,0x60,0x00,0x00},{0x08,0x08,0x08,0x08,0x08},
        {0x00,0x36,0x36,0x00,0x00},{0x00,0x00,0x00,0x00,0x00},
        {0x00,0x41,0x22,0x14,0x08},{0x00,0x08,0x14,0x22,0x41},
    };
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 32);
    }
    if (c >= 'A' && c <= 'Z') {
        return tbl[c - 'A'];
    }
    if (c >= '0' && c <= '9') {
        return tbl[26 + (c - '0')];
    }
    if (c == '.') {
        return tbl[36];
    }
    if (c == '-') {
        return tbl[37];
    }
    if (c == ':') {
        return tbl[38];
    }
    if (c == '>') {
        return tbl[40];
    }
    if (c == '<') {
        return tbl[41];
    }
    return tbl[39];
}

static void text(int x, int y, const char *s, int sc, unsigned c) {
    for (; *s; s++) {
        const unsigned char *g = glyph(*s);
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (1u << row)) {
                    fill(x + col * sc, y + row * sc, sc, sc, c);
                }
            }
        }
        x += 6 * sc;
    }
}

static void frame(int x, int y, int w, int h, unsigned c, int th) {
    fill(x, y, w, th, c);
    fill(x, y + h - th, w, th, c);
    fill(x, y, th, h, c);
    fill(x + w - th, y, th, h, c);
}

static int slen(const char *s) {
    int n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

/* ---------------- 窗口 ---------------- */

struct win {
    int x, y, w, h;
    const char *title;
    unsigned accent;
};

static struct win wins[2];
static int order[2] = { 1, 0 }; /* 后面的是顶层，终端默认在前 */

static struct win *top(void) { return &wins[order[1]]; }

static void raise_win(int i) {
    if (order[1] == i) {
        return;
    }
    order[0] = order[1];
    order[1] = i;
}

static int hit_title(struct win *w, int x, int y) {
    return x >= w->x && x < w->x + w->w && y >= w->y && y < w->y + 34;
}

static int hit_body(struct win *w, int x, int y) {
    return x >= w->x && x < w->x + w->w && y >= w->y && y < w->y + w->h;
}

/* ---------------- 命令行 ---------------- */

static char line[80];
static int llen;
#define OUT_LINES 18
static char out[OUT_LINES][64];
static int out_n;
static char lbuf[2048];
static char fbuf[4096];
static char g_img[65536]; /* run 用：整份 .qe 读进来再交给内核装载 */

/* 一行最多 50 列，超了就折到下一行，别被 63 字节的行缓冲截断 */
static void push_line(const char *s) {
    if (out_n == OUT_LINES) {
        for (int i = 1; i < OUT_LINES; i++) {
            for (int k = 0; k < 64; k++) {
                out[i - 1][k] = out[i][k];
            }
        }
        out_n = OUT_LINES - 1;
    }
    int i = 0;
    for (; s[i] && i < 63; i++) {
        out[out_n][i] = s[i];
    }
    out[out_n][i] = 0;
    out_n++;
}

static void push_out(const char *s) {
    int len = 0;
    while (s[len]) {
        len++;
    }
    if (len == 0) {
        push_line("");
        return;
    }
    int off = 0;
    while (off < len) {
        int chunk = len - off;
        if (chunk > 50) {
            chunk = 50;
        }
        char tmp[64];
        for (int i = 0; i < chunk; i++) {
            tmp[i] = s[off + i];
        }
        tmp[chunk] = 0;
        push_line(tmp);
        off += chunk;
    }
}

static void clear_out(void) {
    out_n = 0;
    for (int i = 0; i < OUT_LINES; i++) {
        out[i][0] = 0;
    }
}

static int utoa(unsigned long v, char *d) {
    char tmp[24];
    int n = 0;
    if (v == 0) { tmp[n++] = '0'; }
    while (v) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    int i = 0;
    while (n) { d[i++] = tmp[--n]; }
    d[i] = 0;
    return i;
}

static int same(const char *a, const char *b) {
    int i = 0;
    for (; a[i] && b[i]; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return a[i] == b[i];
}

static int g_quit;

/* ---------- ring3 文件服务客户端 ----------
 * 内核不再替用户读盘：连上 fsd.qe 登记的 fs.req / fs.rep 两条管道说话。
 */
struct fsreq {
    unsigned int op, off, len, flags;
    char name[40];
    unsigned int pad;
};
struct fsrep {
    int status;
    unsigned int len, files, total, used;
    char model[41];
    unsigned char pad[3];
};
enum { FS_OP_INFO = 1, FS_OP_LIST = 2, FS_OP_READ = 3, FS_OP_WRITE = 4, FS_OP_DEL = 5, FS_OP_MKFS = 6 };
/* 第十七批：写盘授权字开机向内核领，源码里不留常数 */
static unsigned int g_admin;

static int g_frq = -1;
static int g_frp = -1;

static int fs_svc(void) {
    if (g_frq >= 0) {
        return 0;
    }
    int a = (int)sys_connect("fs.req");
    int b = (int)sys_connect("fs.rep");
    if (a < 0 || b < 0) {
        g_frq = -1;
        g_frp = -1;
        return -1;
    }
    g_frq = a;
    g_frp = b;
    sys_set_nonblock(g_frp, 1);
    return 0;
}

static int fs_wait(void *dst, int len) {
    unsigned char *p = (unsigned char *)dst;
    int got = 0;
    for (int t = 0; t < 500 && got < len; t++) {
        long n = sys_read(g_frp, p + got, len - got);
        if (n > 0) {
            got += (int)n;
            t = 0;
        } else {
            sys_sleep(2);
        }
    }
    return got == len ? 0 : -1;
}

static struct fsrep g_last;   /* 最近一次答复头，INFO 的字段都在这儿 */

/* 一次调用：发 44 字节请求，收 64 字节头（READ/LIST 再收 len 字节正文） */
static int fs_call2(int op, const char *name, unsigned int off, unsigned int len,
                    unsigned int flags, const char *body, char *out, int outmax) {
    if (fs_svc() != 0) {
        return -9;
    }
    struct fsreq q;
    unsigned char *qp = (unsigned char *)&q;
    for (unsigned i = 0; i < sizeof(q); i++) {
        qp[i] = 0;
    }
    q.op = (unsigned int)op;
    q.off = off;
    q.len = (unsigned int)len;
    q.flags = flags;
    if (name) {
        int k = 0;
        for (; name[k] && k < 39; k++) {
            q.name[k] = name[k];
        }
        q.name[k] = 0;
    }
    if (sys_write(g_frq, &q, sizeof(q)) != (long)sizeof(q)) {
        return -8;
    }
    if (body && len) {
        unsigned int off2 = 0;
        while (off2 < len) {
            unsigned int chunk = len - off2;
            if (chunk > 3000) {
                chunk = 3000;
            }
            long w = sys_write(g_frq, body + off2, chunk);
            if (w <= 0) {
                return -8;
            }
            off2 += (unsigned int)w;
            sys_sleep(1);
        }
    }
    struct fsrep r;
    if (fs_wait(&r, sizeof(r)) != 0) {
        return -7;
    }
    g_last = r;
    if (r.status != 0) {
        return r.status;
    }
    if (r.len && out) {
        unsigned int want = r.len;
        if (want > (unsigned int)outmax) {
            want = (unsigned int)outmax;
        }
        if (fs_wait(out, (int)want) != 0) {
            return -6;
        }
        return (int)want;
    }
    return 0;
}

static int fs_call(int op, const char *name, unsigned int off, unsigned int len,
                   char *out, int outmax) {
    return fs_call2(op, name, off, len, 0, 0, out, outmax);
}


static void run_line(void) {
    if (llen == 0) {
        return;
    }
    line[llen] = 0;
    char echo[80];
    int i = 0;
    echo[i++] = '>';
    echo[i++] = ' ';
    for (int k = 0; k < llen && i < 78; k++) {
        echo[i++] = line[k];
    }
    echo[i] = 0;
    push_out(echo);

    if (same(line, "help")) {
        push_out("LS CAT F WRITE F TXT RM F RUN F");
        push_out("TASKS DISK TIME PCI MKFS VER");
        push_out("POWER OFF | POWER REBOOT | CLEAR | QUIT");
        push_out("DRAG A TITLE BAR TO MOVE");
    } else if (same(line, "ver")) {
        push_out("QUIDDRE VEK OS 0.2 VERTEX");
        push_out("QK 0.2 BASIS, WM.QE RING3");
    } else if (same(line, "ls")) {
        clear_out();
        int n = fs_call(FS_OP_LIST, 0, 0, 0, lbuf, (int)sizeof(lbuf));
        if (n <= 0) {
            push_out(n == -4 || n == -9 ? "LS: FS SERVICE DOWN" : "LS: NO FILESYSTEM");
        } else {
            int i = 0;
            int lines = 0;
            while (i < n && lines < OUT_LINES - 2) {
                char one[64];
                int j = 0;
                while (i < n && lbuf[i] != '\n' && j < 52) {
                    one[j++] = lbuf[i++];
                }
                int more = (i < n && lbuf[i] == '\n');
                while (i < n && lbuf[i] != '\n') {
                    i++;
                }
                if (more) {
                    i++;
                }
                one[j] = 0;
                push_out(one);
                lines++;
            }
            if (i < n) {
                push_out("... MORE");
            }
        }
    } else if (line[0] == 'c' && line[1] == 'a' && line[2] == 't' && line[3] == ' ') {
        const char *nm = line + 4;
        clear_out();
        int lines = 0;
        char one[64];
        int j = 0;
        int total = 0;
        int empty = 1;
        for (unsigned int off = 0; off < 32768 && lines < 240; off += 1000) {
            int n = fs_call(FS_OP_READ, nm, off, 1000, fbuf, (int)sizeof(fbuf));
            if (n == -4) {
                push_out("CAT: NOT FOUND");
                empty = 0;
                break;
            }
            if (n < 0) {
                push_out("CAT: FS SERVICE DOWN");
                empty = 0;
                break;
            }
            total += n;
            for (int i = 0; i < n && lines < 240; i++) {
                char ch = fbuf[i];
                if (ch == '\n') {
                    one[j] = 0;
                    push_out(j ? one : " ");
                    lines++;
                    j = 0;
                    continue;
                }
                if (ch == '\r') {
                    continue;
                }
                empty = 0;
                one[j++] = ch;
                if (j >= 50) {
                    one[j] = 0;
                    push_out(one);
                    lines++;
                    j = 0;
                }
            }
            if (n < 1000) {
                break;
            }
        }
        if (j > 0 && lines < 240) {
            one[j] = 0;
            push_out(one);
        }
        if (empty && total == 0) {
            push_out("CAT: EMPTY FILE");
        }
        if (lines >= 120) {
            push_out("... TRUNCATED");
        }
    } else if (line[0] == 'w' && line[1] == 'r' && line[2] == 'i' && line[3] == 't' && line[4] == 'e' && line[5] == ' ') {
        const char *rest = line + 6;
        char nm[41];
        int k = 0;
        while (rest[k] && rest[k] != ' ' && k < 39) {
            nm[k] = rest[k];
            k++;
        }
        nm[k] = 0;
        const char *txt = rest[k] ? rest + k + 1 : "";
        if (!nm[0]) {
            push_out("USAGE: WRITE FILE TEXT");
        } else {
            unsigned int len = (unsigned int)strlen(txt);
            int rc = fs_call2(FS_OP_WRITE, nm, 0, len, g_admin, txt, 0, 0);
            if (rc == 0) {
                char b[64];
                int j = 0;
                const char *w = "WROTE ";
                while (*w) { b[j++] = *w++; }
                for (int q = 0; nm[q] && j < 50; q++) { b[j++] = nm[q]; }
                b[j++] = ' ';
                b[j++] = (char)('0' + (len / 100) % 10);
                b[j++] = (char)('0' + (len / 10) % 10);
                b[j++] = (char)('0' + len % 10);
                b[j++] = 'B';
                b[j] = 0;
                push_out(b);
            } else if (rc == -13) {
                push_out("WRITE: NOT ALLOWED");
            } else {
                push_out("WRITE: FAILED");
            }
        }
    } else if (line[0] == 'r' && line[1] == 'm' && line[2] == ' ') {
        int rc = fs_call2(FS_OP_DEL, line + 3, 0, 0, g_admin, 0, 0, 0);
        push_out(rc == 0 ? "REMOVED" : (rc == -13 ? "RM: NOT ALLOWED" : "RM: FAILED"));
    } else if (line[0] == 'r' && line[1] == 'u' && line[2] == 'n' && line[3] == ' ') {
        /* run FILE [ARGS]：先把镜像整份读进来，再 spawn_image 带参数起 */
        const char *nm = line + 4;
        char pname[41];
        int pk = 0;
        while (nm[pk] && nm[pk] != ' ' && pk < 39) {
            pname[pk] = nm[pk];
            pk++;
        }
        pname[pk] = 0;
        const char *pargs = (nm[pk] == ' ') ? nm + pk + 1 : "";
        int total = 0;
        for (int off = 0; off + 3000 <= (int)sizeof(g_img); off += 3000) {
            int n = fs_call(FS_OP_READ, pname, (unsigned int)off, 3000, g_img + off, 3000);
            if (n <= 0) {
                break;
            }
            total += n;
            if (n < 3000) {
                break;
            }
        }
        long t = total > 0 ? sys_spawn_image(g_img, (unsigned)total, pargs) : -4;
        char b[48];
        int j = 0;
        const char *w = "TASK ";
        while (*w) { b[j++] = *w++; }
        if (t < 0) {
            b[j++] = '-';
            b[j++] = (char)('0' + (-t) % 10);
        } else {
            b[j++] = (char)('0' + (int)(t / 10) % 10);
            b[j++] = (char)('0' + (int)(t % 10));
        }
        b[j] = 0;
        push_out(b);
    } else if (same(line, "tasks")) {
        clear_out();
        int n = (int)sys_tasks(lbuf, (int)sizeof(lbuf));
        if (n <= 0) {
            push_out("TASKS: NONE");
        } else {
            int i = 0, lines = 0;
            while (i < n && lines < OUT_LINES - 2) {
                char one[64];
                int j = 0;
                while (i < n && lbuf[i] != '\n' && j < 60) {
                    one[j++] = lbuf[i++];
                }
                if (i < n && lbuf[i] == '\n') {
                    i++;
                }
                one[j] = 0;
                push_out(one);
                lines++;
            }
            if (i < n) {
                push_out("... MORE");
            }
        }
    } else if (same(line, "disk")) {
        clear_out();
        int rc = fs_call(FS_OP_INFO, 0, 0, 0, 0, 0);
        if (rc < 0) {
            push_out("DISK: FS SERVICE DOWN");
        } else {
            char t[96];
            int k = 0;
            const char *h = "DISK: ";
            while (*h) { t[k++] = *h++; }
            for (int i = 0; i < 40 && g_last.model[i]; i++) { t[k++] = g_last.model[i]; }
            t[k] = 0;
            push_out(t);
            k = 0;
            const char *h2 = "  FILES ";
            while (*h2) { t[k++] = *h2++; }
            k += utoa(g_last.files, t + k);
            const char *h3 = ", USED ";
            while (*h3) { t[k++] = *h3++; }
            k += utoa(g_last.used, t + k);
            const char *h5 = " OF ";
            while (*h5) { t[k++] = *h5++; }
            k += utoa(g_last.total, t + k);
            const char *h4 = " SEC, SERVED BY FSD.QE";
            while (*h4) { t[k++] = *h4++; }
            t[k] = 0;
            push_out(t);
        }
    } else if (same(line, "time")) {
        int v[7];
        if (sys_time(v) < 0) {
            push_out("TIME: RTC NOT READABLE");
        } else {
            char t[64];
            int k = 0;
            const char *h = "RTC ";
            while (*h) { t[k++] = *h++; }
            k += utoa((unsigned)v[0], t + k);
            t[k++] = '-';
            if (v[1] < 10) { t[k++] = '0'; }
            k += utoa((unsigned)v[1], t + k);
            t[k++] = '-';
            if (v[2] < 10) { t[k++] = '0'; }
            k += utoa((unsigned)v[2], t + k);
            t[k++] = ' ';
            if (v[3] < 10) { t[k++] = '0'; }
            k += utoa((unsigned)v[3], t + k);
            t[k++] = ':';
            if (v[4] < 10) { t[k++] = '0'; }
            k += utoa((unsigned)v[4], t + k);
            t[k++] = ':';
            if (v[5] < 10) { t[k++] = '0'; }
            k += utoa((unsigned)v[5], t + k);
            t[k] = 0;
            push_out(t);
        }
    } else if (same(line, "pci")) {
        clear_out();
        static char pb[1200];
        long n = sys_pci(pb, (int)sizeof(pb));
        if (n <= 0) {
            push_out("PCI: NO BUS FOUND");
        } else {
            int i = 0, lines = 0;
            while (i < n && lines < OUT_LINES - 2) {
                char one[64];
                int j = 0;
                while (i < n && pb[i] != '\n' && j < 52) {
                    one[j++] = pb[i++];
                }
                int more = (i < n && pb[i] == '\n');
                while (i < n && pb[i] != '\n') { i++; }
                if (more) { i++; }
                one[j] = 0;
                push_out(one);
                lines++;
            }
            if (i < n) {
                push_out("... MORE");
            }
        }
    } else if (line[0] == 'p' && line[1] == 'o' && line[2] == 'w' && line[3] == 'e' && line[4] == 'r') {
        const char *w = line + 5;
        while (*w == ' ') { w++; }
        if (w[0] == 'o' && w[1] == 'f') {
            push_out("ACPI POWER OFF");
            sys_power(0);
        } else if (w[0] == 'r') {
            push_out("ACPI REBOOT");
            sys_power(1);
        } else {
            push_out("POWER OFF | POWER REBOOT");
        }
    } else if (same(line, "mkfs")) {
        int rc = fs_call2(FS_OP_MKFS, 0, 0, 0, g_admin, 0, 0, 0);
        push_out(rc == 0 ? "QFS FORMATTED" : (rc == -13 ? "MKFS: NOT ALLOWED" : "MKFS: FAILED"));
    } else if (same(line, "dmesg")) {
        char *lg = (char *)malloc(4096);
        if (!lg) {
            push_out("DMESG: NO MEMORY");
        } else {
            memset(lg, 0, 4096); /* 先把页碰热，内核只做纯拷贝 */
            long n = sys_klog(lg, 4096);
            if (n <= 0) {
                push_out("DMESG: EMPTY");
            } else {
                int st = 0, lines = 0;
                for (long i = 0; i < n && lines < 120; i++) {
                    if (lg[i] == '\n' || i == n - 1) {
                        int e2 = (int)(lg[i] == '\n' ? i : i + 1);
                        char save = lg[e2];
                        lg[e2] = 0;
                        push_out(lg + st);
                        lg[e2] = save;
                        st = e2 + 1;
                        lines++;
                    }
                }
            }
            free(lg);
        }
    } else if (same(line, "mmap")) {
        unsigned char *p = (unsigned char *)sys_mmap(3 * 4096, 3);
        if (!p) {
            push_out("MMAP: FAILED");
        } else {
            char b[96];
            int k = 0;
            const char *h1 = "MMAP AT ";
            while (*h1) { b[k++] = *h1++; }
            unsigned long v = (unsigned long)p;
            for (int s = 60; s >= 0; s -= 4) {
                int d = (int)((v >> s) & 0xF);
                b[k++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
            }
            b[k] = 0;
            push_out(b);
            p[0] = 0xAA;
            p[4096] = 0xBB;
            p[8192] = 0xCC;
            push_out(p[0] == 0xAA && p[4096] == 0xBB && p[8192] == 0xCC ? "MMAP RW OK" : "MMAP RW BAD");
            long freed = sys_munmap(p, 3 * 4096);
            char b2[64];
            int j = 0;
            const char *h2 = "MUNMAP PAGES ";
            while (*h2) { b2[j++] = *h2++; }
            b2[j++] = (char)('0' + (freed % 10));
            b2[j] = 0;
            push_out(b2);
        }
    } else if (same(line, "clear")) {
        clear_out();
    } else if (same(line, "quit") || same(line, "exit")) {
        g_quit = 1;
    } else {
        char bad[80];
        int j = 0;
        const char *p = "UNKNOWN COMMAND: ";
        while (*p) {
            bad[j++] = *p++;
        }
        for (int k = 0; k < llen && j < 78; k++) {
            bad[j++] = line[k];
        }
        bad[j] = 0;
        push_out(bad);
    }
    llen = 0;
    line[0] = 0;
}

/* ---------------- 光标 ---------------- */

static int cx = 640, cy = 400, cbtn, prev_btn;
static int drag = -1, drag_dx, drag_dy;

static void draw_cursor(void) {
    /* 实心三角箭头：(0,0) (0,13) (9,9)，外加深色描边 */
    for (int y = 0; y < 14; y++) {
        int half = (y < 9) ? (y * 9 / 9) : (13 - y) * 9 / 4;
        for (int x = 0; x <= half; x++) {
            fill(cx + x, cy + y, 1, 1, (x == 0 || x == half || y == 0 || y == 13) ? 0x0A1020 : 0xF2F6FF);
        }
    }
}

int main(void) {
    long k = sys_fs_key();
    g_admin = k > 0 ? (unsigned int)k : 0;
    struct screen_info si;
    long rc = sys_screen_map(&si);
    if (rc < 0) {
        puts("[wm] no screen");
        return 1;
    }
    W = si.w;
    H = si.h;
    PT = si.pitch_px;
    OF = si.off_px;
    base = (unsigned *)(SCR_VA + (unsigned long)OF * 4);
    printf("[wm] screen %dx%d pitch %d\n", W, H, PT);

    wins[0].x = 40;  wins[0].y = 60;  wins[0].w = 640; wins[0].h = 660;
    wins[0].title = "TERMINAL - USER SPACE"; wins[0].accent = 0x4FA8FF;
    wins[1].x = 820; wins[1].y = 80;  wins[1].w = 410; wins[1].h = 300;
    wins[1].title = "INPUT"; wins[1].accent = 0x58D68D;

    cx = W / 2;
    cy = H / 2;

    /* 驱动是 ring3 服务，界面按名字连上去；连不上就先空转等 */
    int kfd = -1, mfd = -1;
    for (int i = 0; i < 200 && kfd < 0; i++) {
        kfd = (int)sys_connect("kbd");
        if (kfd < 0) {
            sys_sleep(10);
        }
    }
    for (int i = 0; i < 200 && mfd < 0; i++) {
        mfd = (int)sys_connect("mouse");
        if (mfd < 0) {
            sys_sleep(10);
        }
    }
    printf("[wm] kbd fd %d, mouse fd %d\n", kfd, mfd);
    sys_console_off(); /* 自己的日志走串口，别回灌到自己的终端 */

    /* 控制台服务：把"打印"这件事也变成 ring3 的一个服务 */
    int cfd = -1;
    int cpp[2];
    if (sys_pipe(cpp) == 0 && sys_register("console", cpp[1]) >= 0) {
        cfd = cpp[0];
        sys_set_nonblock(cfd, 1);
        printf("[wm] console service on fd %d\n", cfd);
    }
    if (kfd >= 0) {
        sys_set_nonblock(kfd, 1);
    }
    if (mfd >= 0) {
        sys_set_nonblock(mfd, 1);
    }

    push_out("STANDALONE WM.QE, RING3");
    push_out("TYPE HELP AND PRESS ENTER");
    push_out("CLICK A TITLE BAR TO FOCUS");

    static char con_line[80];
    int con_len = 0;
    int rec[4];
    unsigned t = 0;
    while (!g_quit) {
        /* 子进程收尸：死一个报一个，不阻塞 */
        for (int rnd = 0; rnd < 4; rnd++) {
            int ec = 0;
            long reaped = sys_wait_nb(-1, &ec);
            if (reaped <= 0) {
                break;
            }
            char b[48];
            int j = 0;
            const char *w0 = "EXIT TASK ";
            while (*w0) { b[j++] = *w0++; }
            int tid = (int)(reaped >> 8);
            b[j++] = (char)('0' + (tid / 10) % 10);
            b[j++] = (char)('0' + tid % 10);
            const char *w1 = " CODE ";
            while (*w1) { b[j++] = *w1++; }
            if (ec < 0) {
                b[j++] = '-';
                ec = -ec;
            }
            b[j++] = (char)('0' + (ec / 10) % 10);
            b[j++] = (char)('0' + ec % 10);
            b[j] = 0;
            push_out(b);
        }
        /* 键盘：一条一个字符 */
        if (kfd >= 0) {
            for (;;) {
                char ch = 0;
                int n = (int)sys_read(kfd, &ch, 1);
                if (n < 1) {
                    break;
                }
                if (ch == '\n') {
                    run_line();
                } else if (ch == 8) {
                    if (llen > 0) {
                        llen--;
                        line[llen] = 0;
                    }
                } else if (ch >= 32 && ch < 127 && llen < 78) {
                    line[llen++] = ch;
                    line[llen] = 0;
                }
            }
        }
        /* 控制台服务：别的程序 printf 进来的字，落到终端窗口 */
        if (cfd >= 0) {
            char cb[64];
            for (int round = 0; round < 4; round++) {
                int n = (int)sys_read(cfd, cb, sizeof(cb));
                if (n < 1) {
                    break;
                }
                for (int i = 0; i < n; i++) {
                    char ch = cb[i];
                    if (ch == '\n') {
                        con_line[con_len] = 0;
                        push_out(con_line);
                        con_len = 0;
                    } else if (ch != '\r' && con_len < 78) {
                        con_line[con_len++] = ch;
                    }
                }
            }
        }
        /* 鼠标：一条 16 字节记录 */
        if (mfd >= 0) {
            for (;;) {
                int n = (int)sys_read(mfd, rec, sizeof(rec));
                if (n < 16) {
                    break;
                }
                if (rec[0] == 2) {
                    cx = rec[1];
                    cy = rec[2];
                    cbtn = rec[3] & 7;
                }
            }
        }

        /* 按下：先判焦点，再判要不要拖 */
        if ((cbtn & 1) && !(prev_btn & 1)) {
            int i = order[1];
            if (hit_title(&wins[i], cx, cy)) {
                drag = i;
                drag_dx = cx - wins[i].x;
                drag_dy = cy - wins[i].y;
            } else if (hit_body(&wins[i], cx, cy)) {
                raise_win(i);
            } else {
                int j = order[0];
                if (hit_title(&wins[j], cx, cy)) {
                    raise_win(j);
                    drag = j;
                    drag_dx = cx - wins[j].x;
                    drag_dy = cy - wins[j].y;
                } else if (hit_body(&wins[j], cx, cy)) {
                    raise_win(j);
                }
            }
        }
        if (!(cbtn & 1)) {
            drag = -1;
        }
        if (drag >= 0) {
            struct win *w = &wins[drag];
            w->x = cx - drag_dx;
            w->y = cy - drag_dy;
            if (w->x < -w->w + 60) { w->x = -w->w + 60; }
            if (w->x > W - 60) { w->x = W - 60; }
            if (w->y < 0) { w->y = 0; }
            if (w->y > H - 40) { w->y = H - 40; }
        }
        prev_btn = cbtn;

        /* 背景 */
        clip_all();
        for (int y = 0; y < H; y++) {
            unsigned r = (unsigned)(8 + y * 16 / H);
            unsigned g = (unsigned)(14 + y * 26 / H);
            unsigned b = (unsigned)(30 + y * 58 / H);
            fill(0, y, W, 1, (r << 16) | (g << 8) | b);
        }

        /* 顶栏 */
        fill(0, 0, W, 28, 0x101A2C);
        fill(0, 28, W, 1, 0x22304A);
        fill(8, 6, 16, 16, 0x4FA8FF);
        text(30, 8, "QUIDDRE VEK OS 0.2 - WM.QE RING3", 2, 0xDCE8FF);
        text(W - 300, 9, "INPUT: KEYBOARD + MOUSE", 2, 0x58D68D);

        /* 两个窗口 */
        for (int k = 0; k < 2; k++) {
            int i = order[k];
            struct win *w = &wins[i];
            int focus = (k == 1);
            clip_win(w->x, w->y, w->w, w->h);
            fill(w->x, w->y, w->w, w->h, 0x0E1526);
            frame(w->x, w->y, w->w, w->h, focus ? w->accent : 0x2C4066, 1);
            fill(w->x + 1, w->y + 1, w->w - 2, 26, focus ? 0x16233A : 0x121A2C);
            text(w->x + 10, w->y + 8, w->title, 2, focus ? w->accent : 0x6C7E9C);
            fill(w->x + w->w - 22, w->y + 9, 12, 12, 0x8A2A2A);
            fill(w->x + 1, w->y + 27, w->w - 2, 1, 0x22304A);
        }

        /* 终端内容 */
        {
            struct win *w = &wins[0];
            clip_win(w->x + 1, w->y + 28, w->w - 2, w->h - 29);
            for (int i = 0; i < out_n; i++) {
                text(w->x + 16, w->y + 44 + i * 26, out[i], 2, 0xBFD4F2);
            }
            int py = w->y + w->h - 34;
            text(w->x + 16, py, ">", 2, 0x4FA8FF);
            text(w->x + 32, py, line, 2, 0xF2F6FF);
            if ((t / 20) & 1) {
                fill(w->x + 32 + llen * 12, py, 10, 14, 0x4FA8FF);
            }
        }

        /* 输入窗口内容 */
        {
            struct win *w = &wins[1];
            clip_win(w->x + 1, w->y + 28, w->w - 2, w->h - 29);
            char b[32];
            text(w->x + 16, w->y + 46, "MOUSE", 2, 0x8FB4E8);
            int j = 0;
            b[j++] = (char)('0' + (cx / 1000 % 10));
            b[j++] = (char)('0' + (cx / 100 % 10));
            b[j++] = (char)('0' + (cx / 10 % 10));
            b[j++] = (char)('0' + (cx % 10));
            b[j++] = ' ';
            b[j++] = (char)('0' + (cy / 1000 % 10));
            b[j++] = (char)('0' + (cy / 100 % 10));
            b[j++] = (char)('0' + (cy / 10 % 10));
            b[j++] = (char)('0' + (cy % 10));
            b[j] = 0;
            text(w->x + 110, w->y + 46, b, 2, 0xDCE8FF);

            text(w->x + 16, w->y + 84, "BUTTONS", 2, 0x8FB4E8);
            j = 0;
            b[j++] = (char)('0' + (cbtn & 1));
            b[j++] = (char)('0' + ((cbtn >> 1) & 1));
            b[j++] = (char)('0' + ((cbtn >> 2) & 1));
            b[j] = 0;
            text(w->x + 130, w->y + 84, b, 2, 0xDCE8FF);

            text(w->x + 16, w->y + 122, "DRAG", 2, 0x8FB4E8);
            text(w->x + 110, w->y + 122, drag >= 0 ? "ACTIVE" : "IDLE", 2,
                 drag >= 0 ? 0x58D68D : 0x6C7E9C);

            text(w->x + 16, w->y + 160, "FOCUS", 2, 0x8FB4E8);
            text(w->x + 120, w->y + 160, order[1] == 0 ? "TERMINAL" : "INPUT", 2, 0xE8C46A);

            text(w->x + 16, w->y + 200, "KERNEL UI: NONE", 2, 0x58D68D);
        }

        /* 底栏 */
        fill(0, H - 30, W, 30, 0x101A2C);
        fill(0, H - 31, W, 1, 0x22304A);
        fill(8, H - 26, 26, 22, 0x4FA8FF);
        text(14, H - 22, "QK", 2, 0x08101C);
        fill(44, H - 24, 60, 18, 0x24395C);
        text(52, H - 20, "WM", 2, 0xDCE8FF);
        fill(110, H - 24, 60, 18, 0x18243C);
        text(118, H - 20, "SH", 2, 0x8FB4E8);
        text(180, H - 22, "TYPE QUIT + ENTER TO GIVE THE SCREEN BACK", 2, 0x8FB4E8);

        clip_all();
        draw_cursor();

        t++;
        sys_sleep(40);
    }

    sys_screen_release();
    puts("[wm] quit, screen released");
    return 0;
}
