#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
# Fetch only the three files of JieLi's AC79 SDK (Apache-2.0) that the package needs (tools/fm1pkg.py in the
# BSP), plus the SDK's LICENSE, from JieLi's own repository at the revision the BSP was tested with, and check
# them by hash (the hashes of device/bsp/tools/get_sdk.sh). The BSP's get_sdk.sh fetches far more (~0.5 GB);
# both give a valid AC79_SDK for device/build.sh. Retries: the connection to gitee.com resets now and then.
#   device/tools/get_sdk_min.sh [DEST]      (default: ~/.jieli/ac79-sdk)     then: export AC79_SDK=DEST
set -e
DEST="${1:-$HOME/.jieli/ac79-sdk}"
URL="${SDK_URL:-https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK.git}"
REV=d179b4484759423312073f5fbb232501aa491047      # AC79NN_SDK_V1.2.1_2023-12-13
mkdir -p "$DEST"
cd "$DEST"
[ -d .git ] || git init -q .
git remote add origin "$URL" 2>/dev/null || git remote set-url origin "$URL"
i=0
until git fetch -q --depth 1 --filter=blob:none origin "$REV"; do
    i=$((i + 1)); [ $i -lt 6 ] || { echo "get_sdk_min: fetch failed" >&2; exit 1; }; sleep 3
done
git sparse-checkout init --no-cone
git sparse-checkout set /LICENSE /cpu/wl82/tools/uboot.boot /cpu/wl82/tools/cfg_tool.bin /cpu/wl82/tools/cfg/eq_cfg_hw.bin
i=0
until git checkout -q FETCH_HEAD; do
    i=$((i + 1)); [ $i -lt 6 ] || { echo "get_sdk_min: checkout failed" >&2; exit 1; }; sleep 3
done
check() { echo "$2  $1" | sha256sum -c - >/dev/null || { echo "get_sdk_min: $1 is not the tested file" >&2; exit 1; }; }
check cpu/wl82/tools/uboot.boot        4e3b4c220dc96641cb5a723f41e68ce41d5261ae9434bb33fbd7f2c59976ded4
check cpu/wl82/tools/cfg_tool.bin      276579954f076886a6a7694f65dc71c034a63a2c204b76749065c0ac7b010d1b
check cpu/wl82/tools/cfg/eq_cfg_hw.bin 41167491bffed4651750719c973d2758adeb9021a5670d02d6a53c85ed80ea7d
echo "AC79_SDK=$DEST (Apache-2.0: see $DEST/LICENSE)"
