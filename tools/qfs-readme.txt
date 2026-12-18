Quiddre Kernel 0.2 (Basis) - qfs root
=====================================

This file lives on a QFS1 volume. QK reads it through ata pio when the
image is attached as a disk, or through a limine module when the machine
boots the iso alone.

Files here:
  hello.qe   ELF64, prints four lines through int 0x80, then exit(0)
  spin.qe    ELF64, busy loop in ring3, never yields, proves preemption
  readme.txt this file

4 KiB is enough for text; qfs has no write path yet, so nothing here can
be edited from inside the kernel. Write support is the next batch.
