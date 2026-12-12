#!/usr/bin/env bash
# Apply the verified source update first, then invoke this script from any directory.
set -euo pipefail
project_root=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
cd "$project_root"
iterations=${1:-10000000}
checkpoint=${2:-fresh.twres}
if (( $# > 0 )); then shift; fi
if (( $# > 0 )); then shift; fi
threads=${THREADS:-128}
if ! grep -q 'train-new' tools/cfr_taiwanese_resident.cpp; then
  echo "Fresh-start source update is missing. Stopping before building or running." >&2
  exit 1
fi
cmake -S "$project_root" -B "$project_root/build-cluster" \
  -DCMAKE_BUILD_TYPE=Release -DCFR_BUILD_TOOLS=ON \
  -DCFR_BUILD_DISK_SOLVER=OFF -DCFR_RESIDENT_SQLITE_IMPORT=OFF
cmake --build "$project_root/build-cluster" --target cfr_taiwanese_resident --clean-first -j "${BUILD_JOBS:-8}"
solver="$project_root/build-cluster/cfr_taiwanese_resident"
help_output=$("$solver" help)
if [[ "$help_output" != *train-new* ]]; then
  echo "Built executable lacks train-new. Stopping; no old command will be run." >&2
  exit 1
fi
exec "$solver" train-new "$iterations" "$checkpoint" \
  --parallel --threads "$threads" --checkpoint-every "$iterations" "$@"
