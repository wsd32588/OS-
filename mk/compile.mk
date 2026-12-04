$(USER_BUILD_DIR)/lib_string.o: lib/string.c
	@mkdir -p $(@D)
	$(CC) $(USER_CFLAGS) $(EXTRA_CPPFLAGS) $(DEPFLAGS) -c $< -o $@

$(USER_BUILD_DIR)/%.o: user/%.c
	@mkdir -p $(@D)
	$(CC) $(USER_CFLAGS) $(EXTRA_CPPFLAGS) $(DEPFLAGS) -c $< -o $@

$(USER_BUILD_DIR)/%.o: user/%.S
	@mkdir -p $(@D)
	$(CC) $(USER_CFLAGS) $(EXTRA_CPPFLAGS) $(DEPFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(EXTRA_CPPFLAGS) $(DEPFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: %.cpp
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) $(EXTRA_CPPFLAGS) $(DEPFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: %.S
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(ASFLAGS) $(EXTRA_CPPFLAGS) $(DEPFLAGS) -c $< -o $@

$(KERNEL_OBJS) $(USER_OBJS): mk/toolchain.mk mk/compile.mk $(KERNEL_CONFIG_HEADER)

-include $(KERNEL_OBJS:.o=.d) $(USER_OBJS:.o=.d)
