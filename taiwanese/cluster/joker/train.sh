#!/usr/bin/env bash
set -euo pipefail
if (( $# < 2 || $# > 3 )); then echo "Usage: $0 new|resume CHECKPOINT.twres [additional_iterations=1000000000]" >&2; exit 2; fi
mode=$1
checkpoint=$2
iterations=${3:-1000000000}
case "$mode" in new) operation=train-new;; resume) operation=train;; *) echo "First argument must be new or resume." >&2; exit 2;; esac
[[ "$iterations" =~ ^[1-9][0-9]*$ ]] || { echo "Iterations must be positive." >&2; exit 2; }
project=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
solver=${SOLVER:-"${BUILD_DIR:-$project/build-joker}/cfr_taiwanese_joker"}
[[ -x "$solver" ]] || { echo "Run bash taiwanese/cluster/joker/build.sh first." >&2; exit 1; }
identity=$("$solver" info)
[[ "$identity" == "joker_hands 7106606 table_bytes 6140107584 "* ]] || { echo "Wrong solver; rebuild the joker package." >&2; exit 1; }
if [[ "$mode" == new && -e "$checkpoint" ]]; then echo "Checkpoint exists; use resume." >&2; exit 1; fi
if [[ "$mode" == resume && ! -f "$checkpoint" ]]; then echo "Resume checkpoint does not exist." >&2; exit 1; fi
threads=${THREADS:-${SLURM_CPUS_PER_TASK:-128}}
[[ "$threads" =~ ^[1-9][0-9]*$ ]] && (( threads <= 128 )) || { echo "Use 1..128 threads." >&2; exit 2; }
mkdir -p "$(dirname "$checkpoint")"
checkpoint=$(cd "$(dirname "$checkpoint")" && pwd)/$(basename "$checkpoint")
log=$(mktemp "${checkpoint}.train.XXXXXX")
args=("$operation" "$iterations" "$checkpoint" --parallel --threads "$threads" \
  --memory-mib "${MEMORY_MIB:-8192}" --checkpoint-every "${CHECKPOINT_EVERY:-10000000}" \
  --progress-every "${PROGRESS_EVERY:-1000000}")
if [[ "$mode" == new ]]; then args+=(--seed "${TRAIN_SEED:-42}"); fi
if [[ -n ${TRAIN_SECONDS:-} ]]; then args+=(--seconds "$TRAIN_SECONDS"); fi
printf 'solver=%s\nmode=%s\niterations=%s\nthreads=%s\n' "$solver" "$mode" "$iterations" "$threads" > "$log"
printf 'command=' >> "$log"
printf '%q ' "$solver" "${args[@]}" >> "$log"
printf '\n%s\n' "$identity" >> "$log"
echo "Training log: $log"
"$solver" "${args[@]}" 2>&1 | tee -a "$log"
