CC = gcc
OBJCOPY ?= objcopy
QEMU ?= qemu-system-i386

.PHONY: all run

all: build/boot.bin

build:
	mkdir -p $@

build/boot.o: boot.S | build
	$(CC) -m32 -c $< -o $@

build/main.o: main.c | build
	$(CC) -m32 -std=c11 -Os -Wall -Wextra -ffreestanding -fno-pie \
		-fno-stack-protector -fno-asynchronous-unwind-tables -c $< -o $@

build/boot.elf: build/boot.o build/main.o linker.ld
	$(LD) -m elf_i386 -T linker.ld build/boot.o build/main.o -o $@

build/boot.bin: build/boot.elf
	$(OBJCOPY) -O binary $< $@

run: build/boot.bin
	$(QEMU) -display none -serial none -monitor none -debugcon stdio \
		-nic none -no-reboot -boot order=a \
		-drive if=floppy,format=raw,readonly=on,file=$<
