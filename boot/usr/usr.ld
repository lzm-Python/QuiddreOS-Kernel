/* 第十七批：把代码和可写数据切成两个 PT_LOAD，内核才能给代码页关掉写权限（W^X） */
ENTRY(_start)
SECTIONS
{
    . = 0x1000000;
    .text   : ALIGN(4096) { *(.text*) }
    .rodata : ALIGN(4096) { *(.rodata*) }
    . = ALIGN(4096);
    .data   : ALIGN(4096) { *(.data*) }
    .bss    : ALIGN(16)   { *(.bss*) *(COMMON) }
}
