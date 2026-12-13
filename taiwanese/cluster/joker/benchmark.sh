#!/usr/bin/env bash
set -euo pipefail
if [[ $# != 1 ]]; then echo "Usage: $0 NEW_RESULTS_DIRECTORY" >&2; exit 2; fi
project=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
solver=${SOLVER:-"${BUILD_DIR:-$project/build-joker}/cfr_taiwanese_joker"}
[[ -x "$solver" ]] || { echo "Run bash taiwanese/cluster/joker/build.sh first." >&2; exit 1; }
identity=$("$solver" info)
[[ "$identity" == "joker_hands 7106606 table_bytes 6140107584 "* ]] || { echo "Wrong solver; rebuild the joker package." >&2; exit 1; }
mkdir "$1"
results=$(cd "$1" && pwd)
{ uname -a; "$solver" info; printf 'samples=%s\nthreads=%s\n' "${BENCH_SAMPLES:-100000}" "${THREAD_COUNTS:-1 32 64 128}"; if command -v lscpu >/dev/null 2>&1; then lscpu; fi; } > "$results/config.txt"
for threads in ${THREAD_COUNTS:-1 32 64 128}; do
  echo "Benchmarking $threads threads; no training."
  "$solver" benchmark --samples "${BENCH_SAMPLES:-100000}" --threads "$threads" --seed 456 | tee "$results/threads-$threads.json"
done
