NET_DIR := external/network
NET_BUILD := $(BUILD_DIR)/$(NET_DIR)
NET_STACK := $(NET_DIR)/lwip/src
NET_CFLAGS = $(EXTERNAL_CFLAGS) -I$(NET_DIR) -I$(NET_STACK)/include $(LIB_INC) -ffunction-sections -fdata-sections
NET_SRC := $(wildcard $(NET_STACK)/core/*.c $(NET_STACK)/core/ipv4/*.c $(NET_STACK)/netif/*.c $(NET_DIR)/*.c)
NET_OBJS := $(patsubst $(NET_DIR)/%.c,$(NET_BUILD)/%.o,$(NET_SRC))
$(NET_BUILD)/%.o: $(NET_DIR)/%.c $(NET_DIR)/build.mk
	@mkdir -p $(@D)
	$(TOOL_C) $(NET_CFLAGS) -c $< -o $@
$(BIN_DIR)/network.elf: $(NET_OBJS) $(COREUTIL_LIB_OBJS) tools/mkexe/lwp.ld
	$(TOOL_LD) $(LDFLAGS) --gc-sections --emit-relocs -T tools/mkexe/lwp.ld $(filter %.o,$^) $(LIBGCC) -o $@
$(BIN_DIR)/network.exe: $(BIN_DIR)/network.elf $(EXTERNAL_MKEXE)
	$(EXTERNAL_MKEXE) $< $@

# Separate network profile: sessions + real P01 network service. NETRECV
# retains exclusive use of the adapter in the other profiles.
NET_RM_OBJS := $(subst /net.o,/net-ip.o,$(subst /service.o,/service-network.o,$(SESSION_OBJS)))
$(BUILD_DIR)/$(RM_DIR)/net-ip.o: $(RM_DIR)/src/net.c $(NET_DIR)/build.mk
	@mkdir -p $(@D)
	$(TOOL_C) $(CFLAGS_KERN) $(LIB_INC) -I$(RM_DIR)/include -DRM_NETWORK -c $< -o $@
$(BUILD_DIR)/$(RM_DIR)/service-network.o: $(RM_DIR)/src/service.c $(NET_DIR)/build.mk
	@mkdir -p $(@D)
	$(TOOL_C) $(CFLAGS_KERN) $(LIB_INC) -I$(RM_DIR)/include -DRM_NETWORK -c $< -o $@
$(BIN_DIR)/resman-network.elf: $(NET_RM_OBJS) $(RM_LIB_OBJS) $(RM_DIR)/resman.ld
	$(TOOL_LD) $(LDFLAGS) -T $(RM_DIR)/resman.ld -o $@ $(NET_RM_OBJS) $(RM_LIB_OBJS)
NET_IMAGE := $(BUILD_DIR)/connection/system.img
$(NET_IMAGE): $(BUILD_DIR)/sessions/system.img $(BIN_DIR)/resman-network.bin $(BIN_DIR)/network.exe $(NET_DIR)/NET.CFG $(NET_DIR)/lwip/COPYING $(NET_DIR)/build.mk
	@mkdir -p $(@D)
	cp $< $@.tmp
	$(MCOPY) -o -i $@.tmp@@$$(( $(PART_LBA) * 512 )) $(BIN_DIR)/resman-network.bin ::/RESMAN.BIN
	$(MCOPY) -o -i $@.tmp@@$$(( $(PART_LBA) * 512 )) $(BIN_DIR)/network.exe ::/NETWORK.EXE
	$(MCOPY) -i $@.tmp@@$$(( $(PART_LBA) * 512 )) $(NET_DIR)/NET.CFG ::/NET.CFG
	mmd -i $@.tmp@@$$(( $(PART_LBA) * 512 )) ::/SHARE
	$(MCOPY) -i $@.tmp@@$$(( $(PART_LBA) * 512 )) $(NET_DIR)/lwip/COPYING ::/SHARE/COPYING.TXT
	mv $@.tmp $@
.PHONY: connection-image run-connection test-connection
connection-image: $(NET_IMAGE)
run-connection: connection-image
	qemu-system-i386 -m 32 -drive file=$(NET_IMAGE),format=raw,if=ide -snapshot \
	    -netdev user,id=n0,hostfwd=udp:127.0.0.1:18080-10.0.2.15:8080,hostfwd=tcp:127.0.0.1:18080-10.0.2.15:8080,hostfwd=tcp:127.0.0.1:2121-10.0.2.15:2121,hostfwd=tcp:127.0.0.1:50000-10.0.2.15:50000,hostfwd=tcp:127.0.0.1:50001-10.0.2.15:50001,hostfwd=tcp:127.0.0.1:50002-10.0.2.15:50002,hostfwd=tcp:127.0.0.1:50003-10.0.2.15:50003 \
	    -device e1000,netdev=n0,mac=52:54:00:12:34:56
test-connection: connection-image
	python3 -B tests/connection_test.py
