KLIB_SRCS := lib/string.c \
    lib/kmemory.cpp \
    lib/kstring.cpp \
    kernel/mm/heap/heap.cpp

KLIB_OBJS := $(addprefix $(BUILD_DIR)/,$(addsuffix .o,$(basename $(KLIB_SRCS))))
KLIB := $(BUILD_DIR)/libklib.a

$(KLIB): $(KLIB_OBJS) lib/lib.mk
	$(RM) $@.tmp
	$(AR) rcs $@.tmp $(KLIB_OBJS)
	mv $@.tmp $@

.PHONY: klib
klib: $(KLIB)
