/* QK 0.2 第五批：按需分页试验
 * 故意写没映射过的栈页(x1ff1000)和用户堆页(0x3000000)，让 #PF 去补页；
 * 两条都不该杀进程，程序最后照常打印并 exit(0)。 */
    .section .text
    .global _start
_start:
    movq    $0x1ff1000, %rax
    movq    $0x51514141, (%rax)      /* 栈往下长一页 */
    movq    $0x3000010, %rax
    movq    $0x51514242, (%rax)      /* 用户堆往上长一页 */
    movq    $0x1ff1000, %rax
    cmpq    $0x51514141, (%rax)      /* 读回来确认还在 */
    jne     1f

    movl    $1, %eax
    movl    $1, %edi
    leaq    msg(%rip), %rsi
    movl    $msglen, %edx
    int     $0x80

    movl    $2, %eax
    xorl    %edi, %edi
    int     $0x80

1:  movl    $1, %eax
    movl    $1, %edi
    leaq    bad(%rip), %rsi
    movl    $badlen, %edx
    int     $0x80
    movl    $2, %eax
    movl    $1, %edi
    int     $0x80

    .section .rodata
msg:
    .ascii  "[qe] demand paging: stack page 0x1ff1000 and heap page 0x3000000 both filled by #PF\n"
    .ascii  "[qe] the fault handler mapped them and returned, no kill\n"
    .set    msglen, . - msg
bad:
    .ascii  "[qe] demand paging failed, the value did not survive\n"
    .set    badlen, . - bad
