.DEFAULT_GOAL := all

include mk/config.mk
include mk/build.mk
include mk/toolchain.mk
include user/user.mk
include kernel/kernel.mk
include mk/compile.mk
include mk/tools.mk

HOST_CC ?= cc
HOST_CXX ?= c++
CMAKE ?= cmake
CTEST ?= ctest
TEST_BUILD_DIR ?= $(BUILD_DIR)/host
SYNC_DEST ?= /mnt/d/PROJECTS/C/tinyos

.PHONY: all user matvec-disk clean compdb debug qemu test test-qemu test-stress test-process sync sync-dry-run
all: $(KERNEL_ELF)

qemu: $(KERNEL_ELF)
	@image="$(QEMU_DISK_IMAGE)"; \
	if [ -n "$$image" ]; then \
		$(QEMU) \
			-machine virt \
			-m 128M \
			-nographic \
			-bios default \
			-kernel $(KERNEL_ELF) \
			-global virtio-mmio.force-legacy=false \
			-drive "if=none,format=raw,readonly=$(QEMU_DISK_READONLY),id=tinyosdisk,file=$$image" \
			-device virtio-blk-device,drive=tinyosdisk,bus=virtio-mmio-bus.0; \
	else \
		$(QEMU) \
			-machine virt \
			-m 128M \
			-nographic \
			-bios default \
			-kernel $(KERNEL_ELF); \
	fi

debug: $(KERNEL_ELF)
	$(QEMU) \
		-machine virt \
		-m 128M \
		-nographic \
		-bios default \
		-kernel $(KERNEL_ELF) \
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
	bear -- $(MAKE) -B all user
	python3 test/merge_compile_commands.py compile_commands.json "$(TEST_BUILD_DIR)/compile_commands.json"

clean:
	$(RM) $(KERNEL_ELF) $(KERNEL_CONFIG_HEADER) $(KERNEL_OBJS) $(KERNEL_OBJS:.o=.d) \
	    $(KLIB) $(KLIB).tmp $(KLIB_OBJS) $(KLIB_OBJS:.o=.d) $(GLIB) $(GLIB).tmp \
	    $(BUILD_DIR)/kernel/drivers/virtio_block.o $(BUILD_DIR)/kernel/drivers/virtio_block.d \
	    $(USER_OBJS) $(USER_OBJS:.o=.d) $(USER_BUILD_DIR)/demo.bin \
	    $(USER_BUILD_DIR)/lib_string.a $(USER_BUILD_DIR)/lib_string.o $(USER_BUILD_DIR)/lib_string.d \
	    $(USER_ELFS) $(USER_BUILD_DIR)/matvec.raw
	if [ -f "$(TEST_BUILD_DIR)/CMakeCache.txt" ]; then \
		$(CMAKE) --build "$(TEST_BUILD_DIR)" --target clean; \
	fi
