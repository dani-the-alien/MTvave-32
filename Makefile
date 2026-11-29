# SPDX-License-Identifier: MIT
# Host build: unit tests and tools. The FM-1 firmware build lives in device/.
CC ?= cc
CFLAGS ?= -std=c99 -O2 -g -Wall -Wextra -Wshadow -Wno-unused-parameter
CPPFLAGS += -Icore/include -Icore/src -Icore/fm
BUILD := build

CORE_SRC := core/src/mtv_synth.c core/src/mt32_mem.c core/src/mtv_reverb.c core/src/mtv_translate.c
FM_SRC := core/fm/mtv_fm.c
PATCH_SRC := core/src/mtv_patches.c

.PHONY: all test clean
all: $(BUILD)/synth_test

$(BUILD):
	mkdir -p $(BUILD)

# synth layer against a stub FM engine and stub sounds: fast, deterministic
$(BUILD)/synth_test: tests/synth_test.c tests/stub_fm.c tests/stub_patches.c $(CORE_SRC) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $^

test: $(BUILD)/synth_test
	$(BUILD)/synth_test

clean:
	rm -rf $(BUILD)
