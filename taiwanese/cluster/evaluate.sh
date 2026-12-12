#!/usr/bin/env bash
# One checkpoint load: the loader verifies it, then response evaluation uses frozen RAM tables.
set -euo pipefail
if (( $# < 2 )); then
  echo "Usage: $0 CHECKPOINT.twres NEW_RESULTS_DIRECTORY [hero_hands=500]" >&2
  exit 2
fi
checkpoint=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
results=$2
hands=${3:-500}
project=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
solver=${SOLVER:-"$project/build-cluster/cfr_taiwanese_resident"}
[[ -f "$checkpoint" && -x "$solver" ]]
version=$("$solver" version)
if [[ "$version" != *fast-load-v2* ]]; then
  echo "Install the fast-load-v2 update before evaluating." >&2
  exit 1
fi
mkdir "$results"
results=$(cd "$results" && pwd)
{
  printf 'solver=%s\ncheckpoint=%s\nhero_hands=%s\n' "$version" "$checkpoint" "$hands"
  printf 'selection_deals=%s\nholdout_deals=%s\nevaluation_seed=%s\npolicy=%s\n' \
    "${SELECTION_DEALS:-100}" "${HOLDOUT_DEALS:-200}" "${EVAL_SEED:-123}" "${POLICY:-average}"
} > "$results/config.txt"
"$solver" response "$checkpoint" "$hands" "${SELECTION_DEALS:-100}" "${HOLDOUT_DEALS:-200}" \
  --eval-seed "${EVAL_SEED:-123}" --policy "${POLICY:-average}" \
  --memory-mib "${MEMORY_MIB:-8192}" --load-threads "${LOAD_THREADS:-32}" \
  --csv "$results/response.csv" 2>&1 | tee "$results/summary.txt"
printf 'Results saved to %s. Transfer this small folder; keep the checkpoint on the cluster.\n' "$results"
