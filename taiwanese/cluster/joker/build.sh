#!/usr/bin/env bash
set -euo pipefail
project=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
build=${BUILD_DIR:-"$project/build-joker"}
cmake -S "$project" -B "$build" -DCMAKE_BUILD_TYPE=Release \
  -DCFR_BUILD_DISK_SOLVER=OFF -DCFR_RESIDENT_SQLITE_IMPORT=OFF -DCFR_WERROR=ON \
  "-DPOKERLIBRARY_DIR=${POKERLIBRARY_DIR:-$project/../PokerLibrary}"
cmake --build "$build" --target cfr_taiwanese_joker test_taiwanese_joker -j "${BUILD_JOBS:-8}"
ctest --test-dir "$build" -R '^taiwanese_joker' --output-on-failure
"$build/cfr_taiwanese_joker" info
