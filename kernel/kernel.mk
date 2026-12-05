# Kernel source manifest and final link.
#
# Include order:
#   arch -> boot -> console/debug -> mm -> fs/storage
#   -> task/process -> runtime/user -> drivers -> shared lib
KERNEL_SRCS :=

include kernel/arch/arch.mk
include kernel/boot/boot.mk
include kernel/console/console.mk
include kernel/debug/debug.mk
include kernel/mm/mm.mk
include kernel/fs/fs.mk
include kernel/storage/storage.mk
include kernel/task/task.mk
include kernel/process/process.mk
include kernel/runtime/runtime.mk
include kernel/loader/loader.mk
include kernel/drivers/drivers.mk
include lib/lib.mk

# Preserve manifest order while mapping source -> build object.
KERNEL_OBJS := \
    $(addprefix $(BUILD_DIR)/,$(addsuffix .o,$(basename $(KERNEL_SRCS)))) \
    $(KERNEL_EXTRA_OBJS)

$(KERNEL_ELF): $(KERNEL_OBJS) $(KLIB) $(KERNEL_LINKER_SCRIPT)
	$(LD) $(KERNEL_LDFLAGS) -T $(KERNEL_LINKER_SCRIPT) $(KERNEL_OBJS) $(KLIB) -o $@
