# Full-resolution joker solve: one shared-memory node

This package includes PokerCFR and its sibling PokerLibrary. Use a C++20 compiler,
CMake >=3.16, Python 3 for the complete checks, and pthreads. SQLite and MPI are not
required. All training scripts use **7,106,606 exact canonical hands**, with no
buckets or validation-window flags. The resident row array is **5.72 GiB**; reserve
32 GiB for the complete process and keep at least 15 GiB free for atomic checkpoint
replacement and logs. The Slurm example requests one node with 128 CPUs and 32 GiB.

No full solve has been launched. The scripts run only when invoked. Small tests
exercise actual updates/restarts on a one-row fixture; they are not a production
strategy. The current natural-card checkpoint is not a joker starting point.

## Build and benchmark on the cluster

From the extracted `PokerCFR` directory:

```bash
bash taiwanese/cluster/joker/build.sh
THREAD_COUNTS="1 32 64 128" bash taiwanese/cluster/joker/benchmark.sh joker-benchmark
```

The build creates a separate `build-joker` directory, runs the joker checks and
prints `joker_hands 7106606 table_bytes 6140107584`. The benchmark does not train.
Choose the fastest useful thread count from the measured full-deal mixed-game rate;
128 is a starting allocation, not a promise of linear scaling. This is a single-node
threaded solver; there is no multi-node/MPI solve.

## First training stage

Start with one billion iterations and evaluate before choosing a longer stage:

```bash
THREADS=128 bash taiwanese/cluster/joker/train.sh new joker.twres 1000000000
bash taiwanese/cluster/joker/evaluate.sh joker.twres joker-eval-1b-seed456 456
bash taiwanese/cluster/joker/evaluate.sh joker.twres joker-eval-1b-seed123 123
```

Response defaults are **500 hero hands, 1,000 selection deals and 2,000 fresh
holdout deals**, integrating all opponent actions. Keep these settings fixed
when comparing iterations. Positive measured response gain lower-bounds
exploitability; a small value does not certify equilibrium. Do not assume the
natural-card convergence curve applies to the joker game.

Each evaluation writes `config.txt`, `summary.txt` and `response.csv` to a NEW
results directory. Transfer these small reports; the approximately 6 GiB
checkpoint stays on the cluster's filesystem. Evaluation does not train or modify
that checkpoint. Evaluate a completed stage after training has exited.

## Continue the same strategy

```bash
THREADS=128 bash taiwanese/cluster/joker/train.sh resume joker.twres 1000000000
```

The iteration argument is **additional**, not a target total. `new` refuses an
existing checkpoint; `resume` refuses a missing one. Every invocation creates a
unique adjacent `.train.*` log. The native loader validates its checkpoint and
rejects another variant or index identity.

Progress prints every 1,000,000 iterations by default; full checkpoints save every
10,000,000 and at completion or a handled stop signal. Progress and saving have
separate cadences. Environment overrides: `THREADS`, `MEMORY_MIB` (default 8192),
`CHECKPOINT_EVERY`, `PROGRESS_EVERY`, `TRAIN_SECONDS` (optional wall-time limit),
`TRAIN_SEED` (new runs only), `BUILD_DIR`, and `SOLVER`. Set a shorter progress interval
for a slow single-worker run. `OMP_NUM_THREADS` does not configure std::thread workers.

Parallel training inherits the existing coherent-row/stale-policy algorithm. It
is experimental and not serial-equivalent. A parallel checkpoint must resume in
parallel mode. Serial fixture restart is tested byte-for-byte; parallel resume is
checked for valid rows/counters, without claiming identical asynchronous scheduling.

## Optional Slurm submission

Adapt account/partition options to the cluster when submitting:

```bash
MODE=new ITERATIONS=1000000000 sbatch --export=ALL taiwanese/cluster/joker/full.slurm
```

To resume, use `MODE=resume`. `CHECKPOINT` defaults to `joker.twres` under the submit
directory. The template builds/tests, benchmarks, then trains on the allocated node.
It requests 24 hours, limits training itself to 22 hours by default, and asks for
SIGTERM three minutes before the job ends so the native solver can checkpoint.
It does not submit itself or start an evaluation automatically. Reusing the same
checkpoint path resumes on the filesystem where that file is accessible; no shared
cluster storage or checkpoint transfer is assumed.

`RUN_BENCHMARK=0` skips a benchmark already completed on that node. Sampling settings
can be overridden with `RESPONSE_HANDS`, `SELECTION_DEALS`, and `HOLDOUT_DEALS`.

## Export the top four and evaluate the exported strategy

Install the current source package first. The original training package did not include
these commands. Run from its PokerCFR directory:

```bash
bash taiwanese/cluster/joker/export-evaluate.sh /absolute/path/joker.twres export-joker
```

This script builds a separate `build-joker-top4` executable from that exact source,
checks that both commands exist, then exports and evaluates seeds 456 and 123.
It does not train or modify the checkpoint. The export directory must be new.
Default evaluation is 500 hero hands, 1,000 selection deals and 2,000 independent
holdout deals per hero, matching the full-policy evaluation script. The same
`RESPONSE_HANDS`, `SELECTION_DEALS`, `HOLDOUT_DEALS`, `MEMORY_MIB`, `BUILD_DIR`
and `BUILD_JOBS` overrides apply. There is no automatic iteration choice based on gain.

Equivalent commands after building:

```bash
./build-joker-top4/cfr_taiwanese_joker export-top4 joker.twres export-joker
./build-joker-top4/cfr_taiwanese_joker response-top4 export-joker/strategy.bin 500 1000 2000 --eval-seed 456 --csv export-joker/response-456.csv
./build-joker-top4/cfr_taiwanese_joker response-top4 export-joker/strategy.bin 500 1000 2000 --eval-seed 123 --csv export-joker/response-123.csv
```

The full compact file is 56,852,912 bytes (54.22 MiB). Four entries represent
arrangement orbit groups, preserving suit symmetry and interchangeability of the
two jokers. Byte weights retain the original group's mass before normalization.
The manifest reports physical-hand-weighted retained mass and L1 error, and records
the source iteration count and checkpoint digest. The format is
`taiwanese-joker-top4-v1`, magic `TWJTOPv1`; natural-card tools reject it and vice versa.
Boards remain natural-only and jokers use `legal-final-five-v1` rules.

Compact response probes evaluate the exported policy on both seats, with independent
selection and holdout samples; gains remain lower bounds, not certificates. Compare
the compact probe with the full-policy probe at identical settings. At a measured
full-policy gain near 0.07, exporting is useful for checking the compression cost;
it does not establish convergence. The browser trainer supports this format through its Two jokers selector. Install
the binary and manifest in `taiwanese-data/joker/`. Natural and joker formats are
validated separately; switching variants unloads the previous strategy and resets
the running score.
