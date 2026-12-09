#!/usr/bin/env bash
# A long full-razz solve for a machine with many cores, with snapshots, measurements and the browser pages in web/.
#
#   tools/solve_razz.sh [hours] [threads]          e.g. tools/solve_razz.sh 24 32
#
# Environment (optional): ABSTRACTION=v2 (or v1, v3, v4)   OUT=razz_long (output folder)
#   BR_ABSTRACTION=v3 (the measurements' responder)   EXPORT=1 (0: do not export to web/ at the end)
#
# Safe to interrupt and run again: it resumes from the last saved state (saved every few minutes).
# It writes, in $OUT/:
#   razz.mccfr                 the strategy (about 0.8 GB for v2)
#   razz_<H>h.mccfr            snapshots after 1, 2, 4, 8, ... hours
#   solve.log                  progress
#   br_<H>h.log                exploitability measurements (lower bounds) of the snapshots
# At the end the strategy is exported to web/data and the pages in web/ are rebuilt.
# Memory: the solve needs about 1 GB; each measurement about 3 GB more.
set -euo pipefail
HOURS=${1:-8}
THREADS=${2:-0}                       # 0 = all cores
ABS=${ABSTRACTION:-v2}
OUT=${OUT:-razz_long}
UNIT=${UNIT_MINUTES:-60}              # minutes per "hour" (for testing the script quickly)
BR_ARGS=${BR_ARGS:-}                  # extra options for the measurements, e.g. "--samples 5000000"
BR_ABS=${BR_ABSTRACTION:-v3}          # the measurements' responder (v4 sees fourth street finer)
EXPORT=${EXPORT:-1}                   # 0: leave web/ as it is
cd "$(dirname "$0")/.."

echo "Building ..."
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release > /dev/null
cmake --build build -j --target cfr_razz_full > /dev/null
TOOL=./build/cfr_razz_full
mkdir -p "$OUT"
NCORES=$([ "$THREADS" -gt 0 ] && echo "$THREADS" || (nproc 2> /dev/null || sysctl -n hw.ncpu))

# Settings found best on 2 cores (see CFR.md): pruning after a warm-up, Linear-CFR discounting.
# The discount interval scales with the number of cores (about one discount every ~1-2 minutes).
DISCOUNT_INTERVAL=$((10000000 * NCORES))
REPORT=$((50000000 * NCORES))
SETTINGS="--abstraction $ABS --threads $THREADS --report $REPORT --report-deals 0 --discount-interval $DISCOUNT_INTERVAL --discount-until -1"

# Minutes of training already done (from the log), so that a restart continues the schedule
done_minutes() { grep -o '[0-9]* s of training' "$OUT/solve.log" 2> /dev/null | tail -1 | awk '{print int($1 / 60)}' || echo 0; }
total_done=0
[ -f "$OUT/minutes_done" ] && total_done=$(cat "$OUT/minutes_done")

for snap in 1 2 4 8 16 32 64 128; do
  [ "$snap" -gt "$HOURS" ] && break
  target=$((snap * UNIT))
  [ -f "$OUT/razz_${snap}h.mccfr" ] && continue
  if [ "$total_done" -lt "$target" ]; then
    resume=""; [ -f "$OUT/razz.mccfr" ] && resume="--resume"
    echo "Solving until ${snap} h (${NCORES} cores) ..."
    $TOOL solve $SETTINGS $resume --iterations 1000000000000 --minutes $((target - total_done)) --out "$OUT/razz.mccfr" >> "$OUT/solve.log" 2>&1
    total_done=$((total_done + $(done_minutes)))
    echo "$total_done" > "$OUT/minutes_done"
  fi
  cp "$OUT/razz.mccfr" "$OUT/razz_${snap}h.mccfr"
  tail -1 "$OUT/solve.log"
done

echo "Measuring the snapshots (exploitability lower bounds, responder with $BR_ABS information) ..."
for f in "$OUT"/razz_*h.mccfr; do
  log="$OUT/br_$(basename "${f%.mccfr}" | sed "s/razz_//").log"
  [ -f "$log" ] && continue
  $TOOL br --abstraction "$ABS" --br-abstraction "$BR_ABS" --threads "$THREADS" $BR_ARGS --strategy "$f" > "$log" 2>&1
  grep "exploitability >=" "$log" | sed "s|^|$(basename "$f"): |"
done

if [ "$EXPORT" = 1 ] && [ -f web/src/build.py ]; then
  echo "Exporting the strategy to web/data and rebuilding the pages ..."
  $TOOL export-explorer --abstraction "$ABS" --strategy "$OUT/razz.mccfr" --dir web/data/strategy > /dev/null
  $TOOL export --abstraction "$ABS" --strategy "$OUT/razz.mccfr" --out web/data/third_street.json > /dev/null
  gzip -9 -f web/data/strategy/*.bin web/data/third_street.json   # kept gzipped in the repository
  python3 web/src/build.py
fi
echo "Done: $OUT/"
