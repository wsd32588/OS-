CC = riscv64-linux-gnu-gcc
.DEFAULT_GOAL := all
CXX = clang++
LD = riscv64-linux-gnu-ld
AR = riscv64-linux-gnu-ar
OBJCOPY = riscv64-linux-gnu-objcopy
QEMU = qemu-system-riscv64
HOST_CC ?= cc
HOST_CXX ?= c++
CMAKE ?= cmake
CTEST ?= ctest
TEST_BUILD_DIR ?= test/build/cmake
SYNC_DEST ?= /mnt/d/PROJECTS/C/tinyos
OPTIMIZATION ?= -O0
KERNEL_TRACE ?= 0
CONSOLE_MODE ?= kdbg
BLOCK_PROBE ?= 0
DISK_FS ?=0
QEMU_DISK_IMAGE ?=
QEMU_DISK_READONLY ?= on

ifeq ($(CONSOLE_MODE),kdbg)
CONSOLE_USER_IO := 0
else ifeq ($(CONSOLE_MODE),user)
CONSOLE_USER_IO := 1
else
$(error CONSOLE_MODE must be kdbg or user)
endif

KERNEL_CONFIG_HEADER = build/kernel_config.h
KERNEL_LINKER_SCRIPT = kernel/arch/riscv/linker.ld
ifneq ($(KERNEL_TRACE),0)
ifneq ($(KERNEL_TRACE),1)
$(error KERNEL_TRACE must be 0 or 1)
endif
endif
ifneq ($(BLOCK_PROBE),0)
ifneq ($(BLOCK_PROBE),1)
$(error BLOCK_PROBE must be 0 or 1)
endif
endif
ifneq ($(DISK_FS),0)
ifneq ($(DISK_FS),1)
$(error DISK_FS must be 0 or 1)
endif
endif
ifeq ($(BLOCK_PROBE),1)
ifeq ($(DISK_FS),1)
$(error BLOCK_PROBE=1 and DISK_FS=1 are mutually exclusive)
endif
endif
ifneq ($(QEMU_DISK_READONLY),on)
ifneq ($(QEMU_DISK_READONLY),off)
$(error QEMU_DISK_READONLY must be on or off)
endif
endif

TASK_STRESS_ROUNDS ?= 500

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
           -std=c++20 -Wall -Wextra -Wpedantic $(OPTIMIZATION) -g \
           -ffreestanding \
           -fno-exceptions -fno-rtti -fno-threadsafe-statics \
           -fno-stack-protector -fno-pie \
           -include $(KERNEL_CONFIG_HEADER) \
           -fno-unwind-tables -fno-asynchronous-unwind-tables \
           -Iinclude \
		   -Ifreestanding \
           $(ARCH_FLAGS)

DEPFLAGS = -MMD -MP

USER_BUILD_DIR = user/build

USER_COMMON_OBJS = \
    $(USER_BUILD_DIR)/start.o \
    $(USER_BUILD_DIR)/syscall.o
USER_STRING_LIB = $(USER_BUILD_DIR)/lib_string.a
USER_DEMO_OBJS = $(USER_COMMON_OBJS) \
    $(USER_BUILD_DIR)/main.o
USER_WORKER_OBJS = $(USER_COMMON_OBJS) \
    $(USER_BUILD_DIR)/worker.o \
    $(USER_BUILD_DIR)/matmul_demo.o
USER_MATVEC_OBJS = $(USER_COMMON_OBJS) \
    $(USER_BUILD_DIR)/matvec_main.o \
    $(USER_BUILD_DIR)/matvec.o
USER_OBJS = $(sort $(USER_DEMO_OBJS) $(USER_WORKER_OBJS) $(USER_MATVEC_OBJS) $(USER_BUILD_DIR)/lib_string.o)

USER_CFLAGS = $(ARCH_FLAGS) -std=c11 -Wall -Wextra $(OPTIMIZATION) -g \
    -ffreestanding -fno-builtin -fno-stack-protector -fno-pie \
    -fno-unwind-tables -fno-asynchronous-unwind-tables \
    -msmall-data-limit=0 -Iinclude -Iuser

OBJS = \
    kernel/arch/riscv/entry.o \
    kernel/boot/main.o \
    kernel/boot/private/kernel_vm.o \
    kernel/boot/private/demo_tasks.o \
    kernel/boot/private/boot_stages.o \
    kernel/boot/private/boot_tasks.o \
	kernel/console/console_device.o \
	kernel/console/console_service.o \
	kernel/debug/console.o \
    kernel/debug/file_view.o \
    kernel/mm/pmm.o \
	kernel/mm/user_loader.o \
    kernel/arch/riscv/trap_entry.o \
    kernel/arch/riscv/task_context.o \
    kernel/arch/riscv/trap.o \
    kernel/arch/riscv/sbi.o \
    kernel/arch/riscv/panic.o \
	kernel/fs/builtin_fs.o \
	kernel/fs/file_syscall.o \
	kernel/fs/pipe_buffer.o \
	kernel/fs/open_file.o \
	kernel/fs/file_descriptor_table.o \
	kernel/fs/file_service.o \
    kernel/storage/block_cache.o \
    kernel/storage/data_bitmap.o \
    kernel/storage/disk_directory.o \
    kernel/storage/disk_file.o \
    kernel/storage/disk_inode.o \
    kernel/storage/superblock.o \
    kernel/arch/riscv/timer.o \
    kernel/task/sched.o \
	kernel/task/task.o \
	kernel/task/task_table.o \
    kernel/task/user_task_create.o \
    kernel/task/user_task_exec.o \
    kernel/task/user_task_exit.o \
    kernel/arch/riscv/vm.o \
    kernel/arch/riscv/vm_arch.o \
	kernel/runtime/cpp_runtime.o \
    kernel/user/user_entry.o \
    kernel/task/syscall_dispatch.o \
    kernel/mm/user_memory.o \
    kernel/mm/user_access.o \
	kernel/mm/user_address_space.o \
	kernel/process/bind.o \
	kernel/process/process.o \
	kernel/process/spawn.o \
	kernel/process/builtin_program.o \
    kernel/user/user_image.o \
    kernel/user/user_elf.o \
    lib/string.o \
    drivers/uart.o


DEPS = $(OBJS:.o=.d) $(USER_OBJS:.o=.d)

.PHONY: all user matvec-disk clean compdb debug qemu sync sync-dry-run test test-qemu test-stress test-process FORCE

all: kernel.elf

# Rebuild kernel objects when a configuration value changes.
$(KERNEL_CONFIG_HEADER): FORCE
	@mkdir -p $(dir $@)
	@printf '%s\n' \
		'#define TINYOS_KERNEL_TRACE $(KERNEL_TRACE)' \
		'#define TINYOS_CONSOLE_USER_IO $(CONSOLE_USER_IO)' \
		'#define TINYOS_BLOCK_PROBE $(BLOCK_PROBE)' \
		'#define TINYOS_DISK_FS $(DISK_FS)' > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv -f $@.tmp $@; fi

FORCE:

ifneq ($(filter 1,$(BLOCK_PROBE) $(DISK_FS)),)
OBJS += kernel/drivers/virtio_block.o
endif
$(OBJS): $(KERNEL_CONFIG_HEADER)


user: $(USER_BUILD_DIR)/demo.bin $(USER_BUILD_DIR)/worker.elf $(USER_BUILD_DIR)/matvec.elf

matvec-disk: $(USER_BUILD_DIR)/matvec.raw

$(USER_BUILD_DIR)/demo.elf: $(USER_DEMO_OBJS) $(USER_STRING_LIB) user/user.ld
	$(LD) --no-relax -T user/user.ld $(USER_DEMO_OBJS) $(USER_STRING_LIB) -o $@

$(USER_BUILD_DIR)/worker.elf: $(USER_WORKER_OBJS) $(USER_STRING_LIB) user/user.ld
	$(LD) --no-relax -T user/user.ld $(USER_WORKER_OBJS) $(USER_STRING_LIB) -o $@

$(USER_BUILD_DIR)/matvec.elf: $(USER_MATVEC_OBJS) $(USER_STRING_LIB) user/user.ld
	$(LD) --no-relax -T user/user.ld $(USER_MATVEC_OBJS) $(USER_STRING_LIB) -o $@

$(USER_BUILD_DIR)/matvec.raw: $(USER_BUILD_DIR)/matvec.elf tools/make_program_disk.py
	python3 tools/make_program_disk.py "$<" "$@.tmp"
	mv "$@.tmp" "$@"

kernel/user/user_entry.o: $(USER_BUILD_DIR)/demo.bin \
    $(USER_BUILD_DIR)/demo.elf $(USER_BUILD_DIR)/worker.elf

$(USER_BUILD_DIR):
	mkdir -p $@

$(USER_BUILD_DIR)/lib_string.o: lib/string.c | $(USER_BUILD_DIR)
	$(CC) $(USER_CFLAGS) $(DEPFLAGS) -c $< -o $@

$(USER_STRING_LIB): $(USER_BUILD_DIR)/lib_string.o
	$(AR) rcs $@ $<

$(USER_BUILD_DIR)/%.o: user/%.c | $(USER_BUILD_DIR)
	$(CC) $(USER_CFLAGS) $(DEPFLAGS) -c $< -o $@

$(USER_BUILD_DIR)/%.o: user/%.S | $(USER_BUILD_DIR)
	$(CC) $(USER_CFLAGS) $(DEPFLAGS) -c $< -o $@

$(USER_BUILD_DIR)/demo.bin: $(USER_BUILD_DIR)/demo.elf
	$(OBJCOPY) -O binary $< $@

kernel/user/user_entry.o: $(USER_BUILD_DIR)/demo.bin

%.o: %.c
	$(CC) $(CFLAGS) $(DEPFLAGS) -c $< -o $@

%.o: %.cpp
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) -c $< -o $@

%.o: %.S
	$(CC) $(CFLAGS) $(DEPFLAGS) -c $< -o $@

kernel.elf: $(OBJS) $(KERNEL_LINKER_SCRIPT)
	$(LD) -T $(KERNEL_LINKER_SCRIPT) $(OBJS) -o $@

qemu: kernel.elf
	@image="$(QEMU_DISK_IMAGE)"; \
	if [ -n "$$image" ]; then \
		$(QEMU) \
			-machine virt \
			-m 128M \
			-nographic \
			-bios default \
			-kernel kernel.elf \
			-global virtio-mmio.force-legacy=false \
			-drive "if=none,format=raw,readonly=$(QEMU_DISK_READONLY),id=tinyosdisk,file=$$image" \
			-device virtio-blk-device,drive=tinyosdisk,bus=virtio-mmio-bus.0; \
	else \
		$(QEMU) \
			-machine virt \
			-m 128M \
			-nographic \
			-bios default \
			-kernel kernel.elf; \
	fi

debug: kernel.elf
	$(QEMU) \
		-machine virt \
		-m 128M \
		-nographic \
		-bios default \
		-kernel kernel.elf \
		-S \
		-gdb tcp:127.0.0.1:2600

test:
	$(CMAKE) -S test -B "$(TEST_BUILD_DIR)" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
		-DCMAKE_C_COMPILER="$(HOST_CC)" -DCMAKE_CXX_COMPILER="$(HOST_CXX)"
	$(CMAKE) --build "$(TEST_BUILD_DIR)"
	$(CTEST) --test-dir "$(TEST_BUILD_DIR)" --output-on-failure

test-qemu:
	python3 test/verify_prepare_rollback.py
	python3 test/verify_task_creation_rollback.py

test-stress: test
	python3 test/verify_task_table_stress.py --rounds "$(TASK_STRESS_ROUNDS)"

test-process:
	python3 test/verify_process_regression.py

compdb: test
	bear -- $(MAKE) -B all
	python3 test/merge_compile_commands.py compile_commands.json "$(TEST_BUILD_DIR)/compile_commands.json"

clean:
	rm -f kernel/*.o kernel/*.d drivers/*.o drivers/*.d kernel.elf \
		kernel/*/*.o kernel/*/*.d kernel/*/*/*.o kernel/*/*/*.d \
		kernel/arch/riscv/*.o kernel/arch/riscv/*.d \
		lib/*.o lib/*.d \
		*.o *.d test/tinyos_tests $(USER_OBJS) $(USER_OBJS:.o=.d) \
		$(USER_BUILD_DIR)/demo.elf $(USER_BUILD_DIR)/demo.bin $(USER_BUILD_DIR)/worker.elf \
		$(USER_BUILD_DIR)/matvec.elf $(USER_BUILD_DIR)/matvec.raw $(USER_STRING_LIB)
	if [ -f "$(TEST_BUILD_DIR)/CMakeCache.txt" ]; then \
		$(CMAKE) --build "$(TEST_BUILD_DIR)" --target clean; \
	fi

-include $(DEPS)

# Keep .gitignore patterns compatible with rsync --exclude-from (no ! rules).
SYNC_EXCLUDES = --exclude='.git' --exclude-from="$(CURDIR)/.gitignore"

sync:
	@mkdir -p "$(SYNC_DEST)"
	rsync -av $(SYNC_EXCLUDES) "$(CURDIR)/" "$(SYNC_DEST)/"
	@echo "[+] Synced source files to $(SYNC_DEST)"

sync-dry-run:
	rsync -av --dry-run --stats $(SYNC_EXCLUDES) "$(CURDIR)/" "$(SYNC_DEST)/"

# Optional local analysis: does not participate in kernel/test builds.
ARCHITECTURE_SCOPE ?= kernel
ARCHITECTURE_PYTHON ?= .cache/architecture/venv/bin/python
.PHONY: architecture-install architecture architecture-libclang architecture-uml architecture-joern architecture-test
architecture-install:
	python3 tools/architecture/install.py

architecture: architecture-libclang architecture-uml architecture-joern

architecture-libclang:
	$(ARCHITECTURE_PYTHON) tools/architecture/analyze.py libclang --scope $(ARCHITECTURE_SCOPE)

architecture-uml:
	$(ARCHITECTURE_PYTHON) tools/architecture/analyze.py uml --scope $(ARCHITECTURE_SCOPE)

architecture-joern:
	$(ARCHITECTURE_PYTHON) tools/architecture/analyze.py joern --scope $(ARCHITECTURE_SCOPE)

architecture-test:
	$(ARCHITECTURE_PYTHON) -B tools/architecture/test_analyze.py
	$(ARCHITECTURE_PYTHON) -B tools/architecture/test_export.py

.PHONY: architecture-export
architecture-export:
	$(ARCHITECTURE_PYTHON) -B tools/architecture/export.py --scope $(ARCHITECTURE_SCOPE)
