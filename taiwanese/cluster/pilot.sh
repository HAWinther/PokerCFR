#!/usr/bin/env bash
# Run sequential scaling trials on one shared-memory node. Never edit the input.
set -euo pipefail
if [[ $# -lt 2 ]]; then
  echo "Usage: $0 BASELINE.twres NEW_RESULTS_DIR [additional_iterations=1000000]" >&2
  exit 2
fi
baseline=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
results=$2
iterations=${3:-1000000}
project=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
solver=${SOLVER:-"$project/build-cluster/cfr_taiwanese_resident"}
threads_list=${THREAD_COUNTS:-"1 2 4 8 16 32 64 128"}
[[ -f "$baseline" && -x "$solver" ]]
# Fail rather than overwrite previous observations.
mkdir "$results"
results=$(cd "$results" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/taiwanese-pilot.XXXXXX")
trap 'rm -rf "$work"' EXIT
printf 'baseline=%s\niterations=%s\nthreads=%s\n' "$baseline" "$iterations" "$threads_list" > "$results/config.txt"
uname -a >> "$results/config.txt"
if command -v lscpu >/dev/null 2>&1; then lscpu >> "$results/config.txt"; fi
timing=(env)
if [[ $(uname -s) == Linux && -x /usr/bin/time ]]; then timing=(/usr/bin/time -v); fi
for threads in $threads_list; do
  cp "$baseline" "$work/trial.twres"
  "${timing[@]}" "$solver" train "$iterations" "$work/trial.twres" --parallel --threads "$threads" \
    --memory-mib "${MEMORY_MIB:-8192}" --checkpoint-every "$iterations" \
    2>&1 | tee "$results/train-$threads.log"
  if [[ ${RUN_EVALUATION:-1} == 1 ]]; then
    "$solver" response "$work/trial.twres" "${RESPONSE_HANDS:-100}" \
      "${SELECTION_DEALS:-100}" "${HOLDOUT_DEALS:-200}" --eval-seed 123 \
      --memory-mib "${MEMORY_MIB:-8192}" --csv "$results/response-$threads.csv" 2>&1 | tee "$results/response-$threads.log"
  fi
  # Trial checkpoints are disposable; retain the immutable baseline and logs.
  rm "$work/trial.twres"
done
