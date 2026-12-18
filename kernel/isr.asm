; QK 0.2 - descriptor loading, own stack, interrupt stubs (NASM, x86_64)
bits 64

section .text

; our own kernel stack. the bootloader's stack lives in low memory reached
; through HHDM, which is not where a kernel should be running.
global kstack_bottom
global kstack_top
global kmain
extern kmain_main

kmain:
    mov rsp, kstack_top
    xor rbp, rbp
    call kmain_main
.hang:
    hlt
    jmp .hang

global gdt_load
gdt_load:
    lgdt [rdi]
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov fs, ax
    mov gs, ax
    pop rdi
    push qword 0x08
    push rdi
    retfq

global idt_load
idt_load:
    lidt [rdi]
    ret

global tss_load
tss_load:
    ltr di
    ret

; run with a deliberately broken stack pointer, then raise a breakpoint.
; the CPU cannot build an exception frame there, that faults again, and the
; second fault becomes a double fault which the CPU re-runs on TSS.ist1.
global dfault_trip
dfault_trip:
    mov rsp, rdi
    int3
    cli
.hang:
    hlt
    jmp .hang

extern isr_dispatch

%macro ISR_NOERR 1
global isr%1
isr%1:
    push qword 0
    push qword %1
    jmp isr_common
%endmacro

%macro ISR_ERR 1
global isr%1
isr%1:
    push qword %1
    jmp isr_common
%endmacro

ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_ERR   21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_ERR   29
ISR_ERR   30
ISR_NOERR 31

%assign v 32
%rep 16
ISR_NOERR v
%assign v v+1
%endrep

; 系统调用门：用户态 int 0x80 从这里进来
ISR_NOERR 128
; 内核自愿让出门：只有 ring0 会 int 0x81
ISR_NOERR 129

; ---------------------------------------------
; 进 ring3 / 回 ring0
;   proc_enter(rip, rsp, rflags)   rdi, rsi, rdx
; iretq 之后 CPU 在 CPL3 跑，只有 int 0x80 能回来；
; 回来时 proc_leave 把栈换回这里保存的 sp 再 ret，
; 等于一次手工的 longjmp，ring0 现场原封不动。
; ---------------------------------------------
global proc_enter
proc_enter:
    mov [rel g_kret_sp], rsp
    mov ax, 0x33            ; ring3 data（GDT 第 6 项，RPL3）
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    push qword 0x33         ; ss
    push rsi                ; rsp
    push rdx                ; rflags
    push qword 0x2B         ; cs（GDT 第 5 项，RPL3）
    push rdi                ; rip
    iretq

; switch_to(saved_rsp)：调度器换栈的唯一出口
;   进去以后不再返回本函数，而是直接跑到 isr_return 收尾
global switch_to
switch_to:
    mov rsp, rdi
    jmp isr_return

global proc_leave
proc_leave:
    mov ax, 0x10            ; 回到 ring0 数据段
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov rsp, [rel g_kret_sp]
    sti                     ; 中断门进来时 IF 被清，绕过 iretq 就必须自己开回来
    ret

isr_common:
    push r15
    push r14
    push r13
    push r12
    push r11
    push r10
    push r9
    push r8
    push rbp
    push rdi
    push rsi
    push rdx
    push rcx
    push rbx
    push rax

    cld
    mov rdi, rsp
    call isr_dispatch

global isr_return
isr_return:

    pop rax
    pop rbx
    pop rcx
    pop rdx
    pop rsi
    pop rdi
    pop rbp
    pop r8
    pop r9
    pop r10
    pop r11
    pop r12
    pop r13
    pop r14
    pop r15
    add rsp, 16
    iretq

section .bss
align 16
kstack_bottom:
    resb 32768
kstack_top:

section .data
align 8
global g_kret_sp
g_kret_sp:
    dq 0

section .note.GNU-stack noalloc noexec nowrite progbits
