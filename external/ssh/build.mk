SD := external/ssh
SB := build/ssh
WS := $(SB)/wolfssh-1.7.0-stable
WC := $(SB)/wolfssl-5.9.6-stable
SCFLAGS = $(EXTERNAL_CFLAGS) -I$(SD)/inc -I$(WS) -I$(WC) -isystem $(shell gcc -print-file-name=include) -U__unix__ -U__unix -DWOLFSSL_USER_SETTINGS -ffunction-sections -fdata-sections
SOBJ := $(addprefix $(SB)/ws/,ssh.o internal.o port.o io.o log.o ossh.o) $(addprefix $(SB)/wc/,sha256.o sha512.o hash.o hmac.o aes.o random.o ed25519.o curve25519.o fe_operations.o ge_operations.o asn.o coding.o wc_port.o wc_encrypt.o sp_int.o memory.o error.o)
$(filter $(SB)/ws/%,$(SOBJ)): $(SB)/ws/%.o: $(SB)/.sources $(SD)/inc/user_settings.h
	@mkdir -p $(@D)
	$(TOOL_C) $(SCFLAGS) -c $(WS)/src/$*.c -o $@
$(filter $(SB)/wc/%,$(SOBJ)): $(SB)/wc/%.o: $(SB)/.sources $(SD)/inc/user_settings.h
	@mkdir -p $(@D)
	$(TOOL_C) $(SCFLAGS) -c $(WC)/wolfcrypt/src/$*.c -o $@
ssh-lib: $(SOBJ)
$(SB)/server.o: $(SD)/server.c $(SB)/.sources $(SD)/inc/user_settings.h
	$(TOOL_C) $(SCFLAGS) -c $< -o $@
SSH_OBJS := $(filter-out %/network.o %/config.o,$(NET_OBJS)) $(SB)/network.o $(SB)/config.o $(SB)/transport.o $(SB)/server.o $(SOBJ) $(COREUTIL_LIB_OBJS) build/lib/app/app.o
$(SB)/transport.o: $(SD)/transport.c
	$(TOOL_C) $(NET_CFLAGS) -I$(SD) -c $< -o $@
$(SB)/%.o: $(NET_DIR)/%.c
	$(TOOL_C) $(NET_CFLAGS) -DLW_SSH -I$(SD) -c $< -o $@
bin/ssh.elf: $(SSH_OBJS) tools/mkexe/lwp.ld
	$(TOOL_LD) $(LDFLAGS) --gc-sections --emit-relocs -T tools/mkexe/lwp.ld $(filter %.o,$^) $(LIBGCC) -o $@
bin/ssh.exe: bin/ssh.elf $(EXTERNAL_MKEXE)
	$(EXTERNAL_MKEXE) $< $@
SSH_RM := $(subst /image.o,/image-ssh.o,$(NET_RM_OBJS))
$(BUILD_DIR)/$(RM_DIR)/image-ssh.o: $(RM_DIR)/src/image.c
	$(TOOL_C) $(CFLAGS_KERN) $(LIB_INC) -I$(RM_DIR)/include -DRM_SSH -c $< -o $@
bin/resman-ssh.elf: $(SSH_RM) $(RM_LIB_OBJS) $(RM_DIR)/resman.ld
	$(TOOL_LD) $(LDFLAGS) -T $(RM_DIR)/resman.ld -o $@ $(SSH_RM) $(RM_LIB_OBJS)
$(SB)/rccp.o: external/ccp.c
	$(TOOL_C) $(EXTERNAL_CFLAGS) $(LIB_INC) -DREMOTE_CCP -c $< -o $@
$(SB)/rccp.elf: $(SB)/rccp.o $(CRT_OBJS) $(STDIO_LIB_OBJS) $(addprefix build/lib/app/,string.o fs.o mem.o bitmap.o convert.o) tools/mkexe/lwp.ld
	$(TOOL_LD) $(LDFLAGS) --emit-relocs -T tools/mkexe/lwp.ld $(filter %.o,$^) $(LIBGCC) -o $@
bin/rccp.exe: $(SB)/rccp.elf $(EXTERNAL_MKEXE)
	$(EXTERNAL_MKEXE) --text $< $@
.PHONY: ssh-image
ssh-image: $(NET_IMAGE) bin/resman-ssh.bin bin/rccp.exe bin/ssh.exe
	bash $(SD)/image.sh $(PART_LBA)


$(SB)/.sources: $(SD)/fetch.sh
	@mkdir -p $(@D)
	bash $<
$(SB)/network.o $(SB)/config.o $(SB)/transport.o $(SB)/rccp.o: | $(SB)
$(SB):
	@mkdir -p $@
.PHONY: ssh-lib run-ssh test-ssh
run-ssh: ssh-image
	python3 -B tests/ssh_test.py --run
test-ssh: ssh-image
	python3 -B tests/ssh_test.py
