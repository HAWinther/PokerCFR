#!/usr/bin/env bash
# Upgrade the executable only. Existing checkpoints are never opened or modified.
set -euo pipefail
project_root=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
cd "$project_root"
cmake -S "$project_root" -B "$project_root/build-cluster" \
  -DCMAKE_BUILD_TYPE=Release -DCFR_BUILD_TOOLS=ON \
  -DCFR_BUILD_DISK_SOLVER=OFF -DCFR_RESIDENT_SQLITE_IMPORT=OFF
# Force compilation even if extracted ZIP timestamps precede old object files.
cmake --build "$project_root/build-cluster" --target cfr_taiwanese_resident --clean-first -j "${BUILD_JOBS:-8}"
version=$("$project_root/build-cluster/cfr_taiwanese_resident" version)
if [[ "$version" != "cfr_taiwanese_resident fast-load-v2 native-only" ]]; then
  echo "Upgrade verification failed; stopping." >&2
  exit 1
fi
printf '%s\n' "$version" "Upgrade verified. Existing .twres checkpoints can be resumed with train."
