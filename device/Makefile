# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
# MTvave-32 device layer.
#   make -C device host          host check: screen, keys, MIDI merge; PNG screenshots in $(OUT)
#   make -C device font          regenerate font5x7.h from tools/gen_font.py
#   make -C device firmware      the FM-1 firmware (build.sh; needs JIELI_TOOLCHAIN, AC79_SDK for the package)
CC ?= cc
CFLAGS ?= -std=c99 -O2 -g -Wall -Wextra -Wshadow -Wno-unused-parameter
OUT ?= build/screens
HOST := build/host

.PHONY: host font firmware clean
host: $(HOST)/screen_test
	mkdir -p $(OUT)
	$(HOST)/screen_test $(OUT)

$(HOST)/screen_test: host/screen_test.c screen.c keys.c midi_merge.c screen.h keys.h midi_merge.h font5x7.h
	mkdir -p $(HOST)
	$(CC) $(CFLAGS) -fsanitize=address,undefined -o $@ host/screen_test.c screen.c keys.c midi_merge.c

font:
	python3 tools/gen_font.py > font5x7.h

firmware:
	sh build.sh

clean:
	rm -rf build
