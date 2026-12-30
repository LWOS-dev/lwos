# Preloaded by BOOT.INI; called by monitor, using monitor's stack.
RM_DIR := app/resman
RM_ELF := $(BIN_DIR)/resman.elf
RM_BIN := $(BIN_DIR)/resman.bin
RM_OBJS := $(BUILD_DIR)/$(RM_DIR)/head.o \
           $(BUILD_DIR)/$(RM_DIR)/tty.o \
           $(BUILD_DIR)/$(RM_DIR)/device.o \
           $(BUILD_DIR)/$(RM_DIR)/resman.o \
           $(BUILD_DIR)/$(RM_DIR)/autoload.o \
           $(BUILD_DIR)/$(RM_DIR)/task.o \
           $(BUILD_DIR)/$(RM_DIR)/alloc.o \
           $(BUILD_DIR)/$(RM_DIR)/task_start.o \
		   $(BUILD_DIR)/$(RM_DIR)/image.o \
           $(BUILD_DIR)/$(RM_DIR)/imgcall.o \
           $(BUILD_DIR)/$(RM_DIR)/tui.o \
           $(BUILD_DIR)/$(RM_DIR)/isr.o \
           $(BUILD_DIR)/$(RM_DIR)/interrupt.o \
           $(BUILD_DIR)/$(RM_DIR)/keyboard.o \
           $(BUILD_DIR)/$(RM_DIR)/net.o \
		   $(BUILD_DIR)/$(RM_DIR)/pit.o \
           $(BUILD_DIR)/$(RM_DIR)/double_fault.o
# resman 显式选择自己的库，使用 lib/build.mk 的 KERN 编译规则。
# 初始化内存页分配器和 GDT；鼠标由 resman 接管，图形、UI 由应用按需链接。
RM_LIB_SRCS := mouse.c mem.c \
               fs.c \
               bitmap.c \
               task.c \
			   convert.c \
			   string.c
RM_LIB_OBJS := $(RM_LIB_SRCS:%.c=$(BUILD_DIR)/lib/kern/%.o)

$(BUILD_DIR)/$(RM_DIR)/%.o: $(RM_DIR)/src/%.c
	@mkdir -p $(@D)
	$(TOOL_C) $(CFLAGS_KERN) $(LIB_INC) -I$(RM_DIR)/include -c $< -o $@

$(BUILD_DIR)/$(RM_DIR)/%.o: $(RM_DIR)/src/%.s
	@mkdir -p $(@D)
	$(TOOL_ASM) $(ASFLAGS) $< -o $@

$(RM_ELF): $(RM_OBJS) $(RM_LIB_OBJS) $(RM_DIR)/resman.ld
	@mkdir -p $(@D)
	$(TOOL_LD) $(LDFLAGS) -T $(RM_DIR)/resman.ld -o $@ \
		$(RM_OBJS) $(RM_LIB_OBJS)

FSROOT_FILES += $(FSROOT)/RESMAN.BIN
$(FSROOT)/RESMAN.BIN: $(RM_BIN)

$(BUILD_DIR)/tests/window_event_test: tests/window_event_test.c $(RM_DIR)/src/image.c \
    $(wildcard $(RM_DIR)/include/*.h) $(wildcard lib/include/*.h)
	@mkdir -p $(@D)
	$(TOOL_C) -std=gnu11 -Wall -Wextra -fno-builtin -Wno-pointer-to-int-cast \
	    -ffunction-sections -fdata-sections $(LIB_INC) \
	    tests/window_event_test.c $(RM_DIR)/src/image.c -Wl,--gc-sections -o $@

test-window-event: $(BUILD_DIR)/tests/window_event_test
	$<
.PHONY: test-window-event

test-ghost-restart: $(IMG)
	python3 -B tests/ghost_restart_test.py
.PHONY: test-ghost-restart

.PHONY: test-device
test-device: $(BUILD_DIR)/tests/device_test
	$<
$(BUILD_DIR)/tests/device_test: tests/device_test.c app/resman/src/device.c \
    $(wildcard lib/include/*.h) $(wildcard app/resman/include/*.h)
	@mkdir -p $(@D)
	$(TOOL_C) -std=gnu11 -Wall -Wextra -Werror -Wno-pointer-to-int-cast -fno-builtin $(LIB_INC) $(filter %.c,$^) -o $@

.PHONY: test-tty test-tty-screen
test-tty: $(BUILD_DIR)/tests/tty_test
	$<
$(BUILD_DIR)/tests/tty_test: tests/tty_test.c app/resman/src/tty.c \
    $(wildcard lib/include/*.h) $(wildcard app/resman/include/*.h)
	@mkdir -p $(@D)
	$(TOOL_C) -std=gnu11 -Wall -Wextra -Werror -fno-builtin $(LIB_INC) $(filter %.c,$^) -o $@
test-tty-screen: tty-image
	python3 -B tests/tty_screen_test.py

# Isolated boot profile for the fullscreen console. Keep the default host intact.
TTY_BOOT_OBJS := $(subst /autoload.o,/autoload-tty.o,$(RM_OBJS))
$(BUILD_DIR)/$(RM_DIR)/autoload-tty.o: $(RM_DIR)/src/autoload.c $(RM_DIR)/build.mk
	@mkdir -p $(@D)
	$(TOOL_C) $(CFLAGS_KERN) $(LIB_INC) -I$(RM_DIR)/include -DRM_BOOT_HOST='"TTY.EXE"' -c $< -o $@

$(BIN_DIR)/resman-tty.elf: $(TTY_BOOT_OBJS) $(RM_LIB_OBJS) $(RM_DIR)/resman.ld
	$(TOOL_LD) $(LDFLAGS) -T $(RM_DIR)/resman.ld -o $@ $(TTY_BOOT_OBJS) $(RM_LIB_OBJS)

# Single-volume TTY system shared by the release and P04 experiment.
$(BUILD_DIR)/tty/system.img: $(IMG) $(BIN_DIR)/resman-tty.bin $(RM_DIR)/build.mk
	@mkdir -p $(@D)
	cp $(IMG) $@.tmp
	mdel -i $@.tmp@@$$(( $(PART_LBA) * 512 )) ::/GHOST.EXE
	$(MCOPY) -o -i $@.tmp@@$$(( $(PART_LBA) * 512 )) $(BIN_DIR)/resman-tty.bin ::/RESMAN.BIN
	mv $@.tmp $@

$(BUILD_DIR)/tty/tty.img: $(BUILD_DIR)/tty/system.img tests/part_lab.py tests/part_layout.py
	python3 -B tests/part_layout.py --from-system $< $@

# The physical disk release boots directly into TTY0 without flash maintenance.
RELEASE_DIR := $(BUILD_DIR)/release
RELEASE_IMG := $(RELEASE_DIR)/lwcnc-tty.img
.PHONY: release test-release
release: $(RELEASE_IMG) lwcon
	cp $(FSROOT)/BIN/PART.EXE $(RELEASE_DIR)/PART.EXE
	cd $(RELEASE_DIR) && sha256sum $(notdir $(RELEASE_IMG)) PART.EXE > SHA256SUMS

$(RELEASE_IMG): $(BUILD_DIR)/tty/system.img loader/boot.ini $(RM_DIR)/build.mk
	@mkdir -p $(@D)
	cp $< $@.tmp
	sed '/^FLASH maintenance$$/d; /^\[F\]$$/d' loader/boot.ini > $(RELEASE_DIR)/BOOT.INI
	$(MCOPY) -o -i $@.tmp@@$$(( $(PART_LBA) * 512 )) $(RELEASE_DIR)/BOOT.INI ::/BOOT.INI
	mdel -i $@.tmp@@$$(( $(PART_LBA) * 512 )) ::/FLASH.EXE
	mdir -i $@.tmp@@$$(( $(PART_LBA) * 512 )) ::/BIN/NETRECV.EXE ::/BIN/DEV.EXE ::/BIN/LSPCI.EXE
	mv $@.tmp $@

test-release: release test-lwcon test-net-init
	python3 -B tests/tty_screen_test.py --release

$(BUILD_DIR)/tty/bochsrc: bochsrc $(RM_DIR)/build.mk
	@mkdir -p $(@D)
	sed -e 's|^ata0-master:.*|ata0-master: type=disk, path="$(BUILD_DIR)/tty/tty.img", mode=flat, cylinders=1024, heads=16, spt=32, sect_size=512|' \
	    -e 's|^log:.*|log: $(BUILD_DIR)/tty/bochs.log|' $< > $@

.PHONY: tty-image run-tty
tty-image: $(BUILD_DIR)/tty/tty.img $(BUILD_DIR)/tty/bochsrc
run-tty: tty-image
	bochs -q -f $(BUILD_DIR)/tty/bochsrc
