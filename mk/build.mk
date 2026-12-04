BUILD_DIR ?= build

KERNEL_CONFIG_HEADER := $(BUILD_DIR)/generated/kernel_config.h
KERNEL_LINKER_SCRIPT := kernel/arch/riscv/linker.ld

KERNEL_ELF := $(BUILD_DIR)/kernel.elf
USER_BUILD_DIR := $(BUILD_DIR)/user

$(KERNEL_CONFIG_HEADER): FORCE
	@mkdir -p $(dir $@)
	@printf '%s\n' \
		'#define TINYOS_KERNEL_TRACE $(KERNEL_TRACE)' \
		'#define TINYOS_CONSOLE_USER_IO $(CONSOLE_USER_IO)' \
		'#define TINYOS_BLOCK_PROBE $(BLOCK_PROBE)' \
		'#define TINYOS_DISK_FS $(DISK_FS)' > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv -f $@.tmp $@; fi

.PHONY: FORCE
FORCE:
