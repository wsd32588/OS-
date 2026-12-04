KERNEL_SRCS += \
    kernel/user/user_entry.S \
    kernel/user/user_image.cpp \
    kernel/user/user_elf.c

# user_entry.S uses .incbin for generated user images.
$(BUILD_DIR)/kernel/user/user_entry.o: \
    $(USER_BUILD_DIR)/demo.bin \
    $(USER_BUILD_DIR)/demo.elf \
    $(USER_BUILD_DIR)/worker.elf
$(BUILD_DIR)/kernel/user/user_entry.o: ASFLAGS += -Wa,-I$(USER_BUILD_DIR)
