GLIB_C_OBJS := $(addprefix $(USER_BUILD_DIR)/glib/,string.o io.o format_decimal.o)
GLIB_OBJS := $(GLIB_C_OBJS) $(USER_BUILD_DIR)/runtime/syscall.o
GLIB := $(USER_BUILD_DIR)/libglib.a

# Each user program has one page for code and read-only constants.
$(GLIB_C_OBJS): private USER_CFLAGS += -Os
$(GLIB_C_OBJS): user/glib/glib.mk

$(USER_BUILD_DIR)/glib/string.o: lib/string.c
	@mkdir -p $(@D)
	$(CC) $(USER_CFLAGS) $(EXTRA_CPPFLAGS) $(DEPFLAGS) -c $< -o $@

$(GLIB): $(GLIB_OBJS) user/glib/glib.mk
	$(RM) $@.tmp
	$(AR) rcs $@.tmp $(GLIB_OBJS)
	mv $@.tmp $@

.PHONY: glib
glib: $(GLIB)
