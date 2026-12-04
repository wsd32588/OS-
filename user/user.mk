USER_COMMON_OBJS = \
    $(USER_BUILD_DIR)/runtime/start.o \
    $(USER_BUILD_DIR)/runtime/syscall.o
USER_LINKER_SCRIPT := user/runtime/user.ld
USER_STRING_LIB = $(USER_BUILD_DIR)/lib_string.a
USER_SHELL_OBJS = \
    $(USER_BUILD_DIR)/shell/command.o \
    $(USER_BUILD_DIR)/shell/input.o \
    $(USER_BUILD_DIR)/shell/parser.o \
    $(USER_BUILD_DIR)/shell/execute.o

# Keep shell command handling within the one-page executable segment.
ifneq ($(strip $(USER_SHELL_OBJS)),)
$(USER_SHELL_OBJS): private USER_CFLAGS += -Os
$(USER_SHELL_OBJS): user/user.mk
endif

# Fixtures that replace main.c can omit the shell implementation.
USER_DEMO_OBJS = $(USER_COMMON_OBJS) \
    $(USER_BUILD_DIR)/shell/main.o $(USER_SHELL_OBJS) $(USER_DEMO_EXTRA_OBJS)
USER_WORKER_OBJS = $(USER_COMMON_OBJS) \
    $(USER_BUILD_DIR)/worker/main.o \
    $(USER_BUILD_DIR)/worker/matmul_demo.o
USER_MATVEC_OBJS = $(USER_COMMON_OBJS) \
    $(USER_BUILD_DIR)/matvec/main.o \
    $(USER_BUILD_DIR)/matvec/matvec.o
USER_OBJS = $(sort $(USER_DEMO_OBJS) $(USER_WORKER_OBJS) $(USER_MATVEC_OBJS) $(USER_BUILD_DIR)/lib_string.o)

user: $(USER_BUILD_DIR)/demo.bin $(USER_BUILD_DIR)/worker.elf $(USER_BUILD_DIR)/matvec.elf

matvec-disk: $(USER_BUILD_DIR)/matvec.raw

$(USER_BUILD_DIR)/demo.elf: $(USER_DEMO_OBJS)
$(USER_BUILD_DIR)/worker.elf: $(USER_WORKER_OBJS)
$(USER_BUILD_DIR)/matvec.elf: $(USER_MATVEC_OBJS)

USER_ELFS := $(addprefix $(USER_BUILD_DIR)/,demo.elf worker.elf matvec.elf)
$(USER_ELFS): $(USER_STRING_LIB) $(USER_LINKER_SCRIPT) user/user.mk
	$(LD) --no-relax -T $(USER_LINKER_SCRIPT) $(filter %.o,$^) $(USER_STRING_LIB) -o $@

$(USER_BUILD_DIR)/matvec.raw: $(USER_BUILD_DIR)/matvec.elf tools/make_program_disk.py
	python3 tools/make_program_disk.py "$<" "$@.tmp"
	mv "$@.tmp" "$@"

$(USER_STRING_LIB): $(USER_BUILD_DIR)/lib_string.o
	$(AR) rcs $@ $<

$(USER_BUILD_DIR)/demo.bin: $(USER_BUILD_DIR)/demo.elf
	$(OBJCOPY) -O binary $< $@
