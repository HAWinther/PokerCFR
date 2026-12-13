#!/usr/bin/env bash
set -euo pipefail
if (( $# < 2 || $# > 3 )); then echo "Usage: $0 CHECKPOINT.twres NEW_RESULTS_DIRECTORY [evaluation_seed=456]" >&2; exit 2; fi
checkpoint=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
[[ -f "$checkpoint" ]] || { echo "Missing checkpoint." >&2; exit 1; }
project=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
solver=${SOLVER:-"${BUILD_DIR:-$project/build-joker}/cfr_taiwanese_joker"}
[[ -x "$solver" ]] || { echo "Run bash taiwanese/cluster/joker/build.sh first." >&2; exit 1; }
identity=$("$solver" info)
[[ "$identity" == "joker_hands 7106606 table_bytes 6140107584 "* ]] || { echo "Wrong solver; rebuild the joker package." >&2; exit 1; }
mkdir "$2"
results=$(cd "$2" && pwd)
seed=${3:-456}
{ "$solver" info; printf 'checkpoint=%s\nhands=%s\nselection=%s\nholdout=%s\nseed=%s\n' "$checkpoint" "${RESPONSE_HANDS:-500}" "${SELECTION_DEALS:-1000}" "${HOLDOUT_DEALS:-2000}" "$seed"; } > "$results/config.txt"
"$solver" response "$checkpoint" "${RESPONSE_HANDS:-500}" "${SELECTION_DEALS:-1000}" "${HOLDOUT_DEALS:-2000}" \
  --eval-seed "$seed" --memory-mib "${MEMORY_MIB:-8192}" --csv "$results/response.csv" 2>&1 | tee "$results/summary.txt"
echo "Transfer $results; leave the checkpoint on the cluster."
