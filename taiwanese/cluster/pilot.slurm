#!/usr/bin/env bash
#SBATCH --job-name=taiwanese-pilot
#SBATCH --nodes=1
#SBATCH --ntasks=1
#SBATCH --cpus-per-task=128
#SBATCH --mem=32G
#SBATCH --time=02:00:00
#SBATCH --output=taiwanese-pilot-%j.log
# Example only: adapt account, partition, wall time and physical-core allocation.
set -euo pipefail
: "${BASELINE:?Set BASELINE to a completed resident checkpoint}"
: "${RESULTS:?Set RESULTS to a new persistent results directory}"
cd "${SLURM_SUBMIT_DIR:?Submit from the PokerCFR repository root}"
cmake -S . -B build-cluster -DCMAKE_BUILD_TYPE=Release -DCFR_WERROR=OFF -DCFR_BUILD_DISK_SOLVER=OFF -DCFR_RESIDENT_SQLITE_IMPORT=OFF
cmake --build build-cluster --target cfr_taiwanese_resident test_taiwanese_native -j 8
ctest --test-dir build-cluster -R '^taiwanese_native.*tests$' --output-on-failure
# Threads are std::thread; OMP_NUM_THREADS does not configure this solver.
# srun keeps workers inside this job's allocated CPU set. NUMA policy is measured later.
srun --ntasks=1 --cpus-per-task=128 bash taiwanese/cluster/pilot.sh "$BASELINE" "$RESULTS" "${ITERATIONS:-1000000}"
