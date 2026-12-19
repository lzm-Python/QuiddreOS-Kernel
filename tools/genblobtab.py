#!/usr/bin/env python3
"""生成 build/blobtab.c：把内嵌进内核的程序镜像列成一张名字表。

内核不再有文件客户端，sys_spawn(name) 只在这里查名字；查不到就是 ENOENT，
不会去碰盘。
"""
import sys

def sym(name):
    return name.replace("-", "_").replace(".", "_")

def main():
    names = sys.argv[1:]
    out = []
    out.append('/* 自动生成：不要再手改，改 tools/genblobtab.py */')
    out.append('#include "k.h"')
    out.append('')
    for n in names:
        s = sym(n)
        out.append('extern const uint8_t _binary_%s_qe_start[];' % s)
        out.append('extern const uint8_t _binary_%s_qe_end[];' % s)
    out.append('')
    out.append('const struct kblob g_kblobs[] = {')
    for n in names:
        s = sym(n)
        out.append('    { "%s.qe", _binary_%s_qe_start, _binary_%s_qe_end },' % (n, s, s))
    out.append('};')
    out.append('')
    out.append('const int g_kblob_count = (int)(sizeof(g_kblobs) / sizeof(g_kblobs[0]));')
    out.append('')
    out.append('const struct kblob *kblob_find(const char *name, uint64_t *len) {')
    out.append('    if (!name || !name[0]) {')
    out.append('        return 0;')
    out.append('    }')
    out.append('    for (int i = 0; i < g_kblob_count; i++) {')
    out.append('        const char *a = g_kblobs[i].name;  /* "xxx.qe" */')
    out.append('        int n = 0;')
    out.append('        while (a[n] && a[n] != \'.\') { n++; }')
    out.append('        int k = 0;')
    out.append('        while (name[k] && k < n) {')
    out.append('            char ca = a[k], cb = name[k];')
    out.append('            if (ca >= \'A\' && ca <= \'Z\') { ca = (char)(ca + 32); }')
    out.append('            if (cb >= \'A\' && cb <= \'Z\') { cb = (char)(cb + 32); }')
    out.append('            if (ca != cb) { break; }')
    out.append('            k++;')
    out.append('        }')
    out.append('        if (k != n) { continue; }')
    out.append('        if (name[k] == 0 || name[k] == \'.\') {  /* \"hi\" 和 \"hi.qe\" 都认 */')
    out.append('            if (len) {')
    out.append('                *len = (uint64_t)(g_kblobs[i].end - g_kblobs[i].start);')
    out.append('            }')
    out.append('            return &g_kblobs[i];')
    out.append('        }')
    out.append('    }')
    out.append('    return 0;')
    out.append('}')
    print("\n".join(out))

main()
