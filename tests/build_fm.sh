#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
# Build and run the FM engine tests (core/fm).
#
#   tests/build_fm.sh [render_dir]
#
# render_dir (default: $FM_RENDER_DIR, else build/fm_renders) receives the WAVs and raw renders.
# With DEXED_MSFA=<dexed checkout>/source/msfa set, also builds Dexed's msfa as a reference
# (tests/fm_oracle.cpp; needs a C++17 compiler) and compares with tests/fm_compare.py (needs numpy).
# Also checks that core/fm/mtv_fm_tables.h is what tools/gen_fm_tables.py generates, and that the
# engine compiles warning-free with gcc and clang.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BUILD="$ROOT/build/fm"
OUT=${1:-${FM_RENDER_DIR:-$ROOT/build/fm_renders}}
CC=${CC:-cc}
mkdir -p "$BUILD" "$OUT"

python3 "$ROOT/tools/gen_fm_tables.py" "$BUILD/mtv_fm_tables.h"
cmp "$BUILD/mtv_fm_tables.h" "$ROOT/core/fm/mtv_fm_tables.h" || { echo "mtv_fm_tables.h is stale: run tools/gen_fm_tables.py"; exit 1; }

for c in gcc clang; do
    if command -v $c >/dev/null 2>&1; then
        $c -std=c99 -O2 -Wall -Wextra -Wshadow -Werror -c "$ROOT/core/fm/mtv_fm.c" -o "$BUILD/mtv_fm_$c.o"
    fi
done

$CC -std=c99 -O2 -Wall -Wextra -o "$BUILD/fm_test" "$ROOT/tests/fm_test.c" "$ROOT/core/fm/mtv_fm.c" "$ROOT/core/src/mtv_mul.c" -lm
"$BUILD/fm_test" "$OUT"

if [ -n "$DEXED_MSFA" ]; then
    O="$BUILD/oracle"
    rm -rf "$O" && mkdir -p "$O/msfa"
    # msfa includes "../debugger/Logger.h": put msfa beside the stub debugger/ directory
    cp "$DEXED_MSFA"/*.cc "$DEXED_MSFA"/*.cpp "$DEXED_MSFA"/*.h "$O/msfa/"
    cp -r "$ROOT/tests/fm_oracle_stubs/debugger" "$O/"
    ${CXX:-c++} -std=c++17 -O2 -w -I "$O/msfa" -I "$ROOT/tests/fm_oracle_stubs" -o "$O/fm_oracle" \
        "$ROOT/tests/fm_oracle.cpp" "$O/msfa/dx7note.cc" "$O/msfa/env.cc" "$O/msfa/exp2.cc" \
        "$O/msfa/fm_core.cc" "$O/msfa/fm_op_kernel.cc" "$O/msfa/freqlut.cc" "$O/msfa/lfo.cc" \
        "$O/msfa/pitchenv.cc" "$O/msfa/sin.cc" "$O/msfa/porta.cpp"
    python3 "$ROOT/tests/fm_compare.py" "$O/fm_oracle" "$OUT"
fi
