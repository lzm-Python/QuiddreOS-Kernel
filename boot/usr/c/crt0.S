/* QK 第五批：C 程序的入口。内核 iret 过来时只给了 rsp，没有 argc/argv */
    .section .text
    .global _start
_start:
    xorl    %ebp, %ebp
    xorl    %edi, %edi
    xorl    %esi, %esi
    call    main
    movl    %eax, %edi          /* main 的返回值当 exit code */
    movl    $2, %eax
    int     $0x80
1:  jmp     1b
