# 外部程序: 每个 .c 对应一个可重定位 LWP EXE, 只通过公开 ABI 调用系统。
EXTERNAL_NAMES = hello blank textdemo memtest memloop a b exit ghost tty reddot \
				 shader \
				 xtal \
				 calc \
				 ccp \
				 smce
EXTERNAL_EXES = $(addprefix $(BIN_DIR)/external/,$(addsuffix .exe,$(EXTERNAL_NAMES)))
EXTERNAL_CFLAGS = $(CFLAGS_APP) -nostdinc -fno-pic \
    -fno-asynchronous-unwind-tables -fno-unwind-tables -Werror \
	-Wno-unused-parameter
EXTERNAL_MKEXE = $(BUILD_DIR)/tools/mkexe

$(EXTERNAL_MKEXE): tools/mkexe/mkexe.c tools/mkexe/mkexe.h tools/mkexe/hdr.h \
    lib/include/lwp.h lib/include/stdint.h tools/mkexe/Makefile
	$(MAKE) -C tools/mkexe TARGET=$(abspath $@)

# 让旧示例与外部程序并行构建时共享同一次宿主工具构建。
$(MKEXE_TEST_EXE): $(EXTERNAL_MKEXE)

$(BUILD_DIR)/external/%.o: external/%.c external/build.mk
	@mkdir -p $(@D)
	$(TOOL_C) $(EXTERNAL_CFLAGS) $(LIB_INC) -c $< -o $@

# x87 keeps intermediates in extended precision otherwise; xtal requests float.
$(BUILD_DIR)/external/a.o $(BUILD_DIR)/external/b.o: external/fpu_check.h
$(BUILD_DIR)/external/xtal.o: EXTERNAL_CFLAGS += -fexcess-precision=standard
$(BUILD_DIR)/external/xtal.o: external/xtal_lut.h

external/xtal_lut.h: tools/gen_xtal_lut.py
	python3 $<

# Native numerical and finite-image checks; no OS image/emulator required.
$(BUILD_DIR)/tests/xtal_test: tests/xtal_test.c external/xtal.c external/xtal_lut.h
	@mkdir -p $(@D)
	$(TOOL_C) -std=gnu11 -O2 -Wall -Wextra -Werror $< -lm -o $@

test-xtal: $(BUILD_DIR)/tests/xtal_test
	$<
.PHONY: test-xtal

# GUI host 单独链接图形/UI 工具库；其他外部程序仍使用单对象链接规则。
GHOST_LIB_OBJS := $(addprefix $(BUILD_DIR)/lib/app/, \
    gfx.o gui.o ui.o mem.o bitmap.o convert.o string.o fs.o app.o)

$(BIN_DIR)/external/ghost.elf: $(BUILD_DIR)/external/ghost.o $(GHOST_LIB_OBJS) tools/mkexe/lwp.ld external/build.mk
	@mkdir -p $(@D)
	$(TOOL_LD) $(LDFLAGS) --emit-relocs -T tools/mkexe/lwp.ld \
	    $(filter %.o,$^) $(LIBGCC) -o $@

$(BIN_DIR)/external/%.elf: $(BUILD_DIR)/external/%.o tools/mkexe/lwp.ld
	@mkdir -p $(@D)
	$(TOOL_LD) $(LDFLAGS) --emit-relocs -T tools/mkexe/lwp.ld $< $(LIBGCC) -o $@

$(BIN_DIR)/external/%.exe: $(BIN_DIR)/external/%.elf $(EXTERNAL_MKEXE)
	$(EXTERNAL_MKEXE) $< $@

FSROOT_FILES += $(FSROOT)/GFX/REDDOT.EXE
FSROOT_FILES += $(FSROOT)/GFX/SHADER.EXE
FSROOT_FILES += $(FSROOT)/GFX/XTAL.EXE
FSROOT_FILES += $(FSROOT)/APP/CALC.EXE
FSROOT_FILES += $(FSROOT)/A.EXE
FSROOT_FILES += $(FSROOT)/B.EXE
FSROOT_FILES += $(FSROOT)/GHOST.EXE

$(FSROOT)/GFX/XTAL.EXE: $(BIN_DIR)/external/xtal.exe
$(FSROOT)/GFX/SHADER.EXE: $(BIN_DIR)/external/shader.exe
$(FSROOT)/GFX/REDDOT.EXE: $(BIN_DIR)/external/reddot.exe
$(FSROOT)/APP/CALC.EXE: $(BIN_DIR)/external/calc.exe
$(FSROOT)/A.EXE: $(BIN_DIR)/external/a.exe
$(FSROOT)/B.EXE: $(BIN_DIR)/external/b.exe
$(FSROOT)/GHOST.EXE: $(BIN_DIR)/external/ghost.exe

external: $(EXTERNAL_EXES)
.PHONY: external
.SECONDARY: $(addprefix $(BUILD_DIR)/external/,$(addsuffix .o,$(EXTERNAL_NAMES))) \
    $(addprefix $(BIN_DIR)/external/,$(addsuffix .elf,$(EXTERNAL_NAMES)))

FSROOT_FILES += $(FSROOT)/EXIT.EXE
$(FSROOT)/EXIT.EXE: $(BIN_DIR)/external/exit.exe

$(BUILD_DIR)/external/memtest.o $(BUILD_DIR)/external/memloop.o: external/memcheck.h
FSROOT_FILES += $(FSROOT)/MEMTEST.EXE $(FSROOT)/MEMLOOP.EXE
$(FSROOT)/MEMTEST.EXE: $(BIN_DIR)/external/memtest.exe
$(FSROOT)/MEMLOOP.EXE: $(BIN_DIR)/external/memloop.exe

# Programs defining main() get a private CRT/stdout and the TEXT image flag.
TEXT_PROGRAMS := blank textdemo hello ccp smce
TEXT_ELFS := $(addprefix $(BIN_DIR)/external/,$(addsuffix .elf,$(TEXT_PROGRAMS)))
$(BIN_DIR)/external/ccp.elf: $(addprefix $(BUILD_DIR)/lib/app/,string.o fs.o mem.o bitmap.o convert.o)
TEXT_EXES := $(TEXT_ELFS:.elf=.exe)
$(TEXT_ELFS): $(BIN_DIR)/external/%.elf: $(BUILD_DIR)/external/%.o $(CRT_OBJS) $(STDIO_LIB_OBJS) tools/mkexe/lwp.ld external/build.mk
	@mkdir -p $(@D)
	$(TOOL_LD) $(LDFLAGS) --emit-relocs -T tools/mkexe/lwp.ld $(filter %.o,$^) $(LIBGCC) -o $@
$(TEXT_EXES): $(BIN_DIR)/external/%.exe: $(BIN_DIR)/external/%.elf $(EXTERNAL_MKEXE)
	$(EXTERNAL_MKEXE) --text $< $@


$(BIN_DIR)/external/smce.elf: $(addprefix $(BUILD_DIR)/lib/app/,string.o fs.o mem.o bitmap.o convert.o)

FSROOT_FILES += $(FSROOT)/BLANK.EXE
$(FSROOT)/BLANK.EXE: $(BIN_DIR)/external/blank.exe

FSROOT_FILES += $(FSROOT)/HELLO.EXE
$(FSROOT)/HELLO.EXE: $(BIN_DIR)/external/hello.exe

FSROOT_FILES += $(FSROOT)/TEXTDEMO.EXE
$(FSROOT)/TEXTDEMO.EXE: $(BIN_DIR)/external/textdemo.exe

FSROOT_FILES += $(FSROOT)/CCP.EXE
$(FSROOT)/CCP.EXE: $(BIN_DIR)/external/ccp.exe

FSROOT_FILES += $(FSROOT)/BIN/SMCE.EXE
$(FSROOT)/BIN/SMCE.EXE: $(BIN_DIR)/external/smce.exe

include external/coreutils/build.mk

# Host regressions for CCP's explicit-path command execution.
$(BUILD_DIR)/tests/ccp_command_test: tests/ccp_command_test.c external/ccp.c lib/src/string.c $(wildcard lib/include/*.h)
	@mkdir -p $(@D)
	$(TOOL_C) -std=gnu11 -Wall -Wextra -Werror -Wno-pointer-to-int-cast \
	    -Wno-return-type -fno-builtin -ffunction-sections -fdata-sections $(LIB_INC) \
	    tests/ccp_command_test.c lib/src/string.c -Wl,--gc-sections -o $@

test-ccp-command: $(BUILD_DIR)/tests/ccp_command_test
	$<
# Compatibility with the original combined shell/ls test target.
test-ccp-ls: test-ccp-command test-ls
.PHONY: test-ccp-command test-ccp-ls

# Real i386 foreground execution, on disposable PC/Q35 disk copies.
test-ccp-exec: $(BIN_DIR)/resman.bin $(BIN_DIR)/external/ccp.exe $(BIN_DIR)/external/hello.exe \
    $(BUILD_DIR)/lib/app/app.o $(COREUTIL_EXES)
	PYTHONDONTWRITEBYTECODE=1 python3 tests/ccp_exec_test.py
.PHONY: test-ccp-exec

$(BUILD_DIR)/tests/smce_test: tests/smce_test.c external/smce.c lib/src/string.c lib/src/convert.c lib/src/mem.c $(wildcard lib/include/*.h)
	@mkdir -p $(@D)
	$(TOOL_C) -std=gnu11 -fno-builtin -ffunction-sections -fdata-sections \
	    -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast $(LIB_INC) \
	    tests/smce_test.c lib/src/string.c lib/src/convert.c lib/src/mem.c \
	    -Wl,--gc-sections -o $@

$(BUILD_DIR)/tests/smce_file_test: tests/smce_file_test.c tests/fs_dir_test.c external/smce.c \
    lib/src/fs.c lib/src/string.c lib/src/convert.c lib/src/mem.c $(wildcard lib/include/*.h)
	@mkdir -p $(@D)
	$(TOOL_C) -std=gnu11 -fno-builtin -ffunction-sections -fdata-sections \
	    -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast $(LIB_INC) \
	    tests/smce_file_test.c lib/src/fs.c lib/src/string.c lib/src/convert.c lib/src/mem.c \
	    -Wl,--gc-sections -o $@

test-smce: $(BUILD_DIR)/tests/smce_test $(BUILD_DIR)/tests/smce_file_test
	$(BUILD_DIR)/tests/smce_test
	$(BUILD_DIR)/tests/smce_file_test
	python3 -B tests/smce_encoding_test.py
.PHONY: test-smce

# Run two copies of the IPC probe on a disposable boot image.
$(BUILD_DIR)/tests/ipc_probe.o: tests/ipc_probe.c $(wildcard lib/include/*.h)
	@mkdir -p $(@D)
	$(TOOL_C) $(EXTERNAL_CFLAGS) $(LIB_INC) -c $< -o $@

$(BUILD_DIR)/tests/ipc_probe.elf: $(BUILD_DIR)/tests/ipc_probe.o \
    $(addprefix $(BUILD_DIR)/lib/app/,app.o fs.o mem.o string.o bitmap.o convert.o) tools/mkexe/lwp.ld
	$(TOOL_LD) $(LDFLAGS) --emit-relocs -T tools/mkexe/lwp.ld $(filter %.o,$^) $(LIBGCC) -o $@

$(BUILD_DIR)/tests/ipc_probe.exe: $(BUILD_DIR)/tests/ipc_probe.elf $(EXTERNAL_MKEXE)
	$(EXTERNAL_MKEXE) $< $@

test-ipc: $(IMG) $(BUILD_DIR)/tests/ipc_probe.exe
	PYTHONPATH=tests python3 -B -c 'from ghost_autoload_test import check; check("pc","ipc"); check("q35","ipc")'
.PHONY: test-ipc

# Disposable, explicitly marked emulator partition lab. Never overwrite a working disk.
.PHONY: part-lab
part-lab: $(IMG)
	@mkdir -p $(BUILD_DIR)/p04
	python3 tests/part_lab.py $(IMG) $(BUILD_DIR)/p04/lab.img

# Keep the user's partition changes across Bochs restarts.
.PHONY: run-part
run-part: $(BUILD_DIR)/p04/bochsrc $(BUILD_DIR)/p04/lab.img
	bochs -q -f $(BUILD_DIR)/p04/bochsrc

$(BUILD_DIR)/p04/lab.img: | $(IMG)
	@mkdir -p $(@D)
	python3 tests/part_lab.py $(IMG) $@

$(BUILD_DIR)/p04/bochsrc: bochsrc external/build.mk
	@mkdir -p $(@D)
	sed -e 's|^ata0-master:.*|ata0-master: type=disk, path="$(BUILD_DIR)/p04/lab.img", mode=flat, cylinders=1024, heads=16, spt=32, sect_size=512|' \
	    -e 's|^log:.*|log: $(BUILD_DIR)/p04/bochs.log|' $< > $@

# Keep both the single-volume lab and the initialized layout across restarts.
.PHONY: part-layout run-layout
part-layout: $(BUILD_DIR)/p04/layout.img
$(BUILD_DIR)/p04/layout.img: | $(BUILD_DIR)/p04/lab.img
	python3 tests/part_layout.py $| $@

$(BUILD_DIR)/p04/layout.bochsrc: $(BUILD_DIR)/p04/bochsrc
	sed 's|/lab.img|/layout.img|;s|/bochs.log|/layout.log|' $< > $@

run-layout: part-layout $(BUILD_DIR)/p04/layout.bochsrc
	bochs -q -f $(BUILD_DIR)/p04/layout.bochsrc

# Fullscreen TTY client is an independent LWP, never requires a TEXT host.
FSROOT_FILES += $(FSROOT)/TTY.EXE
$(FSROOT)/TTY.EXE: $(BIN_DIR)/external/tty.exe
$(BUILD_DIR)/external/tty.o: resource/vgafont.h

$(BIN_DIR)/external/tty.elf: $(BUILD_DIR)/external/tty.o $(addprefix $(BUILD_DIR)/lib/app/,app.o string.o fs.o mem.o bitmap.o convert.o) tools/mkexe/lwp.ld external/build.mk
	@mkdir -p $(@D)
	$(TOOL_LD) $(LDFLAGS) --emit-relocs -T tools/mkexe/lwp.ld $(filter %.o,$^) $(LIBGCC) -o $@

$(BUILD_DIR)/tests/service_probe.o: tests/service_probe.c $(wildcard lib/include/*.h)
	@mkdir -p $(@D)
	$(TOOL_C) $(EXTERNAL_CFLAGS) $(LIB_INC) -c $< -o $@

$(BUILD_DIR)/tests/service_probe.elf: $(BUILD_DIR)/tests/service_probe.o tools/mkexe/lwp.ld
	$(TOOL_LD) $(LDFLAGS) --emit-relocs -T tools/mkexe/lwp.ld $< -o $@

$(BUILD_DIR)/tests/service_probe.exe: $(BUILD_DIR)/tests/service_probe.elf $(EXTERNAL_MKEXE)
	$(EXTERNAL_MKEXE) $< $@

.PHONY: test-service
test-service: $(IMG) $(BIN_DIR)/resman-service.bin $(BUILD_DIR)/tests/service_probe.exe
	PYTHONPATH=tests python3 -B -c 'from ghost_autoload_test import check; check("pc","service"); check("q35","service")'

$(BUILD_DIR)/tests/session_probe.o: tests/session_probe.c $(wildcard lib/include/*.h)
	@mkdir -p $(@D)
	$(TOOL_C) $(EXTERNAL_CFLAGS) $(LIB_INC) -c $< -o $@
$(BUILD_DIR)/tests/session_probe.elf: $(BUILD_DIR)/tests/session_probe.o \
    $(addprefix $(BUILD_DIR)/lib/app/,app.o fs.o mem.o string.o bitmap.o convert.o) tools/mkexe/lwp.ld
	$(TOOL_LD) $(LDFLAGS) --emit-relocs -T tools/mkexe/lwp.ld $(filter %.o,$^) $(LIBGCC) -o $@
$(BUILD_DIR)/tests/session_probe.exe: $(BUILD_DIR)/tests/session_probe.elf $(EXTERNAL_MKEXE)
	$(EXTERNAL_MKEXE) $< $@
test-sessions: $(BUILD_DIR)/tests/session_probe.exe
include external/network/build.mk
