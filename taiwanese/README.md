# Taiwanese poker: implementation and experiments

Experimental natural-card evaluator, dense suit-canonical index, shared exact-hand tables and MCCFR experiments, built on
PokerLibrary and the existing PokerCFR engine. **There is no full-deck equilibrium, trainer table or joker
implementation yet.** See [PLAN.md](PLAN.md) for the remaining production gates.

## Implemented

- All 105 legal 1/2/4 partitions and 63 cached part indices.
- Configurable row weights, scoop and one/two boards; physical dealing without replacement; natural-card
  evaluation using 42 within-player pairs and a full 105×105 payoff matrix.
- Independent reference scoring from the selected physical cards, including all 60 legal Omaha subsets.
- Packed part-comparison matrix assembly: compare 7×7 / 21×21 / 35×35 parts first, then combine their point
  sums and strict-win/loss flags. The older direct matrix scorer remains as an oracle.
- A dense rank/unrank index for all **6,009,159** suit-equivalent seven-card hands, using a roughly 1.31 MB
  counting table. The four 13-bit suit masks form a sorted multiset; no gigantic physical-hand lookup is needed.
- Physical↔canonical card/set mappings, exact suit-orbit multiplicities and stabiliser action orbits.
  Policy projection averages equivalent actions instead of depending on an arbitrary suit tie-break.
- A queryable baseline against uniformly random legal opponent sets, integrating opponent actions exactly
  per sampled deal and reporting all 105 EVs with per-action Monte Carlo standard errors.
- A finite private-type MCCFR adapter and independent tiny-game LP check.
- A bounded canonical-index-modulo game using the existing MCCFR engine, with uniform physical chance,
  private randomisation over equivalent canonicalisers, saved/resumed training and frozen policy queries.
  Frozen policies average the two seats and project each queried hand's suit-stabiliser orbits.
- Sampled-on-demand scoring for external-sampling CFR, plus a dense-cache comparison mode. Both produce
  byte-identical one-thread checkpoints for the same seed/run length.
- Optional chance-sampled full-mixture regret updates through the same MCCFR solver. All 105 opponent
  sets are integrated out for each sampled deal, while chance/private hands remain sampled. The finite
  normal-form oracle checks regrets and averages, warm-up, discounting and action 104.
- Training diagnostics for actual allocated regret/average array bytes and per-infoset averaging-deal
  counts (with the second seat's constant traversal multiplicity removed).
- Independent response selection and holdout evaluation. Its measured gain is an exploitability **lower
  bound**, not a small-exploitability certificate.
- CLI checkpoint overwrite protection/atomic replacement, full 105-set CSV exports and end-to-end tests.
- A separate full-resolution disk solver with a bounded SQLite heap/cache, no database memory mapping,
  implicit zero rows for unvisited hands, transactional checkpoints and a persisted sampler RNG.
  Its shared CFR updates match the dense solver float for float, including split runs and cache changes.

The bounded experiment groups unrelated canonical IDs by `id % buckets`; this is intentionally a simple
pipeline test, not a recommended poker abstraction. It is capped at 65,536 buckets to prevent accidentally
allocating a full production table. All-hand baseline generation and full-resolution training remain separate work.

The shared exact-hand path is separate from those modulo buckets. It allocates one row per selected
canonical hand ID and shares it across seats; unallocated hands use a fixed uniform policy. A full
6,009,159-row layout is supported behind an explicit memory budget, but full-table resident memory and
full-game convergence have not been validated.

## Build

From the repository root, with PokerLibrary in the adjacent checkout:

```sh
cmake -S . -B build-taiwanese -DCMAKE_BUILD_TYPE=Release -DCFR_WERROR=ON
cmake --build build-taiwanese --target cfr_taiwanese test_taiwanese test_taiwanese_index test_taiwanese_shared run_tests -j 4
ctest --test-dir build-taiwanese --output-on-failure
```

On the current macOS host, installed MacPorts GCC 12 is incompatible with the selected Xcode SDK
(system-header errors). Checked builds use `-DCMAKE_CXX_COMPILER=/usr/bin/clang++` (Apple Clang 16).
This is a host toolchain issue, not a requirement to use Clang elsewhere.

Sanitizer build:

```sh
cmake -S . -B build-taiwanese-sanitize -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
  -DCMAKE_BUILD_TYPE=Debug -DCFR_SANITIZE=ON -DCFR_BUILD_TOOLS=OFF
cmake --build build-taiwanese-sanitize --target test_taiwanese test_taiwanese_index test_taiwanese_shared -j 2
ctest --test-dir build-taiwanese-sanitize -R taiwanese --output-on-failure
```

The CLI regression uses Python's standard library and is enabled when both the tools and a Python 3
interpreter are available. Only the optional independent LP check requires NumPy/SciPy.

## Evaluator and index checks

```sh
build-taiwanese/cfr_taiwanese check 1000
build-taiwanese/cfr_taiwanese index-check
build-taiwanese/cfr_taiwanese stress 10000000 --threads 4
build-taiwanese/cfr_taiwanese benchmark 10000
build-taiwanese/cfr_taiwanese check 100 --boards 1 --weights 2,3,5 --scoop 4
```

`check` checks every part and the entire matrix against slow reference evaluation. `stress` checks one
uniformly selected action pair on every physical deal against direct card construction and brute-force
scoring, plus an optimised matrix cell every 1,024 deals per worker. The 10M stress result does **not** mean
10M fully enumerated 105×105 reference matrices. These are complementary checks with explicitly different
coverage. Worker RNG seeds are `42 + worker * 0x9E3779B97F4A7C15` modulo 2^64; thread count is part of reproducibility.

`index-check` exhaustively round-trips every dense ID and sums its physical suit-orbit multiplicity.
The total must be C(52,7) = **133,784,560**. An independent Burnside calculation checks the canonical count.
Ordinary tests also cover all 24 suit permutations, all 5,040 card orders of a symmetric hand, action/rank
mapping, projection, chance/card removal, scoring variants, invalid inputs and checkpoint paths.

Timing excludes one-time PokerLibrary rank-table initialisation, card sampling and output/checksum work.
The sampled stress timer instead reports the wall time of the full threaded validation workload.

## Baseline and all-set export

```sh
build-taiwanese/cfr_taiwanese baseline 'As Ah 2s 2h 3s 3h Kd' 10000 /tmp/baseline-sets.csv
```

This baseline plays against **uniformly random opponent sets**, not equilibrium play. The console shows
ten estimated best sets; CSV contains all 105 sets, their EVs, standard errors, sample count and canonical ID.
The hero's cards remain fixed and block the opponent/boards. Suit-stabiliser projection is applied per trial
before accumulating moments. Choosing the largest noisy EV is optimistic; per-action errors are not a
confidence bound on the selected maximum or the loss of another set.

## Bounded canonical-hand training and queries

```sh
build-taiwanese/cfr_taiwanese train 10000 /tmp/taiwanese-abstract.mccfr 256
build-taiwanese/cfr_taiwanese train 10000 /tmp/taiwanese-abstract.mccfr 256 --resume
build-taiwanese/cfr_taiwanese train 10000 /tmp/taiwanese-mixture.mccfr 256 --full-mixture --seed 42
build-taiwanese/cfr_taiwanese query /tmp/taiwanese-abstract.mccfr \
  'As Ah 2s 2h 3s 3h Kd' 1000 256 /tmp/frozen-sets.csv
build-taiwanese/cfr_taiwanese response /tmp/taiwanese-abstract.mccfr 100 100 200 256
```

Bucket count must match the checkpoint. Scoring and index/game versions are also part of checkpoint
identity. Training currently uses standard scoring in the CLI; other Rules configurations are available
through the C++ constructor. `--dense` computes a full matrix for each training deal; default external
sampling scores only the set pairs it traverses. This changes cost, not utilities or learning trajectories.
`--full-mixture` changes the regret estimator: it computes a complete matrix and all 105 action EVs
against the opponent's current mixture rather than sampling opponent actions. Both methods alternate
seat updates and sample **two physical deals per iteration**, one per traverser. Private random suit
canonicalisers and physical card removal are unchanged. The optional MCCFR hooks are restricted to the
one-shot two-seat hidden-action model, with a fixed action count. Pruning is rejected on this path.
Warm-up, discount scheduling, shared atomic tables and checkpoint code are reused. Averaging retains the
generic traversal's constant weight of 105 for the second seat, so either update method can resume the
same checkpoint. Floating-point aggregation and action/chance sampling differ; the two methods need
not produce identical strategies. Within either method, dense-cache and on-demand matrix construction
produce byte-identical one-thread checkpoints. `--seed` takes a positive integer (default 42).

The table-byte report covers the allocated regret/average arrays, excluding the index, evaluator tables,
thread scratch, checkpoint buffer and process overhead. Averaging-deal counts are approximate because
strategy sums use float storage; they are not exact per-action regret-update counters. Coverage applies
to the bounded buckets only, not all six million canonical hands.

Checkpoints are first written beside the destination and then renamed. Existing files require explicit
`--resume`. Resuming preserves solver state, but does not promise the same random stream as an unsplit run.

`query` exports every set's frozen-policy frequency and estimated EV against the same frozen symmetric
opponent, with uncertainty and checkpoint/sample metadata. It does not turn the abstract policy into a full-game solution.

`response` samples hero hands physically, then selects a response with private-hand-deterministic training
seeds. Independent conditional holdout deals measure that action's gain over the frozen policy, using common
samples for the comparison. The reported outer-hand standard error includes inner Monte Carlo noise;
the normal 95% margin is approximate. Positive gain lower-bounds exploitability. A small measured gain,
including against this deliberately weak response, does not establish an upper bound or account away abstraction error.

## Independent finite-game LP check

```sh
build-taiwanese/cfr_taiwanese toy 200000 /tmp/taiwanese-normal-form.csv
python3 taiwanese/check_toy_lp.py build-taiwanese/cfr_taiwanese
```

The restricted reference game has two private types per seat and three candidate sets per type: a 9×9
normal form. The Python checker solves independent row/column minimax LPs and compares both update methods' learned
average-policy values. The C++ report enumerates all its finite chance states/actions for exact best responses.
This game is not uniform standard-deck play. Full 105-action paths are tested separately.

## Recorded results — December 12, 2026

Host: local x86_64 macOS; Apple Clang 16; Release (`-O3 -DNDEBUG`), warnings treated as errors.
Timings are local observations, not production-machine scaling estimates.

| Check | Result |
| --- | --- |
| Full dense index round trip | All 6,009,159 IDs passed; physical orbit sum 133,784,560; 1.38 s |
| 1,000-deal every-part / every-matrix check | No mismatch |
| 10M-deal chosen-set brute-force stress | No mismatch; 4 threads; 111.89 s; 9,768 sampled matrix-cell checks; checksum 21,753 |
| Original warmed full matrix | 154.47 µs/deal (31.77 parts + 122.71 assembly) |
| Revised quiet 10,000-deal benchmark | 60.33 µs/deal (27.71 parts + 32.62 assembly); same checksum 3,708,144 |
| 10,000 CFR iterations, 256 buckets, sampled-on-demand | 2.75 s in the comparison run |
| Same run with dense-cache scoring | 3.58 s; checkpoint bytes identical |
| Frozen-policy holdout response after initial 10k dense iterations | Gain 2.1795 ± 0.1551 points (approx. 95%); 100 hero hands, 100 selection / 200 holdout deals each |
| After resuming to 20k iterations | Gain 2.1324 ± 0.1539 points with the same evaluation counts |
| Tiny finite game, 200k iterations | Value −2.999972917; exact exploitability 0.00001578125 points |
| Independent 9×9 LP | Value −3; primal/dual agree |
| Final full CTest run | All four suites passed; legacy CFR/Razz 78.64 s; total 80.72 s |
| Taiwanese C++ tests under ASan + UBSan | Passed, including mappings, canonical training, and response plumbing |
| End-to-end CLI regression | Passed: scoring equivalence, resume/overwrite protection, 105-set CSV and invalid inputs |

The measured response gains above show substantial remaining exploitability. They are **not** progress
towards a certified 0.01-point bound. In particular, index-modulo buckets deliberately discard hand information.

## Full-model solver with bounded memory

On macOS/Linux, SQLite **3.31 or newer** enables the optional `cfr_taiwanese_disk` and
`test_taiwanese_disk` CMake targets. The header-only/dense engine remains independent of SQLite.
CMake reports when the disk backend is unavailable; `-DCFR_BUILD_DISK_SOLVER=OFF` disables it explicitly.

```sh
cmake -S . -B build-taiwanese -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
  -DCMAKE_BUILD_TYPE=Release -DCFR_WERROR=ON
cmake --build build-taiwanese --target cfr_taiwanese_disk test_taiwanese_disk -j 2
mkdir -p strategies
build-taiwanese/cfr_taiwanese_disk train 100000 strategies/new-natural-disk.sqlite3 --memory-mib 64
build-taiwanese/cfr_taiwanese_disk train 100000 strategies/new-natural-disk.sqlite3 --memory-mib 64 --resume
build-taiwanese/cfr_taiwanese_disk verify strategies/new-natural-disk.sqlite3 --memory-mib 8
build-taiwanese/cfr_taiwanese_disk query strategies/new-natural-disk.sqlite3 \
  'As Ah 2s 2h 3s 3h Kd' 1000 --memory-mib 8 --csv /tmp/disk-sets.csv
build-taiwanese/cfr_taiwanese_disk response strategies/new-natural-disk.sqlite3 100 100 200 --memory-mib 64
```

This path addresses **all 6,009,159 canonical hands**, with no hand buckets or restricted training
window. A missing database row is an untouched zero-regret/zero-average row, so its current policy is
uniform, exactly as in a newly allocated dense table. A learned row stores all 105 float regrets and
strategy sums, exact update/averaging counters and an accidental-corruption checksum. No probabilities
or values are quantised beyond the dense solver's existing float storage. Private-hand indexing,
physical-deal sampling, suit-stabiliser projection and the full opponent-mixture EV kernel are reused.
`cfr/SimultaneousUpdate.h` contains the common update kernel used by both storage paths.

`--memory-mib` (8–1,024, default 64) bounds **SQLite's process-wide allocated heap**, including its page
cache. The page-cache target is 75% of that budget to leave room for page headers, statements and
verification. Database memory mapping is disabled and temporary SQL storage uses files. The C++
evaluator/index, fixed row/EV buffers, shared libraries and WAL-index mappings add process overhead;
this is not an OS-enforced total-RSS limit. SQLite's heap accounting and the real process peak are
measured separately. The API owns one bounded SQLite store per process and restores the previous
SQLite hard/soft heap limits on close. Training uses one thread.

Dirty pages spill to the disk WAL instead of accumulating in RAM. A transaction is limited to 20,000
row updates / 10,000 training iterations; the solver automatically checkpoints even if a C++ caller
requests a longer run without explicit saves. CLI `--checkpoint-every` accepts 1–10,000. Successful
checkpoints commit the rows, counters and full RNG state together, then truncate the WAL. Resume first
truncates a recovered WAL, validates all stored rows and restores the RNG. This also bounds the WAL
index outside SQLite's allocated heap. Disk use between checkpoints still depends on modified pages;
the WAL is not a fixed-size file.

Checkpoints use SQLite transactions with `synchronous=FULL`, metadata and per-row FNV-1a checksums, plus
an aggregate checksum/counter check. The checksums detect accidental damage, not malicious tampering.
`verify` runs SQLite's quick integrity check and scans every stored row with bounded memory. Read-only
queries use a consistent transaction snapshot and validate metadata plus the rows they access; they do
not scan every row automatically. Resume performs the complete check before learning. A writer lock
prevents two training processes from interleaving independent sampler states.

Ctrl-C/SIGTERM requests a stop after a complete iteration and saves a checkpoint. A killed process or
failed transaction leaves the last complete checkpoint; uncommitted work is discarded. The persisted
RNG means restarting or changing the memory budget preserves the unsplit one-thread trajectory.
`--seed` is only accepted for a new run. If a long-lived reader prevents WAL truncation, the writer
stops after its committed checkpoint instead of continuing to grow the WAL. Close readers before
resuming. Use queries between training runs, or a separate frozen backup for concurrent analysis.
Copy a database after a clean exit or with SQLite's backup facilities; copying only a live main file
can omit committed WAL data. The zero-byte `.writer-lock` sidecar intentionally remains on disk.

The disk format is separate from the legacy `.mccfr` array format. Existing dense tools/checkpoints
continue to work. The disk CLI currently exposes standard natural-card scoring, without pruning or a
discount schedule; the stored model identity includes rules/index/projection versions. Joker rules,
EV-table exports, a trainer and exploitability certification remain separate work. Full hand coverage
in the model is not evidence of sufficient training visits or an equilibrium.

Tests compare **every regret and average float** against the dense engine, including 105-action and
same-row cases, warm-up, a split run with a changed memory budget, and a database larger than its heap
limit. They also cover a partial-iteration exception, killed-writer recovery, automatic transaction
checkpoints, bad row/metadata checksums, missing rows, read-only access, heap guards and CSV export.

## Shared exact-hand tables and streaming checkpoints

```sh
build-taiwanese/cfr_taiwanese train-shared 10000 /tmp/shared-window.mccfr \
  --rows 65536 --first-id 2000000 --memory-mib 64 --seed 42 --threads 1
build-taiwanese/cfr_taiwanese train-shared 1000 /tmp/shared-window.mccfr \
  --rows 65536 --first-id 2000000 --memory-mib 64 --resume
build-taiwanese/cfr_taiwanese query-shared /tmp/shared-window.mccfr \
  'As Ah 2s 2h 3s 3h Kd' 100 --rows 65536 --first-id 2000000 --memory-mib 64 --csv /tmp/shared-query.csv
build-taiwanese/cfr_taiwanese response-shared /tmp/shared-window.mccfr 100 100 200 \
  --rows 65536 --first-id 2000000 --memory-mib 64
```

`--rows` defaults to 4,096, `--first-id` to zero and `--memory-mib` to 64. Rows correspond **exactly**
to `[first_id, first_id + rows)`; there is no modulo mapping or merging of different private hands.
Outside the window, both training and queries use a fixed uniform 105-set policy. This is a restricted
strategy-space experiment against the full physical deal distribution, not training conditional on a
hand window. It must not be called the full game or used to grade a final trainer strategy.

The CLI and primary C++ `SharedCanonicalSolver(game, max_table_bytes)` constructor require a memory
budget before table allocation; the CLI supplies the default above. Requested dimensions and byte
multiplication are validated before allocation. The guard covers the two atomic-float tables, not
whole-process RSS. All 6,009,159 rows would require **5,047,693,560 bytes** for those tables, before index,
evaluator, checkpoint buffers and process overhead. A full layout needs an explicit larger budget;
its existence is not an instruction to start a production solve on this host. The disk-backed path below
provides the full hand model without allocating these arrays in RAM.

The two seats use the same canonical-hand row. Every traverser snapshots both policies **before** a
write, even if both players have the same canonical ID. It then accumulates its own regret and averages
its own pre-update policy once. No factor of 105 from the artificial sequential tree is applied. Generic
external traversal and the engine's seat-separated best-response trainer are rejected for shared tables;
the independently sampled conditional response tool remains available.

For a symmetric zero-sum game, swapping seats preserves the physical chance law and reverses the
player-0 payoff. Given a particular canonical private hand, either traverser's sample therefore estimates
the same private-hand learning problem. Pooling the two role samples changes update frequency, not the
conditional payoff model. If `v` is the vector of action EVs and `P_h` averages suit-stabiliser action
orbits, the update is `R_h[a] += (P_h v)[a] - sum_b sigma_h[b]*(P_h v)[b]`, followed by
`S_h[a] += sigma_h[a]` after warm-up. Both own/opponent policy snapshots are projected as well. The
projection preserves expected payoff for invariant policies; all actions within one stabiliser orbit
represent the same constrained mixture. Projecting only the final export would leave training
inconsistent. Physical deals are sampled uniformly, retaining canonical orbit multiplicities and card
removal. Same-row opponent policies are read from the pre-update snapshot, without seeing the other set.

One-thread direct normal-form tests check shared regrets, own-policy averaging, warm-up, discounting,
unknown-hand fallback and same-row updates. A symmetric two-private-type/three-action game also has
its exact best-response gap evaluated. A real disjoint-card same-ID fixture exercises all 105 actions
and nontrivial suit stabilisers against ordinary terminal utilities. Parallel updates reuse the engine's
atomic tables and may have stale snapshots or tiny within-orbit float differences; snapshot and frozen
query projection keep the played policy suit-invariant. Parallel execution is not promised to reproduce
a one-thread trajectory or certify convergence.

Shared checkpoints use **MCCFR v2** with an FNV-1a 64-bit checksum over metadata and both tables.
This detects accidental corruption; it is not authentication. All saves/loads use a fixed **64 KiB**
float scratch buffer, avoiding a full-table temporary. A load checks game/window/rules identity,
exact length, counters, finite regrets, nonnegative finite strategy sums and (for v2) the checksum
before modifying tables. It then makes a second streaming pass to install the arrays. Loading requires
an unchanged input file and stopped training; a storage failure during installation is not a rollback
guarantee. Legacy MCCFR v1 files still load, and ordinary `save(path)` keeps the v1 layout; shared CLI
saves request v2. Older binaries cannot read v2. The existing CLI temporary-file/rename protection is
retained. Discount/pruning runtime configuration remains outside the checkpoint, as in the existing
engine; shared CLI uses no pruning or discount schedule.

Regression coverage includes nonzero data at chunk boundaries and the partial final chunk, legacy
round trips, bad checksums, truncation, trailing bytes, invalid floats, wrong layouts, unchanged state
on malformed-file validation failures, memory/overflow guards, overwrite protection, resume and CSV
exports. Queries distinguish learned averages, unvisited rows and hands outside the window, and
include the queried hand's approximate averaging-update count. Visit reports count actual learned canonical-hand rows and group coverage by physical suit
orbit. Counts are estimated from float strategy sums, not independent exact visit counters.

## Full-mixture follow-up — December 12, 2026

Host: Intel Core i7-8850H @ 2.60 GHz, x86_64 macOS, 16 GiB RAM; Apple Clang 16,
`-O3 -DNDEBUG`, C++20, warnings treated as errors. One training thread, 256 modulo buckets,
seed 42 unless specified. These are bounded experiments, with no full-resolution table allocation.
Raw reports, build/method details and a second-seed check are in
[experiments/2026-12-12-full-mixture.json](experiments/2026-12-12-full-mixture.json).

| Update path, 10,000 iterations | Median of three runs | Observed range |
| --- | --- | --- |
| External sampling, on-demand pair scores | 2.350 s | 2.315–2.371 s |
| External sampling, dense matrix cache | 2.979 s | 2.975–3.114 s |
| Full opponent mixture, matrix on demand | 2.145 s | 1.947–2.285 s |

Each iteration samples two physical deals. The timer starts after game/solver construction and includes
training, lazy index/evaluator initialisation on the first deal and checkpoint writing. Full-mixture
training took about 9% less time than the sampled on-demand path by these medians; machine load and
thermal variation limit extrapolation.
This is not a measurement of full-resolution memory locality or multicore scaling.

The two float tables allocate **430,080 bytes** for 512 seat-specific infosets. A separate 10k-iteration
full-mixture process reached **6,656,000 bytes** maximum RSS (macOS `getrusage(RUSAGE_CHILDREN)`,
including checkpointing). All 512 buckets were averaged. After 100k iterations, full-mixture seed 42
had approximately 334 / 391 / 422 / 454 averaging deals at the minimum / median / 95th percentile /
maximum infoset. These counts describe the deliberately coarse buckets, not canonical-hand coverage.

| Frozen policy | Measured response gain, points/deal (approximate 95% margin) |
| --- | --- |
| External sampling, 10k iterations | 2.1795 ± 0.1551 |
| Full mixture, 10k iterations | 2.1286 ± 0.1500 |
| External sampling, 100k iterations | 2.0334 ± 0.1615 |
| Full mixture, 100k iterations | 1.9851 ± 0.1741 |
| Full mixture, independent training seed 43, 100k iterations | 1.9614 ± 0.1701 |

Each evaluation uses 100 physically sampled hero hands, 100 conditional selection deals and 200 fresh
holdout deals per hand. The same evaluation seeds are used across policies; the last row changes the
training seed only. Gains are learned-response lower bounds. Differences between the update methods
are small relative to evaluation uncertainty; these results do not establish a strength advantage.
The roughly two-point response gain means that more training on index-modulo buckets is not the next
production step. Integrating opponent actions does not recover the private-hand information discarded
by that abstraction.

The full-mixture tiny-game value is −2.999983635 with exact exploitability 0.00002823553 points after
200k iterations, agreeing with the independent 9×9 LP value −3. Direct normal-form updates match the
engine's regrets and averages, including warm-up and discounting. Release Taiwanese/CLI tests, both
ASan+UBSan Taiwanese suites, and the legacy CFR/Razz suite pass (legacy suite: 76.59 s). The optional
SciPy check completed despite a warning about the installed NumPy/SciPy version combination.

## Shared-table allocation pilot — December 12, 2026

Same Intel i7-8850H / 16 GiB macOS host and Clang 16 Release build as above, one thread, seed 42.
Three exact-ID windows start at ID 2,000,000. Each run trains 10,000 iterations from uniform, writes a
checked checkpoint, reloads it in a new query process, then resumes it for one iteration in another
process. Tables are zero-initialised, so allocated pages are touched. Temporary pilot checkpoints were
removed after validation; raw commands/reports remain in
[experiments/2026-12-12-shared-table.json](experiments/2026-12-12-shared-table.json).

| Exact hand rows | Table bytes | Peak RSS: train/save | Peak RSS: load/query | Peak RSS: load/resume/save |
| --- | ---: | ---: | ---: | ---: |
| 4,096 | 3,440,640 | 9,814,016 | 9,891,840 | 9,789,440 |
| 65,536 | 55,050,240 | 61,444,096 | 61,472,768 | 61,415,424 |
| 524,288 | 440,401,920 | 446,713,856 | 446,767,104 | 446,787,584 |

RSS is macOS `getrusage(RUSAGE_CHILDREN).ru_maxrss`, measured with a fresh wrapper process for each
stage. The largest checked checkpoint is 440,402,088 bytes; its initial write took 2.20 s, including
close/rename but without an explicit `fsync` durability guarantee. Its complete load/query process
took 2.64 s; load/resume/save took 5.76 s. The extra memory stayed around 6.4 MB instead of adding a
second 220 MB float array during checkpoint I/O.

The largest window averaged about 1,812 hand updates across 1,808 distinct rows after 10k iterations:
1,804 rows had one visit and four had two. It visited 23 of 13,713 allocated orbit-12 classes and 1,785
of 510,575 orbit-24 classes. Most of the allocated hands were never visited. Unknown hands retain the
uniform fallback. No full-game strength or convergence claim follows from this pilot, and its timing
cannot estimate full-game throughput because updates outside the window are skipped.

Release tests all pass: four Taiwanese/CLI suites and the legacy CFR/Razz suite (91.57 s under concurrent
build/test load). Three Taiwanese C++ suites pass ASan+UBSan. The independent shared two-type/three-action
reference has an exact response gap of 0.00279574 points after 200k iterations; it is a separate tiny game.

Before scaling, `vm_stat` showed 425,521 free 4 KiB pages (about 1.62 GiB) and the system already used
9,184.25 MiB of swap. The pilot therefore stopped at 524,288 rows rather than imposing the full 4.70 GiB
table on this active desktop. This is an observed host-headroom limit, not evidence that the full table
cannot fit a fresh 16 GiB machine. Full-allocation RSS, full-resolution random-row throughput,
multicore scaling, long-run visits and solution quality remain unmeasured.

## Conditional chance batches

The disk solver accepts `--batch-size K` (1–256). **The default remains 1.** For a safe experiment,
make a consistent backup of the checkpoint first, enable WAL on the backup, and train that copy:

```sh
sqlite3 strategies/taiwanese-natural-disk.sqlite3 '.backup strategies/conditional-experiment.sqlite3'
sqlite3 strategies/conditional-experiment.sqlite3 'PRAGMA journal_mode=WAL;'
build-taiwanese/cfr_taiwanese_disk train 100000 strategies/conditional-experiment.sqlite3 \
  --resume --batch-size 8 --memory-mib 64 --seconds 60
```

Here `--seconds` is an optional training-time cap (1–86,400 seconds), starting after checkpoint
validation. Startup validation is reported separately as `initialization_seconds`. Training stops at a complete iteration and saves; final I/O can
extend past the deadline. The iteration argument is still an upper limit. A timed stop leaves the latest complete checkpoint intact. Without `--seconds`, iteration-count training
behaves as before. Use new output paths for backups/CSV files; do not overwrite the original checkpoint.

Each traverser samples its seven-card hero hand from the same uniform physical deal law as before.
The first opponent/boards come from that deal; K−1 additional opponent/board worlds are sampled
conditional on the identical hero cards. Physical card removal remains exact. The hero's canonical
card/action map is pinned across the batch, even for hands with a nontrivial suit stabiliser. Both
own and opponent policies remain frozen until the batch's **one** regret update. Its action values are
the arithmetic mean of all K worlds, with the usual stabiliser projection, and its pre-update policy
is averaged once. No factor of K is applied to regrets or strategy sums.

For a fixed hero hand H and policy table, each conditional world has the correct law and the same
expected action-value vector. Thus the batch mean is unbiased for `E[v | H, table]`. Since the hero
marginal is unchanged and K is fixed before sampling outcomes, no new importance weights are needed.
For frozen policies the per-action regret vector is linear in v; averaging independent worlds divides
its conditional covariance by K. This is a conditional variance statement, not a convergence-speed
guarantee. It does not remove variation between hero types or change how rarely a type is revisited.

Extra worlds use a counter-seeded RNG derived from the recorded seed, outer iteration and seat.
They do not consume the original hero-deal stream, so equal iteration counts select exactly the same
hero hands across batch sizes. Batch sizes also share a prefix of conditional worlds. Batch 1 calls
the original update path directly and reproduces its released float/checksum trajectory exactly.
The same helper is used by the dense reference and disk solver. A batch holds only running 105-action
sums and one deal at a time; memory does not grow with K.

**Iterations, hand updates and sampled deals are distinct.** An iteration still makes two hero updates;
with full hand coverage and a stationary K it samples 2K deals. `sampled_deals` records the lifetime
actual draw count, while per-row `updates` and `averaged` count optimiser/strategy-averaging steps.
At the same wall-clock budget a larger K may visit fewer hands despite its cleaner estimates. Also,
a hand's first averaging update records the uniform initial policy, so a single cleaner update alone
does not change that hand's exported average. Judge batching by independent response learning curves
and runtime, not by its variance ratio alone.

The current batch size and sampled-deal count are persisted in **TWSQL2** metadata. New binaries read
legacy TWSQL1 checkpoints as batch 1 with two sampled deals per iteration. Old binaries cannot read
TWSQL2. Row blobs, rules/index identity, float precision and row checksums are unchanged. Resume uses
the saved K unless `--batch-size` is explicitly supplied. Changing it preserves the main sampler state
but intentionally changes future regret estimates and the extra-world work. Exact same-K split runs
and changes in the cache budget reproduce the unsplit dense reference byte for byte.

The default checkpoint interval is `max(1, floor(10000/K))` outer iterations, keeping the usual default
interval near 20,000 sampled deals; an explicit `--checkpoint-every` still accepts 1–10,000. The hard
20,000-row-update transaction bound remains in force. Conditional batching introduces no pruning or
new discount schedule.

Two measurement options support controlled experiments:

```sh
build-taiwanese/cfr_taiwanese_disk variance strategies/conditional-experiment.sqlite3 \
  'As Ah 2s 2h 3s 3h Kd' 1000 --batch-size 8 --memory-mib 64
build-taiwanese/cfr_taiwanese_disk response strategies/conditional-experiment.sqlite3 \
  500 100 200 --memory-mib 64 --csv /tmp/conditional-response.csv
```

`variance` holds the hero and both average policies fixed. It reports mean per-action variance of the centred
regret estimator for individual worlds and for K-world means, using the same underlying worlds.
It also reports their identical grand means up to rounding. This isolates conditional noise reduction;
it is not a poker-strength benchmark. `response --csv` records each hero's selected response, holdout
EV, frozen-policy EV and gain. Runs with the same sample settings use identical hero/holdout worlds,
so CSV rows can be paired by index and canonical ID. A paired difference remains a measured-response
comparison, not a small-exploitability certificate; parameter selection requires independent validation.

Tests cover ordinary and symmetric hero action alignment, card removal for both seats, direct terminal
EV averages, 105-action dense/disk bit equality, batch 1's historical fingerprint, exact RNG resume,
matched hero visit counts, legacy metadata upgrade, sampler changes, sample counters and timed stops.

## Experimental read-only policy views

Query/response commands accept `--policy average|current|updated-average`. **`average` remains the
default**, preserving the original evaluation and certification target. These options do not modify
training, stored regrets/averages, sampler state or the checkpoint. CSV exports identify the policy
view and checkpoint digest; response observations also record iteration and evaluation seed.

`current` evaluates the present regret-matching policy; it may cycle and is not a replacement for
CFR's average-strategy guarantee. `updated-average` is a finite-run diagnostic for the averaging startup.
For a hand with n averaged visits, the stored sum is `S = sigma_1 + ... + sigma_n`, and zero initial
regrets give uniform `sigma_1`. Its current policy is `sigma_(n+1)`. The view normalises
`S - uniform + sigma_(n+1)`, the local average including the latest rather than the initial strategy.
It requires the native zero-start provenance and zero warm-up; nonzero warm-up is rejected. Unvisited
hands stay uniform. Tiny roundoff negatives are clipped before normalising, and suit projection still
applies. In exact arithmetic this differs from the original average by at most `2/n` in L1 per visited
hand; that is a per-hand endpoint bound, not a full-game exploitability certificate. The views become
close as visits grow, but can differ substantially after only one or two updates.

```sh
build-taiwanese/cfr_taiwanese_disk response strategies/taiwanese-natural-disk.sqlite3 \
  500 100 200 --memory-mib 64 --policy updated-average --eval-seed 456 --csv /tmp/updated-response.csv
build-taiwanese/cfr_taiwanese_disk query strategies/taiwanese-natural-disk.sqlite3 \
  'As Ah 2s 2h 3s 3h Kd' 1000 --memory-mib 64 --policy updated-average
```

## Conditional-sampling and averaging experiment — December 12, 2026

The input was the unchanged 1.21M-iteration checkpoint. An experiment-only copy was compacted with
SQLite VACUUM; its record checksums/counters remained identical. Three APFS clones then received
60 seconds of learning time apiece at a 64 MiB SQLite limit. Startup validation was excluded and final
checkpoint I/O was included in the reported learning time. The initial trial accidentally charged cold
validation to the budget and did **zero** updates; it was discarded. Cold validation of the fragmented
copy took minutes, so the corrected experiment used compacted copies. Cache/desktop conditions were
not controlled tightly enough to claim a general compaction speedup. No maintenance touched the original.

| Conditional worlds K | New hand updates | Extra sampled deals | Learning + final save | Peak RSS |
| --- | ---: | ---: | ---: | ---: |
| 1 | 186,212 | 186,212 | 61.56 s | 63.3 MB |
| 8 | 52,500 | 420,000 | 60.10 s | 63.0 MB |
| 32 | 19,840 | 634,880 | 60.07 s | 62.8 MB |

On a fixed hero with frozen average policies, measured centred regret-estimator variance ratios were
**0.1264** for K=8 and **0.03281** for K=32, close to `1/K`. Grand-mean differences were below 2e-14.
This validates conditional noise reduction. It does not establish faster global learning.

For the standard averaged profile, a common 500-hand response probe measured gains of 2.33098 before
training, 2.32728 after K=1, 2.33041 after K=8 and 2.33109 after K=32. Paired K=8 minus K=1 was
**+0.00312 ± 0.00300** points/deal; K=32 minus K=1 was **+0.00381 ± 0.00335** (approximate 95% margins,
without multiple-comparison adjustment). Larger K did not demonstrate better quality per minute in this
short test; the default stays 1. The main checkpoint advanced outside the experiment during the overall
work, so these desktop timing observations may include competing I/O and are not a quiet-host causal
benchmark. Batching spends fewer optimiser updates revisiting rare hand types,
and a first averaging visit still records the initial uniform policy. The short horizon and single
training continuation do not establish which K is best later in training.

A read-only check on the same **untrained-further 1.21M checkpoint** exposed the averaging startup effect:

| Evaluation seed / view | Measured response gain (points/deal) |
| --- | ---: |
| 123 / standard average | 2.33098 |
| 123 / current policy (diagnostic) | 2.16802 |
| 123 / updated average | 2.17497 |
| 456 / standard average | 2.25335 |
| 456 / updated average | 2.11827 |

The updated-average paired difference was **−0.15601 ± 0.02910** on the exploratory seed 123 probe and
**−0.13508 ± 0.02512** on 500 new hero hands/holdouts with seed 456. Each probe used 100 selection and
200 independent holdout deals per hero. The second seed confirms an improvement in this *measured
response metric*. It is still a learned-response lower bound, about two points/deal, not evidence of
near-equilibrium play. No training table or production default changed to obtain these view results.
Further learning curves and stronger independent responses are required.

All seven release suites passed (98.77 s, including legacy CFR/Razz 84.53 s); the four Taiwanese C++
suites passed ASan+UBSan. Follow-up tests cover policy endpoint arithmetic, zero-warm-up guards,
correlated private-type convergence, and profile/seed metadata. Raw outputs, paired CSVs and provenance
are in [experiments/2026-12-12-conditional.json](experiments/2026-12-12-conditional.json) and its companion
[CSV/diagnostic folder](experiments/2026-12-12-conditional/).

The comparisons use an isolated 1,210,000-iteration snapshot. The main checkpoint advanced externally
during this work and was never written by the experiment. Two separate experimental
checkpoints are retained: `strategies/taiwanese-compact-1210000.sqlite3` (identical policy, compacted layout)
and `strategies/taiwanese-control-1303106.sqlite3` (the batch-1 control after the timed continuation).
The K=8/K=32 trials remain experimental copies under `/private/tmp/taiwanese-batch/experiment-v2/`.

## Full-model bounded-memory results — December 12, 2026

Host: the same Intel i7-8850H / 16 GiB macOS desktop; Apple Clang 16 Release (`-O3 -DNDEBUG`, warnings
as errors), MacPorts SQLite 3.54.1, one training thread. All these runs address the complete six-million-
hand model; there is no restricted ID window. Raw commands, output and process-memory measurements are
in [experiments/2026-12-12-disk-solver.json](experiments/2026-12-12-disk-solver.json).

| Workload | SQLite heap budget | Peak process RAM (RSS) | Wall time |
| --- | ---: | ---: | ---: |
| Train 50,000 iterations / 100,000 hand updates | 8 MiB | 14,557,184 bytes (13.9 MiB) | 14.94 s |
| Same training/deals at larger cache budget | 64 MiB | 63,295,488 bytes (60.4 MiB) | 13.88 s |
| Train 200,000 full-model iterations | 64 MiB | 63,721,472 bytes (60.8 MiB) | 90.11 s |
| Resume that checkpoint for 10,000 more | 64 MiB | 62,959,616 bytes (60.0 MiB) | 8.84 s |
| Verify the resulting 480.9 MB database | 8 MiB | 8,556,544 bytes (8.2 MiB) | 1.98 s |
| Verify the same database at larger budget | 256 MiB | 222,736,384 bytes (212.4 MiB) | 2.09 s |

RSS covers the complete child solver process, not just SQLite. The 8/64 MiB 50k runs have identical
aggregate stored-row checksums, counters and database sizes. C++ regression tests separately compare
every regret/average float byte against the dense engine, including changed-budget resume. SQLite's
largest measured allocated heap was about 55.1 MB during the 64 MiB training run and 219.9 MB during
the 256 MiB verification. The cache remains bounded as the database grows beyond it.

At this pilot stage, **`strategies/taiwanese-natural-disk.sqlite3`** was saved at **210,000 iterations**,
420,000 hand updates and 405,240 learned canonical rows (about 6.74% of all classes). Its main file is
480,907,264 bytes; the WAL is truncated after completed checkpoints. The binary is built locally at
`build-taiwanese/cfr_taiwanese_disk`. From the repository root, continue with:

```sh
build-taiwanese/cfr_taiwanese_disk train 100000 strategies/taiwanese-natural-disk.sqlite3 --resume --memory-mib 64
```

This is an initial full-model training checkpoint, **not a converged solution**. Most canonical hands
remain unvisited, and most visited hands have few updates. The independent response check still gains
**2.2800 ± 0.1480 points/deal** (approximate 95% margin; 100 hero hands, 100 selection / 200 holdout deals).
It is a measured exploitability lower bound and does not meet the 0.01-point target. Timings include
checkpoint I/O and desktop load, and slow as the database grows: these short runs do not establish
production convergence cost or mature-database throughput. Disk use will continue to grow with learned
rows; storing the complete model also requires SQLite page/index overhead beyond raw float values.

The full seven-suite release CTest run passed, including legacy CFR/Razz (75.28 s). Final disk tests
also pass after the heap/WAL guards. All four Taiwanese C++ suites pass ASan+UBSan. The memory obstacle
on this active desktop is resolved by the disk backend; training quality and long-run I/O remain open.

## Follow-up after one million additional iterations

At this stage the user-run checkpoint contained **1,210,000 total iterations**, 2,420,000 hand updates and
**1,978,913 visited canonical hands** (32.93% of classes). Complete stored-row/metadata verification
passes with an 8 MiB SQLite heap limit. The checkpoint path was
`strategies/taiwanese-natural-disk.sqlite3`; this and the earlier 210k measurements describe historical
stages. The newer main checkpoint is described below. Raw counts and evaluation settings are in
[experiments/2026-12-12-disk-1210000.json](experiments/2026-12-12-disk-1210000.json).

| Updates to a canonical hand | Number of classes |
| --- | ---: |
| None | 4,030,246 |
| One | 1,595,926 |
| Two | 330,790 |
| Three to four | 51,739 |
| Five to nine | 458 |
| Ten or more | 0 |

The most visited hand has only seven updates; visited hands average 1.223 updates each. Class coverage
is not physical-probability coverage, since suit-orbit multiplicities differ.

With the same 100 hero hands and 100 selection / 200 holdout deals as before, the independent response
gains **2.2736 ± 0.1483 points/deal** (approximate 95% margin), versus 2.2800 ± 0.1480 at 210k iterations.
This does not show a clear improvement. It remains a weak learned-response lower bound, not a full-game
exploitability estimate or certificate. One sampled deal per update still leaves extremely noisy action
values for almost every hand. The next useful gate is to reduce per-hand sampling noise and measure a
response learning curve, including update and I/O cost, before committing a very long run. No reliable
convergence-time estimate follows from this checkpoint. The user's elapsed training time was not captured.

## Newer main checkpoint observed during the experiment

The main checkpoint advanced outside the experiment to **10,513,429 iterations**, 21,026,858 updates
and 5,755,794 visited classes (**95.78%** of canonical classes). Visited classes average about 3.65
updates each. Its main database is 6,828,986,368 bytes. The conditional-batch comparisons above still
refer strictly to the isolated 1.21M snapshot. No experiment wrote to the advanced main checkpoint.

A matched read-only 100-hand check (100 selection / 200 holdout deals, seed 123) gives:

| Checkpoint / view | Measured response gain |
| --- | ---: |
| 1.21M / standard average, same first 100 hero hands | 2.27361 |
| 10.513M / standard average | 1.89925 |
| 10.513M / updated average | 1.67267 |

The later standard average improves this paired response metric by **0.37436 ± 0.06594** points/deal
relative to 1.21M. The updated-average view is lower by another **0.22658 ± 0.04059** on the same 100
hero hands (approximate 95% paired margins). This is a useful progress check and an experimental
policy-view comparison, not an exploitability upper bound or a convergence certificate. Metadata and
all accessed rows passed their checksums; a complete rescan of the advanced 6.8 GB database was not
performed in this follow-up. Raw observations are included in the conditional experiment artifact.

## Next work

1. Use the bounded-memory full-model solver for explicitly sized learning-curve runs and independent
   seeds. It now runs on this desktop without allocating the 5 GB table in RAM. Retain the dense/reference
   paths for validation and compare exact resumed trajectories when changing the storage/update code.
2. Keep the baseline sampler as default; fixed conditional batches reduced variance but did not help
   the short per-minute response comparison. Investigate the averaging startup with the read-only
   updated-average view and additional independent probes. Measure longer learning/visit/orbit curves
   and mature-database I/O before choosing a long-run estimator or changing the default profile.
3. Budget all-hand baseline generation, full training, exploitability upper-bound work and the frozen
   all-hand EV export separately. On-demand baseline/query tools do not fill the six-million-hand table.
4. Build the trainer only after suitable frozen strategy/EV data exist. Jokers need their own rules and
   independent evaluator gates.

## Experimental resident cluster training

For a large shared-memory node, the resident pilot removes SQLite from the training loop
and supports 1-128 workers with coherent row snapshots. It imports existing disk training
and has an exact serial continuation reference; asynchronous multiworker learning needs
full-model validation on the target hardware. See [CLUSTER.md](CLUSTER.md) for build,
import, scaling scripts, checkpoint semantics and current validation boundaries.

## Two-joker native variant

See [JOKERS.md](JOKERS.md) for the confirmed rules, evaluator validation, benchmark
results and the `cfr_taiwanese_joker` tool. Jokers are private-only and optimize within
each chosen legal final five. The native variant has separate indexing/checkpoint
identity and reuses the resident CFR backend. No joker training has been started;
the deployed browser strategy remains the natural-card version.

## Detailed implementation guide

[Building the Taiwanese Poker Solver](SOLVER_IMPLEMENTATION_GUIDE.md) documents the
algorithms, evaluator/index optimizations, update semantics, storage and restart work,
parallelism, measurement pitfalls, browser compression, and joker extension. A
[typeset PDF](guide/Taiwanese_Solver_Implementation_Guide.pdf), reproducible figures,
and numeric provenance accompany the editable source.
