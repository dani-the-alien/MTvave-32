#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
# Run MTVTEST.EXE inside a headless DOSBox and validate the logs.
#
#   sh tools/run_dosbox.sh [build-dir]
#
# 1. /DUMP runs of every test (no MPU emulated) -> compared byte-for-byte
#    with the host harness (build/test_host) logs and run through
#    check_log.py.
# 2. Real MPU-401 runs (DOSBox "intelligent" MPU, MIDI output discarded):
#    exercises reset/UART init, DRR polling and the 1 kHz PIT timer; the
#    real-time /LOG timestamps are compared against the virtual ones.
# 3. A run with no MPU emulated, which must fail cleanly with exit code 2.
#
# Needs: dosbox (0.74 or DOSBox-Staging), python3.  MIT licensed.
set -eu
B=${1:-build}
HERE=$(cd "$(dirname "$0")/.." && pwd)
B=$(cd "$HERE" && cd "$B" && pwd)
RUN="$B/dosbox_run"
rm -rf "$RUN"
mkdir -p "$RUN/dump" "$RUN/real" "$RUN/nompu" "$B/logs_host"
DOSBOX=${DOSBOX:-dosbox}
export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy

conf() { # $1 = mpu401 setting
cat <<EOF
[sdl]
output=surface
[dosbox]
memsize=4
[cpu]
core=normal
cputype=auto
cycles=${CYCLES:-max}
[mixer]
nosound=true
[midi]
mpu401=$1
mididevice=none
[sblaster]
sbtype=none
[speaker]
pcspeaker=false
[autoexec]
EOF
}

run_box() { # $1 dir, $2 mpu mode
    cp "$B/MTVTEST.EXE" "$1/"
    conf "$2" > "$1/dosbox.conf"
    timeout ${DOSBOX_TIMEOUT:-600} "$DOSBOX" -conf "$1/dosbox.conf" \
        -c "mount c \"$1\"" -c "c:" -c "call RUN.BAT" -c "exit" >"$1/dosbox.out" 2>&1 || true
}

# ---- 1. dump runs -------------------------------------------------------
{
    echo "@echo off"
    for t in 1 2 3 4 5 6 7 8 9 10 11 12; do
        echo "MTVTEST /T:$t /DUMP:T$t.LOG > T$t.TXT"
    done
    echo "MTVTEST /T:3 /ALT /DUMP:T3ALT.LOG > T3ALT.TXT"
    echo "MTVTEST /T:9 /DELAY:0 /DUMP:T9D0.LOG > T9D0.TXT"
    echo "MTVTEST /T:1 \"/TEXT:Hello from DOS!\" /DUMP:T1TXT.LOG > T1TXT.TXT"
    echo "MTVTEST /SELFTEST > SELFTEST.TXT"
} | sed 's/$/\r/' > "$RUN/dump/RUN.BAT"
run_box "$RUN/dump" none

"$B/test_host" /T:1 "/TEXT:Hello from DOS!" /DUMP:"$B/logs_host/T1TXT.LOG" >/dev/null
for t in 1 2 3 4 5 6 7 8 9 10 11 12; do
    "$B/test_host" /T:$t /DUMP:"$B/logs_host/T$t.LOG" >/dev/null
done
"$B/test_host" /T:3 /ALT /DUMP:"$B/logs_host/T3ALT.LOG" >/dev/null
"$B/test_host" /T:9 /DELAY:0 /DUMP:"$B/logs_host/T9D0.LOG" >/dev/null

fail=0
echo "== DOSBox /DUMP logs vs host harness =="
for f in T1 T1TXT T2 T3 T3ALT T4 T5 T6 T7 T8 T9 T9D0 T10 T11 T12; do
    d=$(find "$RUN/dump" -maxdepth 1 -iname "$f.LOG" | head -1)
    if [ -z "$d" ]; then echo "  $f: missing from DOSBox run"; fail=1; continue; fi
    if tr -d '\r' < "$d" | cmp -s - "$B/logs_host/$f.LOG"; then
        echo "  $f: identical ($(wc -l < "$d") lines)"
    else
        echo "  $f: DIFFERENT"; fail=1
    fi
done
echo "== self test inside DOSBox =="
tr -d '\r' < "$(find "$RUN/dump" -maxdepth 1 -iname SELFTEST.TXT)" | sed 's/^/  /'

echo "== check_log.py on DOSBox dump logs =="
python3 -I "$HERE/tools/check_log.py" $(find "$RUN/dump" -maxdepth 1 -iname "*.LOG" | sort) || fail=1

# ---- 2. real MPU runs ----------------------------------------------------
{
    echo "@echo off"
    echo "MTVTEST /T:2,3 /LOG:REAL3.LOG > REAL3.TXT"
    echo "if errorlevel 1 echo FAIL > RC3.TXT"
    echo "MTVTEST /T:10 /LOG:REAL10.LOG > REAL10.TXT"
    echo "if errorlevel 1 echo FAIL > RC10.TXT"
    echo "MTVTEST /T:9 /DELAY:0 /LOG:REAL9.LOG > REAL9.TXT"
} | sed 's/$/\r/' > "$RUN/real/RUN.BAT"
run_box "$RUN/real" intelligent
echo "== real MPU-401 (DOSBox intelligent MPU, MIDI discarded) =="
for f in REAL3 REAL10 REAL9; do
    echo "  -- $f.TXT:"; tr -d '\r' < "$(find "$RUN/real" -maxdepth 1 -iname "$f.TXT")" | head -8 | sed 's/^/     /'
done
# DOSBox creates the redirect target even when the IF is false, so look
# at the contents, not just the file's existence.
if cat $(find "$RUN/real" -maxdepth 1 -iname "RC*.TXT") /dev/null | grep -q FAIL; then
    echo "  real-MPU run returned an error"; fail=1
fi
python3 -I "$HERE/tools/check_log.py" $(find "$RUN/real" -maxdepth 1 -iname "REAL*.LOG" | sort) || fail=1
# Timing: compare real timestamps of test 10 with the virtual-clock log.
python3 -I - "$(find "$RUN/real" -maxdepth 1 -iname REAL10.LOG)" "$B/logs_host/T10.LOG" <<'EOF' || fail=1
import sys
def load(p):
    out = []
    for l in open(p):
        l = l.strip()
        if l and not l.startswith('#'):
            t, rest = l.split(' ', 1)
            out.append((int(t), rest))
    return out
r, v = load(sys.argv[1]), load(sys.argv[2])
# the real run ends with 16 extra CC123 messages sent on exit
r = r[:len(v)]
same = [a[1] for a in r] == [b[1] for b in v]
# align on the first note-on
i0 = next(i for i, m in enumerate(v) if m[1].startswith('9'))
off = r[i0][0] - v[i0][0]
dev = [abs((a[0] - r[i0][0]) - (b[0] - v[i0][0])) for a, b in zip(r[i0:], v[i0:])]
print("  test 10 real vs virtual: same bytes=%s, %d msgs, max timing deviation %d ms, mean %.2f ms"
      % (same, len(v), max(dev), sum(dev) / len(dev)))
sys.exit(0 if same and max(dev) <= 20 else 1)
EOF

# ---- 3. no MPU -------------------------------------------------------------
printf '@echo off\r\nMTVTEST /T:1 > NOMPU.TXT\r\nif errorlevel 2 echo RC2 > RC.TXT\r\n' > "$RUN/nompu/RUN.BAT"
run_box "$RUN/nompu" none
echo "== no MPU emulated =="
tr -d '\r' < "$(find "$RUN/nompu" -maxdepth 1 -iname NOMPU.TXT)" | sed 's/^/  /'
if cat $(find "$RUN/nompu" -maxdepth 1 -iname RC.TXT) /dev/null | grep -q RC2; then
    echo "  exit code 2 as expected"
else
    echo "  expected exit code 2"; fail=1
fi

[ $fail = 0 ] && echo "ALL DOSBOX CHECKS PASSED" || { echo "SOME DOSBOX CHECKS FAILED"; exit 1; }
