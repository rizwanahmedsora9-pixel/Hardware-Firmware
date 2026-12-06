# =============================================================================
# ALi M3510C DVB-S2 firmware — build rules
#
#   make llvm       build with LLVM (clang + ld.lld + llvm-objcopy) -> build/llvm/
#   make            cross-compile with a gcc mipsel toolchain -> build/
#   make flash      build/full_4mb_flash.bin (compatible flat-layout base; NCRC dumps refused)
#   make verify     static checks of the built image (entry, layout, codegen)
#   make abs        pack build/ali_m3510c_fw.abs (full 4 MiB image from the dump)
#   make alisim     boot the packed .abs in AliSimulator, drive it, capture
#   make full       the whole pipeline: check test build entries pack alisim
#   make ota        build/FIRMWARE.BIN for the USB upgrade path
#   make check      host-side -Wall -Wextra -Werror check of every source
#   make test       host unit tests (database, demux, IR, USB/OTA)
#   make preview    render the OSD to build/osd_preview.png
#   make font       regenerate drivers/hal_osd_font.h
#   make clean
#
# The specification's flag set is used verbatim for target builds; `make flags`
# prints it so it can be diffed against the requirement.
# =============================================================================
# Build date is a build input, not a compiler macro: reproducible by default, and
# clang rejects __DATE__ under -Werror.
BUILD_DATE ?= $(shell date -u +%Y-%m-%d)

CROSS   ?= mipsel-elf-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
SIZE    := $(CROSS)size

BUILD   := build
TARGET  := $(BUILD)/ali_m3510c_fw

CFLAGS  := -EL -march=24kec -mtune=24kec -mabi=32 -msoft-float -ffreestanding -nostdlib \
           -fno-builtin -mno-abicalls -fno-pic -G 0 -O2 -Wall -Wextra -Werror \
           -std=c99 -I. -Ios -Idrivers -Iapp -Inet -ffunction-sections -fdata-sections \
           -DFW_BUILD_DATE='"$(BUILD_DATE)"'
ASFLAGS := -EL -march=24kec -mtune=24kec -mabi=32 -msoft-float -mno-abicalls -fno-pic -G 0 -I.
LDFLAGS := -EL -march=24kec -mabi=32 -nostdlib -T linker.ld -Wl,--gc-sections \
           -Wl,-Map=$(BUILD)/fw.map,--cref

# Host verification flags: same warning policy, no MIPS-specific options.
HOST_C  := -std=c99 -O1 -g -Wall -Wextra -Werror -I. -Ios -Idrivers -Iapp -Inet

SRCS := main.c $(wildcard os/*.c drivers/*.c app/*.c net/*.c)
ASMS := boot/crt0.S
HDRS := $(wildcard os/*.h drivers/*.h app/*.h net/*.h)
OBJS := $(patsubst %.c,$(BUILD)/%.o,$(SRCS)) $(patsubst %.S,$(BUILD)/%.o,$(ASMS))

# Sources every hosted test links against (no display, no tuner, no net glue).
LIB_SRCS := os/libc_min.c os/osal.c os/int64_math.c drivers/hal_ali3510c.c \
            drivers/hal_flash.c drivers/hal_demux.c drivers/driver_ir.c app/flash_db.c \
            app/si_parser.c app/epg_eit.c app/usb_db_backup.c \
            app/usb_ota_upgrade.c net/net_lwip_glue.c net/sat2ip_server.c
HOST_TESTS := db demux ir si int64 libc usb sat2ip osd menu flash_bounds

# Full UI stack (everything except main.c) for graphics + menu engine host tests.
UI_SRCS := $(filter-out main.c,$(SRCS))

.PHONY: all llvm llvm-4mb verify abs alisim alisim-sync alisim-list alisim-gui full builds-verify flash ota ota-llvm ota-check check test linker-check preview font flags clean

all: $(TARGET).bin

# LLVM toolchain: clang + ld.lld + llvm-objcopy. The script finds `zig cc` (which
# bundles clang 22 and LLD) when no system clang/lld is on PATH; see
# tools/setup_toolchain.sh for the system-package route.
llvm:
	./tools/build_llvm.sh

$(BUILD)/llvm/ali_m3510c_fw.bin: $(SRCS) $(ASMS) $(HDRS) linker.ld tools/build_llvm.sh
	./tools/build_llvm.sh

$(BUILD)/llvm/ali_m3510c_fw.elf: $(BUILD)/llvm/ali_m3510c_fw.bin
	@test -f $@ || ./tools/build_llvm.sh

llvm-4mb:
	./tools/build_llvm.sh --4mb

verify: $(BUILD)/llvm/ali_m3510c_fw.elf
	python3 tools/verify_image.py build/llvm/ali_m3510c_fw.elf

# --- packaged 4 MiB image and the vendor emulator -----------------------------
# The .abs is a real 4 MiB ALi NCRC container: the supplied dump's bootloader,
# chunks and layout, with OUR maincode recompressed into its allocation. It is
# the artefact AliSimulator's boot ROM/bootloader can boot natively.
ABS_DUMP ?= ../vendor/dump202611220912.abs
ARCHIVE  ?= 1
LABEL    ?=

abs: $(BUILD)/llvm/ali_m3510c_fw.bin
	@test -f $(ABS_DUMP) || { echo "error: no dump at $(ABS_DUMP) (set ABS_DUMP=...)"; exit 1; }
	python3 tools/repack_ali_abs.py --dump $(ABS_DUMP) \
	  --firmware build/llvm/ali_m3510c_fw.bin \
	  --output build/ali_m3510c_fw.abs \
	  --manifest build/ali_m3510c_fw.abs.manifest.json
	python3 tools/gen_alisim_sidecar.py --abs build/ali_m3510c_fw.abs
	@if [ "$(ARCHIVE)" = "1" ]; then \
	  python3 tools/archive_build.py --abs build/ali_m3510c_fw.abs \
	    --manifest build/ali_m3510c_fw.abs.manifest.json \
	    --label "$(LABEL)"; \
	else \
	  python3 tools/sync_alisim_sidecars.py; \
	fi

# Boots the packed .abs through the emulator's own boot path (maincode CRC
# enforced), sends a NEC remote script through the modelled M6303, captures the
# display engine's output, and reports the sidecars. Auto-extracts the bundled
# vendor AliSimulator ZIP into build/.alisim/ when ALISIM_SRC is unset.
# Pass KEYS=09,19,44 to override the NEC scancode script, LABEL="..." to tag
# the archived build in builds/NNNN/, or ARCHIVE=0 to skip archiving.
alisim: abs
	@src="$$(./tools/resolve_alisim.sh)" || exit 1; \
	  rc=0; \
	  ALISIM_SRC="$$src" python3 tools/alisim_full_check.py --abs build/ali_m3510c_fw.abs \
	    --flat build/llvm/ali_m3510c_fw.bin --elf build/llvm/ali_m3510c_fw.elf \
	    --out build/alisim-full $(if $(KEYS),--keys $(KEYS),) || rc=$$?; \
	  if [ "$(ARCHIVE)" = "1" ] && [ -f build/alisim-full/report.json ]; then \
	    python3 tools/archive_build.py --attach-alisim build/alisim-full \
	      --abs build/ali_m3510c_fw.abs || true; \
	  fi; \
	  exit $$rc

# Everything, in gate order, with a summary table.
full:
	ARCHIVE="$(ARCHIVE)" LABEL="$(LABEL)" ./tools/full_pipeline.sh

# Sync standalone ../alisimulator/ (sidecars/ + dumps/ with real copy of latest
# firmware_NNNN.abs + LATEST.txt). Pass ALISIM_DIR=/path/to/external to sync
# another copy, or ALL_BUILDS=1 to place every archived build in dumps/.
alisim-sync:
	python3 tools/sync_alisim_sidecars.py \
	  $(if $(ALISIM_DIR),--alisim-dir "$(ALISIM_DIR)",) \
	  $(if $(filter 1,$(ALL_BUILDS)),--all-builds,) \
	  $(if $(filter 1,$(SYMLINK_BUILDS)),--symlink-builds,)

# Print the auto-loaded firmware and every sidecar in ../alisimulator/.
alisim-list:
	python3 tools/sync_alisim_sidecars.py --list

# Launch the standalone ../alisimulator/ TV GUI (auto-loads latest firmware
# from ../alisimulator/dumps/LATEST.txt unless ABS=... is given).
alisim-gui:
	python3 tools/sync_alisim_sidecars.py --quiet
	exec python3 ../alisimulator/run_tv.py $(if $(ABS),"$(ABS)",)

# Verify every archived numbered 4 MiB build and standalone ../alisimulator/.
builds-verify:
	python3 tools/archive_build.py --verify

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -MMD -MP -c $< -o $@

$(TARGET).elf: $(OBJS) linker.ld
	$(CC) $(OBJS) $(LDFLAGS) -o $@
	$(SIZE) $@

$(TARGET).bin: $(TARGET).elf
	$(OBJCOPY) -O binary $< $@
	@printf 'image size: %s bytes\n' "$$(stat -c %s $@)"

flash: $(TARGET).bin
	@test -f original_dump.bin || { \
	  echo "error: original_dump.bin missing — that must be a 4 MiB read of your own unit."; \
	  echo "       Without it the bootloader region would be blank, and a blank"; \
	  echo "       bootloader is a brick. Refusing to build a full dump."; exit 1; }
	python3 tools/pack_fw.py --elf-bin $(TARGET).bin --base original_dump.bin \
	  --out $(BUILD)/full_4mb_flash.bin

ota: $(TARGET).bin
	python3 tools/pack_fw.py --elf-bin $(TARGET).bin --out $(BUILD)/full_4mb_flash.bin \
	  --ota $(BUILD)/FIRMWARE.BIN --version 1

# Same container, built from the LLVM image, so the upgrade file can be produced
# on a machine with no mipsel toolchain (that is how the released one was made).
ota-llvm:
	@test -f $(BUILD)/llvm/ali_m3510c_fw.bin || { \
	  echo "error: build/llvm/ali_m3510c_fw.bin missing — run ./tools/build_llvm.sh first."; exit 1; }
	python3 tools/pack_fw.py --elf-bin $(BUILD)/llvm/ali_m3510c_fw.bin \
	  --out $(BUILD)/full_4mb_flash.bin --ota $(BUILD)/FIRMWARE.BIN --version 1

# Does the file we actually ship pass the firmware's own validator? Every other
# test builds a container in RAM, which only proves the code agrees with itself.
# Skips cleanly when the artefacts are not checked out (dist/ is release-only).
ota-check: $(BUILD)/test_ota_file
	@if [ -f dist/FIRMWARE.BIN ] && [ -f dist/ali_m3510c_fw.bin ]; then \
	  $(BUILD)/test_ota_file dist/FIRMWARE.BIN dist/ali_m3510c_fw.bin; \
	else echo "ota-check: dist/ artefacts not present, skipping"; fi

# ---- host verification ------------------------------------------------------

# 1. every translation unit compiles clean; 2. no libc headers leak in (the
#    single guarded exception is the hosted console sink in os/osal.c);
# 3. the tools are valid Python; 4. the font header is byte-identical to what
#    the generator produces (so nobody hand-edited generated data).
check:
	@fail=0; for f in main.c os/*.c drivers/*.c app/*.c net/*.c; do \
	  gcc $(HOST_C) -fsyntax-only $$f || { echo "FAIL: $$f"; fail=1; }; done; \
	  [ $$fail -eq 0 ] && echo "check: all sources clean"
	@bad=$$(grep -rn --include='*.c' --include='*.h' -E '#include <(stdio|stdlib|string|malloc|math|unistd)\.h>' \
	  main.c os drivers app net boot 2>/dev/null | grep -v '^os/osal.c:' || true); \
	  if [ -n "$$bad" ]; then echo "error: hosted libc header in freestanding code:"; echo "$$bad"; exit 1; fi; \
	  echo "check: no libc headers in target sources"
	@python3 -m py_compile tools/pack_fw.py tools/repack_ali_abs.py tools/gen_alisim_sidecar.py \
	  tools/sync_alisim_sidecars.py tools/archive_build.py tools/verify_image.py \
	  tools/gen_font.py tools/symbols.py tools/alisim_boot.py \
	  tools/alisim_full_check.py tests/test_linker_guards.py \
	  ../alisimulator/run_tv.py ../alisimulator/src/dump_catalog.py \
	  ../alisimulator/src/tv_gui.py ../alisimulator/src/gui_simulator.py && \
	  echo "check: python tools and alisimulator launchers compile"
	@bash -n tools/build_llvm.sh tools/full_pipeline.sh tools/resolve_alisim.sh \
	  ../alisimulator/run_tv.sh ../alisimulator/run_debugger.sh && \
	  sh -n tools/setup_toolchain.sh && echo "check: shell scripts valid"
	@python3 tools/pack_fw.py --selftest
	@python3 tools/repack_ali_abs.py --selftest
	@python3 tools/gen_alisim_sidecar.py --selftest
	@python3 tools/sync_alisim_sidecars.py --selftest
	@python3 tools/archive_build.py --selftest

test: $(addprefix $(BUILD)/test_,$(HOST_TESTS))
	@for t in $(HOST_TESTS); do echo "== $$t"; $(BUILD)/test_$$t || exit 1; done
	@echo "test: all host tests passed"

# Requires zig cc; exercises both successful and deliberately failing links.
linker-check:
	python3 tests/test_linker_guards.py

$(BUILD)/test_osd $(BUILD)/test_menu: $(BUILD)/test_%: tests/host_test_%.c $(UI_SRCS)
	@mkdir -p $(BUILD)
	gcc $(HOST_C) $^ -o $@

$(BUILD)/test_%: tests/host_test_%.c $(LIB_SRCS)
	@mkdir -p $(BUILD)
	gcc $(HOST_C) $^ -o $@

preview: $(BUILD)/osd_preview
	$(BUILD)/osd_preview $(BUILD)/preview
	@for f in $(BUILD)/preview-*.pgm; do \
	  convert "$$f" "$${f%.pgm}.png" 2>/dev/null || true; \
	done
	@echo "wrote $(BUILD)/preview-*.pgm (and .png when ImageMagick is present)"

$(BUILD)/osd_preview: tests/host_osd_preview.c $(UI_SRCS)
	@mkdir -p $(BUILD)
	gcc $(HOST_C) $^ -o $@

font:
	python3 tools/gen_font.py --out drivers/hal_osd_font.h

flags:
	@echo "$(CFLAGS)"

clean:
	rm -rf $(BUILD)
	rm -f os/*.o drivers/*.o app/*.o net/*.o *.o

-include $(OBJS:.o=.d)
