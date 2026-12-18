/* QK 0.2 第四批：从 QFS 加载的用户程序
 * 链接在 0x1000000，不依赖 libc，只走 int 0x80 的 write/exit。 */
    .section .text
    .global _start
_start:
    movl    $1, %eax            /* write(fd=1, msg, len) */
    movl    $1, %edi
    leaq    msg(%rip), %rsi
    movl    $msglen, %edx
    int     $0x80

    movl    $2, %eax            /* exit(0) */
    xorl    %edi, %edi
    int     $0x80

1:  jmp     1b

    .section .rodata
msg:
    .ascii  "[qe] hello.qe: this ELF came off a qfs disk image, not from the kernel\n"
    .ascii  "[qe] qfs read it through ata/limine-module, elf.c mapped the segments\n"
    .ascii  "[qe] this line is printed by ring3 through int 0x80 -> syscall_dispatch\n"
    .ascii  "[qe] exit(0) next, the scheduler collects the task\n"
    .set    msglen, . - msg
