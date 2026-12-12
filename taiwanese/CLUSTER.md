# Resident cluster pilot

The experimental resident path starts fresh or resumes native binary checkpoints, and
runs coherent-row asynchronous training with 1-128 workers. SQLite is not a dependency
of the native tool. Legacy SQLite import is an explicit optional build feature. It reuses the existing chance, evaluator, suit-projection and update kernel.
The original disk CLI and its checkpoints remain available.

This is a **single shared-memory node** implementation. If 128 cores / 512 GB describes
several nodes, use the resources available on one node for this pilot. There is no MPI
training implementation yet. The Slurm file is an example, not a submitted job.

## Build on the node

Put PokerCFR and PokerLibrary next to each other, as in the source ZIP. Use a C++20
compiler, CMake >=3.16 and pthreads. No SQLite installation is needed.
Alternatively set `-DPOKERLIBRARY_DIR=/path/to/PokerLibrary`.

```bash
cd PokerCFR
cmake -S . -B build-cluster -DCMAKE_BUILD_TYPE=Release \
  -DCFR_BUILD_DISK_SOLVER=OFF -DCFR_RESIDENT_SQLITE_IMPORT=OFF
cmake --build build-cluster --target cfr_taiwanese_resident test_taiwanese_native -j 8
ctest --test-dir build-cluster -R '^taiwanese_native.*tests$' --output-on-failure
```

The executable defaults to **all 6,009,159 canonical hands**, not a validation window.
The two float strategy tables are 4.701 GiB. This first resident implementation keeps
per-row counters/checksums as well: **5,191,913,376 bytes (4.835 GiB)** for its row array.
Index/evaluator data, locks, worker scratch, input buffers and runtime are additional.
`--memory-mib 8192` limits row allocation, not whole-process RSS. The example requests
32 GiB from Slurm pending an actual full-model process-memory measurement.

## Start fresh without an import

When preserving the old training would cost more than retraining, initialise directly in
RAM. No input checkpoint or SQLite scan is needed. The output must be a new filename.

```bash
./build-cluster/cfr_taiwanese_resident train-new 10000000 fresh.twres \
  --parallel --threads 128 --seed 42 --checkpoint-every 10000000
```

The row allocation still needs about 4.835 GiB plus overhead. This example saves once at
the end (or on a handled stop signal). For subsequent continuation use `train`, not
`train-new`. Existing checkpoints are not overwritten by `train-new`.

## Fast native restart (fast-load-v2)

Existing `.twres` files remain compatible. Native loading uses roughly 14 MiB blocks
rather than two stream reads per row. It validates every row checksum, every finite
float, row ordering, file length, counters and aggregate digest in **one** parallel pass.
It no longer repeats that verification during construction or in the `verify` command.
Validation uses up to 32 threads by default; `--load-threads N` selects 1-128 threads.
Progress separates allocation, reading and validation with elapsed times.

On a 218 MiB synthetic checkpoint with 262,144 stored rows, three warm-file local trials
had median startup times of 1.1403 s for the old loader, 0.9211 s for the new one-thread
loader, and 0.5061 s for the new 12-thread loader. All produced the same digest/counters;
unit tests also compare every row byte and exact serial continuation. These are local
warm-file results, not a full-size/cold-cache or cluster timing guarantee. A separate
SQLite-free public CLI load took 0.566 s with allocation/read/validation visible.

The originally reported 30+ minute stall was the old SQLite import. Optional legacy
imports now copy a consistent database snapshot into RAM in page order, release the
source read transaction, then run SQLite integrity and row checks against RAM. This
avoids repeatedly visiting fragmented disk pages. It uses additional RAM, up to a SQLite
heap budget equal to `--memory-mib` (capped at 64 GiB), on top of resident rows. Use
`--sqlite-stream` to retain the smaller-memory disk scan. The warm-file synthetic SQLite
trial was slower with RAM snapshotting (1.731 s versus 1.368 s), so no universal SQLite
speedup is claimed. Native restart does not use either SQLite path.

For an existing checkout, `bash install_fast_startup.sh` forces a clean native-only build
and checks `version` returns `cfr_taiwanese_resident fast-load-v2 native-only`. It never
opens or changes checkpoints. Resume normally with `train`; do not re-import the old DB.

## Optional legacy import

This section is unnecessary for `.twres` restart. Only for an old `.sqlite3` file, install
SQLite >=3.31 development files and build with `-DCFR_RESIDENT_SQLITE_IMPORT=ON`.
The native-only build rejects the `import` command with an explanatory error.


Let the current local run finish. Transfer its completed checkpoint and use a stable
source copy. Do not copy an actively changing SQLite file with ordinary `cp`; its WAL
can hold committed state. Import uses a read-only transaction and validates all rows,
but a long reader on an active source can interfere with that trainer's WAL truncation.

```bash
./build-cluster/cfr_taiwanese_resident import \
  /path/to/taiwanese-natural-disk.sqlite3 \
  /path/to/baseline.twres --memory-mib 8192

./build-cluster/cfr_taiwanese_resident verify \
  /path/to/baseline.twres --memory-mib 8192
```

The destination must be new. Imported regrets, averages, row counters, global counters,
seed and serial MT state are preserved; no training-table writes are made to the source.
The pilot currently requires stored batch size 1. It reads legacy TWSQL1 and TWSQL2
through the existing disk decoder. Import/load verifies the complete snapshot.

## Compare worker counts

```bash
bash taiwanese/cluster/pilot.sh \
  /path/to/baseline.twres /path/to/new-pilot-results 1000000
```

This runs each worker count sequentially, using a disposable copy of the same baseline
and the same number of additional outer iterations. Each outer iteration has two hero
updates in the full model. Every trial uses the same parallel sampling mode, including
the one-worker control. Logs separate compute from checkpoint time; Linux `/usr/bin/time
-v` records peak RSS and CPU usage. Frozen response probes and per-hero CSVs use the same
seed so paired comparisons can be made. Trials do not retain their trained checkpoints.
For learning curves retain selected trial checkpoints separately after choosing a mode.

Useful overrides:

```bash
THREAD_COUNTS="1 8 32 128" RESPONSE_HANDS=500 \
  bash taiwanese/cluster/pilot.sh /path/to/baseline.twres /path/to/new-results 1000000
```

The response evaluator is currently serial. It runs after training, outside the reported
compute time. Use `RUN_EVALUATION=0` only for throughput-only trials; speed alone does not
establish faster learning. The script uses `$TMPDIR` when available and needs enough
scratch for a trial checkpoint plus its replacement during saving (roughly 10 GiB once
most rows are visited). Keep the baseline and results on persistent storage.

Example Slurm submission, **only if one node can provide 128 allocated CPUs**:

```bash
sbatch --export=ALL,BASELINE=/absolute/path/baseline.twres,RESULTS=/absolute/path/new-results \
  taiwanese/cluster/pilot.slurm
```

Adapt account, partition, time, memory and CPU allocation for your cluster. Check whether
128 CPUs means physical cores or SMT threads. Affinity/NUMA placement is not tuned by the
example; record topology and benchmark placement before selecting production settings.

## Continue one experimental run

Preserve the baseline and train another copy:

```bash
cp /path/to/baseline.twres /path/to/trained.twres
./build-cluster/cfr_taiwanese_resident train 10000000 /path/to/trained.twres \
  --parallel --threads 32 --memory-mib 8192 --checkpoint-every 1000000
```

The count is **additional** iterations. `--seconds N` limits compute time after loading;
loading and the final save can extend wall time. SIGINT/SIGTERM request stopping after
complete iterations and a final checkpoint. Allow scheduler grace time for a full save.
Checkpoints pause/join all workers, write checksummed state to a unique temporary file,
fsync, rename and fsync the parent directory. CLI writer locks exclude competing trainers
on the same destination. Filesystem lock/rename/durability semantics must be checked on
the target filesystem; prefer node-local scratch with completed-file transfer.

```bash
./build-cluster/cfr_taiwanese_resident response /path/to/trained.twres \
  500 100 200 --eval-seed 123 --csv /path/to/new-response.csv
```

`--policy average|current|updated-average` matches the disk views; average is the default.
Updated-average rejects nonzero warmup. Native files are a separate versioned, checksummed
binary format with byte-order validation, not interchangeable with generic MCCFR files.

## Algorithm and restart contract

Serial mode retains the imported MT stream and exactly matches the disk reference in
same-build tests. Compiler/standard-library changes can change future shuffle/sampling
implementations; transferring learned tables does not promise cross-toolchain bitwise
trajectories. Serial checkpoints preserve MT state and split-run equivalence.

Experimental parallel mode snapshots complete regret rows under striped mutexes,
normalises that exact local copy, and commits complete row updates under the same locks.
Same-ID own/opponent snapshots are reused. Computation happens without holding a row
lock. Another worker can update a row before a sampled update commits: policies can be
stale. This is explicitly a different update schedule, not serial-equivalent CFR.

Parallel chance streams are seeded from saved seed, global iteration and seat, using the
existing counter hash. No worker RNG state is needed between iterations. All assigned
iterations finish before saving; continuation starts at the next unused global index.
One-worker parallel restart is byte-identical in tests. With several workers, scheduling
and float addition order are nondeterministic; restart preserves learned tables and
sampling position, but does not promise the same future table bytes as uninterrupted
training. Parallel provenance is stored and switching back to serial MT is rejected.

Suit projection, physical chance probabilities, blockers, own-policy averaging, warmup
and batch-1 action values are retained. The small-game response test is a correctness
smoke check, not a convergence theorem for asynchronous training. Grade the full-model
candidate on response improvement per wall-clock time and independent training seeds.

## Local verification, December 12, 2026

- All eight existing/initial resident Release suites passed (91.08 s), followed by the
  new resident CLI suite (2.86 s). Clang 16 Release builds use warnings as errors.
- Import plus 73/59-iteration split continuation matches every disk row byte, metadata,
  counters and MT state on small games (including same-row 105 actions) and real-card
  validation-window fixtures. The original source is unchanged by the public CLI tests.
- One-worker parallel split/reload continuation matches bytes and sampler provenance.
- Eight-worker tests force all updates onto one row, check live snapshot normalisation,
  retain every update, and pass an exact asymmetric three-action zero-sum response gate.
- Full resident verification, payload corruption, sampler-mode guards, timed stop,
  response CSV and allocation/game identity guards are covered.
- Resident ASan+UBSan passed (2.37 s); ThreadSanitizer passed (4.66 s).
- The public import/train/verify/response path was exercised on small real-card windows.
  No full resident allocation, Linux build, NUMA tuning or 128-core scaling result has
  been measured yet. Local GCC 15 validation was blocked by its macOS SDK/header setup;
  Clang validation passed. Build and test on the cluster before production training.

The design alternatives and remaining acceptance gates are in [PARALLEL_PLAN.md](PARALLEL_PLAN.md).

## Evaluate trained checkpoints on the cluster

No checkpoint transfer is needed. Run:

```bash
bash taiwanese/cluster/evaluate.sh restart.twres results-110m
```

The script loads and verifies the native checkpoint once, evaluates 500 sampled hero
hands (100 selection and 200 independent holdout deals each), and writes `summary.txt`,
`response.csv` and `config.txt`. Transfer only that small results folder. The CSV includes
iterations, evaluation seed and table digest. Lower measured response gain is better,
but this is a response lower bound, not an exploitability upper bound or proof of solving.

Keep settings identical across checkpoints. An independent probe is:

```bash
EVAL_SEED=456 bash taiwanese/cluster/evaluate.sh restart.twres results-110m-seed456
```

`POLICY=updated-average` selects the experimental view instead of the default average.
The frozen evaluator is currently serial; the worker option controls parallel loading,
not Monte Carlo evaluation. Results directories must be new to preserve earlier results.
