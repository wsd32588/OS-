CC = riscv64-linux-gnu-gcc
CXX = clang++
LD = riscv64-linux-gnu-ld
AR = riscv64-linux-gnu-ar
OBJCOPY = riscv64-linux-gnu-objcopy
QEMU = qemu-system-riscv64

ARCH_FLAGS = -march=rv64imac_zicsr_zifencei \
             -mabi=lp64 \
             -mcmodel=medany \
             -mno-relax

CFLAGS = -Wall -Wextra $(OPTIMIZATION) -g \
         -ffreestanding \
         -fno-stack-protector \
         -fno-pie \
         -include $(KERNEL_CONFIG_HEADER) \
         -Iinclude \
         $(ARCH_FLAGS)

CXXFLAGS = --target=riscv64-unknown-elf \
           -std=c++20 -Wall -Wextra -Wpedantic \
           $(OPTIMIZATION) -g \
           -ffreestanding \
           -fno-exceptions -fno-rtti \
           -fno-threadsafe-statics \
           -fno-stack-protector -fno-pie \
           -include $(KERNEL_CONFIG_HEADER) \
           -fno-unwind-tables -fno-asynchronous-unwind-tables \
           -Iinclude -Ifreestanding \
           $(ARCH_FLAGS)

DEPFLAGS = -MMD -MP

USER_CFLAGS = $(ARCH_FLAGS) -std=c11 -Wall -Wextra $(OPTIMIZATION) -g \
    -ffreestanding -fno-builtin -fno-stack-protector -fno-pie \
    -fno-unwind-tables -fno-asynchronous-unwind-tables \
    -msmall-data-limit=0 -Iinclude -Iuser -Iuser/runtime
