CC      := clang
NASM    := nasm
LD      := ld.lld
LIMINE  := boot/limine/limine
XORRISO := xorriso

CFLAGS := --target=x86_64-elf -std=gnu11 -ffreestanding -fno-stack-protector \
          -fno-stack-check -fno-ident -fno-asynchronous-unwind-tables -fno-lto -fno-PIC -fno-pie \
          -mno-red-zone -fno-omit-frame-pointer \
          -mcmodel=kernel -mno-sse -mno-sse2 -mno-mmx -mno-80387 -mno-avx \
          -Wall -Wextra -Wno-unused-parameter -O2 -g -I. -Ikernel

LDFLAGS := -T linker.ld -nostdlib -static -z max-page-size=0x1000 -m elf_x86_64

SRCS_C := $(wildcard kernel/*.c)
OBJS   := $(SRCS_C:.c=.o) kernel/isr.o

KERNEL := qk.elf
ISO    := qk.iso
ISODIR := build/iso

.PHONY: all clean run run-gui iso

all: $(KERNEL)

kernel/font8x16.h: tools/genfont.py
	python3 tools/genfont.py > $@

kernel/fb.o: kernel/font8x16.h

kernel/%.o: kernel/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

kernel/%.o: kernel/%.asm
	$(NASM) -f elf64 $< -o $@

$(KERNEL): $(OBJS) linker.ld
	$(LD) $(LDFLAGS) -o $@ $(OBJS)
	@echo "built $@ ($$(stat -c%s $@) bytes)"

$(LIMINE):
	cd boot/limine && $(CC) -std=c99 -D_FILE_OFFSET_BITS=64 -O2 limine.c -o limine

iso: all $(LIMINE)
	rm -rf $(ISODIR)
	mkdir -p $(ISODIR)/boot/limine $(ISODIR)/EFI/BOOT
	cp $(KERNEL) $(ISODIR)/boot/qk.elf
	cp boot/limine.conf $(ISODIR)/boot/limine.conf
	cp boot/limine/limine-bios.sys boot/limine/limine-bios-cd.bin boot/limine/limine-uefi-cd.bin $(ISODIR)/boot/limine/
	cp boot/limine/BOOTX64.EFI $(ISODIR)/EFI/BOOT/
	$(XORRISO) -as mkisofs -b boot/limine/limine-bios-cd.bin \
		-no-emul-boot -boot-load-size 4 -boot-info-table \
		--efi-boot boot/limine/limine-uefi-cd.bin -efi-boot-part --efi-boot-image \
		--protective-msdos-label $(ISODIR) -o $(ISO)
	$(LIMINE) bios-install $(ISO)
	@echo "built $(ISO) ($$(stat -c%s $(ISO)) bytes)"

run: iso
	qemu-system-x86_64 -M q35 -m 256M -cdrom $(ISO) -serial stdio -display none -no-reboot

run-gui: iso
	qemu-system-x86_64 -M q35 -m 256M -cdrom $(ISO) -serial stdio -no-reboot

clean:
	rm -f kernel/*.o kernel/font8x16.h $(KERNEL) $(ISO)
	rm -rf build
