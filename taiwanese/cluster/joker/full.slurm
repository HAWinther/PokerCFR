#!/usr/bin/env bash
#SBATCH --job-name=taiwanese-joker
#SBATCH --nodes=1
#SBATCH --ntasks=1
#SBATCH --cpus-per-task=128
#SBATCH --mem=32G
#SBATCH --time=24:00:00
#SBATCH --signal=TERM@180
#SBATCH --output=taiwanese-joker-%j.log
# Submit from PokerCFR. Add the cluster's account/partition options to sbatch.
# MODE=new refuses an existing checkpoint; MODE=resume requires one.
set -euo pipefail
cd "${SLURM_SUBMIT_DIR:?Submit from the PokerCFR directory}"
export THREADS=${SLURM_CPUS_PER_TASK:-128}
export TRAIN_SECONDS=${TRAIN_SECONDS:-79200}
checkpoint=${CHECKPOINT:-"$PWD/joker.twres"}
bash taiwanese/cluster/joker/build.sh
if [[ ${RUN_BENCHMARK:-1} == 1 ]]; then
  export THREAD_COUNTS=${THREAD_COUNTS:-"1 32 64 $THREADS"}
  srun --ntasks=1 --cpus-per-task="$THREADS" bash taiwanese/cluster/joker/benchmark.sh "joker-benchmark-${SLURM_JOB_ID}"
fi
srun --ntasks=1 --cpus-per-task="$THREADS" bash taiwanese/cluster/joker/train.sh "${MODE:-new}" "$checkpoint" "${ITERATIONS:-1000000000}"
