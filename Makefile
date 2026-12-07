# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
# Host build: unit tests and tools. The FM-1 firmware build lives in device/.
CC ?= cc
CFLAGS ?= -std=c99 -O2 -g -Wall -Wextra -Wshadow -Wno-unused-parameter
CPPFLAGS += -Icore/include -Icore/src -Icore/fm
BUILD := build

CORE_SRC := core/src/mtv_synth.c core/src/mt32_mem.c core/src/mtv_reverb.c core/src/mtv_translate.c core/src/mtv_mul.c
FM_SRC := core/fm/mtv_fm.c core/src/mtv_mul.c
PATCH_SRC := core/src/mtv_patches.c core/src/mtv_drums.c

.PHONY: all test clean
all: $(BUILD)/synth_test $(BUILD)/fm_test $(BUILD)/translate_test $(BUILD)/midi2wav

$(BUILD):
	mkdir -p $(BUILD)

# synth layer against a stub FM engine and stub sounds: fast, deterministic
$(BUILD)/synth_test: tests/synth_test.c tests/stub_fm.c tests/stub_patches.c tests/stub_drums.c $(CORE_SRC) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $^

test: $(BUILD)/synth_test
	$(BUILD)/synth_test

clean:
	rm -rf $(BUILD)

# real engine + real sounds (needs core/fm and core/src/mtv_patches.c)
$(BUILD)/midi2wav: host/midi2wav.c $(CORE_SRC) core/fm/mtv_fm.c $(PATCH_SRC) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $^ -lm

$(BUILD)/fm_test: tests/fm_test.c $(FM_SRC) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $^ -lm

.PHONY: fm-test tables patches tools
fm-test:
	tests/build_fm.sh
tables:
	python3 tools/gen_fm_tables.py
patches:
	python3 tools/gen_patches.py
tools: $(BUILD)/midi2wav

$(BUILD)/translate_test: tests/translate_test.c core/src/mtv_translate.c $(FM_SRC) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DMTV_TRANSLATE_TESTING -o $@ $^ -lm
