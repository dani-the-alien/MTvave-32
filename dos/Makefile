# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
# MTVTEST build (GNU make on a Linux/macOS host).
#
#   make WATCOM=/path/to/open-watcom-v2      -> build/MTVTEST.EXE
#   make host                                -> build/test_host (host gcc/cc)
#   make check                               -> host logs + tools/check_log.py
#   make dosbox-check                        -> run MTVTEST.EXE /DUMP in DOSBox
#
# WATCOM must point at an OpenWatcom v2 install (the directory containing
# binl64/, h/, lib286/).  Nothing is installed system-wide.

WATCOM ?=
ifeq ($(WATCOM),)
  $(if $(filter host check clean,$(MAKECMDGOALS)),,$(error Set WATCOM=/path/to/open-watcom-v2))
endif

# Pick the host binary directory of the OpenWatcom install.
UNAME_M := $(shell uname -m)
ifeq ($(UNAME_M),x86_64)
  WBIN := $(WATCOM)/binl64
else ifeq ($(UNAME_M),aarch64)
  WBIN := $(WATCOM)/arml64
else
  WBIN := $(WATCOM)/binl
endif

export WATCOM
export INCLUDE := $(WATCOM)/h
export PATH := $(WBIN):$(PATH)

B := build

# 16-bit DOS, small model, 8086 instructions only (runs on anything),
# optimise for size, all warnings.
WCFLAGS := -zq -bt=dos -ms -0 -os -w4 -we -i=$(WATCOM)/h

DOS_SRC := mtvtest.c dosplat.c tests.c mtvmidi.c timbres.c
DOS_OBJ := $(patsubst %.c,$(B)/%.obj,$(DOS_SRC))
HDRS    := $(wildcard *.h)

HOSTCC     ?= cc
HOSTCFLAGS ?= -std=c89 -O2 -Wall -Wextra -pedantic -D_DEFAULT_SOURCE
HOST_SRC   := test_host.c tests.c mtvmidi.c timbres.c

PYTHON ?= python3

.PHONY: all host check dosbox-check clean

all: $(B)/MTVTEST.EXE

$(B):
	mkdir -p $(B)

$(B)/%.obj: %.c $(HDRS) | $(B)
	wcc $(WCFLAGS) -fo=$@ $<

$(B)/MTVTEST.EXE: $(DOS_OBJ)
	wlink option quiet system dos name $@ option map=$(B)/MTVTEST.MAP \
	    option stack=4096 $(foreach o,$(DOS_OBJ),file $(o))

host: $(B)/test_host

$(B)/test_host: $(HOST_SRC) $(HDRS) | $(B)
	$(HOSTCC) $(HOSTCFLAGS) -o $@ $(HOST_SRC)

# Host harness: one log per test, then validate.
check: $(B)/test_host
	$(B)/test_host /SELFTEST
	mkdir -p $(B)/logs_host
	for t in 1 2 3 4 5 6 7 8 9 10 11 12; do \
	    $(B)/test_host /T:$$t /DUMP:$(B)/logs_host/T$$t.LOG || exit 1; done
	$(B)/test_host /T:3 /ALT /DUMP:$(B)/logs_host/T3ALT.LOG
	$(B)/test_host /T:9 /DELAY:0 /DUMP:$(B)/logs_host/T9D0.LOG
	$(PYTHON) -I tools/check_log.py $(B)/logs_host/*.LOG

dosbox-check: $(B)/MTVTEST.EXE $(B)/test_host
	sh tools/run_dosbox.sh $(B)

clean:
	rm -rf $(B)
