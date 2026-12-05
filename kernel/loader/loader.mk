KERNEL_SRCS += \
    kernel/loader/user_loader.cpp \
    kernel/loader/user_entry.S \
    kernel/loader/user_image.cpp \
    kernel/loader/user_elf.c

# user_entry.S uses .incbin for generated user images.
$(BUILD_DIR)/kernel/loader/user_entry.o: \
    $(USER_BUILD_DIR)/demo.bin \
    $(USER_BUILD_DIR)/demo.elf \
    $(USER_BUILD_DIR)/worker.elf
$(BUILD_DIR)/kernel/loader/user_entry.o: ASFLAGS += -Wa,-I$(USER_BUILD_DIR)
