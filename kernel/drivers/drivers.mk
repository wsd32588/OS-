KERNEL_SRCS += kernel/drivers/uart.c

# VirtIO is only linked when the block probe or disk filesystem is enabled.
ifneq ($(filter 1,$(BLOCK_PROBE) $(DISK_FS)),)
KERNEL_SRCS += kernel/drivers/virtio_block.cpp
endif
