#!/usr/bin/env bash
set -euo pipefail
if (( $# != 2 )); then echo "Usage: bash $0 CHECKPOINT.twres NEW_EXPORT_DIRECTORY" >&2; exit 2; fi
checkpoint=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
[[ -f "$checkpoint" ]] || { echo "Checkpoint not found." >&2; exit 1; }
[[ ! -e "$2" ]] || { echo "Export directory exists; choose a new directory." >&2; exit 1; }
project=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
source="$project/tools/cfr_taiwanese_joker.cpp"
for command in export-top4 response-top4; do
  grep -q "\"$command\"" "$source" || { echo "Source missing $command; install the new package." >&2; exit 1; }
done
build=${BUILD_DIR:-"$project/build-joker-top4"}
cmake -S "$project" -B "$build" -DCMAKE_BUILD_TYPE=Release -DCFR_BUILD_TOOLS=ON \
  -DCFR_BUILD_DISK_SOLVER=OFF -DCFR_RESIDENT_SQLITE_IMPORT=OFF \
  "-DPOKERLIBRARY_DIR=${POKERLIBRARY_DIR:-$project/../PokerLibrary}"
cmake --build "$build" --target cfr_taiwanese_joker -j "${BUILD_JOBS:-8}"
solver="$build/cfr_taiwanese_joker"
help=$("$solver" help)
for command in export-top4 response-top4; do
  [[ "$help" == *"$command"* ]] || { echo "Executable missing $command." >&2; exit 1; }
done
"$solver" export-top4 "$checkpoint" "$2" --memory-mib "${MEMORY_MIB:-8192}"
for seed in 456 123; do
  "$solver" response-top4 "$2/strategy.bin" "${RESPONSE_HANDS:-500}" "${SELECTION_DEALS:-1000}" "${HOLDOUT_DEALS:-2000}" \
    --eval-seed "$seed" --csv "$2/response-$seed.csv" 2>&1 | tee "$2/response-$seed.txt"
done
echo "Transfer $2; leave the checkpoint on the cluster. No training was performed."
