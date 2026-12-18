/* 纯忙循环用户程序：不主动让出，用来证明定时器抢占在 ring3 同样生效 */
    .section .text
    .global _start
_start:
    movl    $1, %eax
    movl    $1, %edi
    leaq    msg(%rip), %rsi
    movl    $msglen, %edx
    int     $0x80

    xorl    %ecx, %ecx
1:  incl    %ecx
    jmp     1b

    .section .rodata
msg:
    .ascii  "[qe] spin.qe: burning cpu in ring3 with interrupts on, never yields\n"
    .set    msglen, . - msg
