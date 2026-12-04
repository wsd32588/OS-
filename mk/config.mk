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
