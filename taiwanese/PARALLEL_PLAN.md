# Taiwanese full-resolution cluster training

Investigation: 2026-12-12. Target supplied by user: 128 cores, 512 GB RAM.
Node topology and scheduler are still to be confirmed. No cluster job has been launched.

## Findings from the current implementation

- `cfr/MCCFR.h::iterate_full_mixture` already accepts multiple threads and uses atomic
  float additions. `SharedCanonicalSolver` can allocate all 6,009,159 exact-hand rows.
- The two 105-action float tables occupy exactly 5,047,693,560 bytes (4.701 GiB).
  Counters, synchronisation, index/evaluator data, workers and checkpoint state are additional.
  A whole-process reservation must be measured; 16-32 GiB is an initial pilot request,
  not a measured peak. Duplicating both tables for a frozen snapshot adds another 4.701 GiB.
- `tools/taiwanese_shared_cli.h` currently caps threads at 64, defaults to only 4096 rows,
  and saves only after the complete requested training call. It is not a production
  replacement for the disk CLI simply by changing a flag.
- The SQLite solver is single-threaded and retains the original MT state for exact restart.
  The dense checkpoint format is different: it has neither the disk per-row counters nor
  saved worker RNG states. Its worker RNG is reseeded at each training call from the
  seed, current iteration and thread index. Splitting runs changes the trajectory.
- `regret_matching` in the generic engine reads positive regrets to compute a total,
  then reloads those regrets to normalise. Concurrent writes can make these reads
  inconsistent, including a vector whose entries do not sum to one. Atomic float storage
  prevents a C++ data race but does not provide a coherent policy snapshot. A single-pass
  local copy fixes the double-read normalisation issue, but does not by itself guarantee
  that the entire row came from one completed update.
- Suit projection remains necessary. Physical chance sampling, hero blockers and the
  shared-seat update weights must remain unchanged.

## Recommended first target: one shared-memory node

Reuse the existing engine and evaluator, with a dedicated full-resolution resident backend
and explicit parallel modes. Keep the original SQLite checkpoint and serial CLI available.
Do not run SQLite as the shared training store and do not merge independently trained
regret tables as if they were one serial trajectory.

1. **Resident serial reference and import.** Stream a stable, validated SQLite snapshot
   into resident regret/sum arrays, retaining iteration, warmup, row update/averaging
   counters, game/index/projection identity and sampler provenance. Unvisited rows remain
   zero. Preserve the original MT stream for the serial continuation reference. Compare
   every table float and counter, sampled policies and query EVs. Verify a short resident
   serial continuation against disk byte for byte. Retain the source file unmodified.
2. **Correct parallel snapshots.** Read each policy into a private local array and
   normalise that exact copy. Add row synchronisation to get a coherent regret snapshot
   and to commit regret/sum/counter updates together. Avoid holding any row lock during
   hand evaluation; acquire multiple locks in a fixed row order if simultaneous capture
   of own/opponent rows requires them. Handle identical own/opponent IDs explicitly.
3. **Asynchronous candidate.** Workers sample/evaluate independently and commit row
   updates under synchronisation. Policies can become stale while evaluating; this is
   a changed parallel update schedule, not serial equivalence. Retain batch size 1.
   Measure policy validity, throughput and independent response improvement per wall time.
   Do not claim the serial CFR convergence argument automatically covers this schedule.
4. **Controlled alternative.** If asynchronous learning degrades, test rounds with a
   frozen policy snapshot and deterministic aggregation/application of sample deltas.
   Define whether collisions sum or average, how own-strategy sums/counters are weighted,
   round size and warmup boundaries before implementing. This also changes the update
   schedule; validate it against its own serial reference and exact tiny-game response.
   A full table scan every short round is undesirable; use touched-row lists.
5. **Exact ordered alternative.** Parallelise policy-independent chance preparation,
   evaluator parts and payoff matrices, then apply updates in the original deal order.
   Preserve original RNG consumption and commit arithmetic. This can preserve the serial
   trajectory, but policy-dependent EV multiplication/commit remain serial and may limit
   scaling. Profile before choosing it as the production path.
6. **Restart/checkpoint contract.** Pause/join workers at a documented boundary, then
   stream a checksummed checkpoint with worker RNG/counters and algorithm/thread-count
   identity. Persist work partitioning and round position if needed. Write to a separate
   temporary file, flush with a defined durability policy and atomically rename.
   Never snapshot tables while updates run. Same configuration resumed runs must match
   the advertised deterministic boundary/reference; asynchronous scheduling is inherently
   nondeterministic and must not be advertised as byte-identical restart.
7. **Progress and shutdown.** Report startup validation progress, completed updates,
   sampled deals, wall time, updates/sec, threads and checkpoint durations. Scheduler
   time-limit signals should request a quiescent checkpoint. Use local scratch during
   training when available, and publish completed checkpoints to persistent storage.

## Measurement and acceptance gates

- Unit tests: coherent normalised snapshots during concurrent writes, own==opponent,
  suit projection, no lost updates, counters, metadata and corruption handling.
- Small-game reference: exact best-response gap, multiple seeds, matched serial/parallel
  update budgets and wall budgets. Include the correlated-private-type fixture.
- Restart and killed-writer tests appropriate to the stated mode. ThreadSanitizer where
  supported, alongside the existing ASan/UBSan and disk/regression suite.
- Full-hand model pilots at 1, 2, 4, 8, 16, 32, 64 and 128 workers on the actual node;
  do not extrapolate a restricted-window throughput test to production.
- Record warmup, steady-state updates/sec, full-process peak RSS, initialisation, checkpoint
  and evaluation time, CPU affinity, physical cores vs SMT, sockets/NUMA and compiler.
  Compare pinning and first-touch placement; use more workers only while they help.
- Same immutable starting checkpoint for trials; do not let concurrent trials compete
  for resources. Use identical independent response probes and multiple training seeds.
- Parallelise frozen response evaluation separately using preassigned per-hero RNG seeds
  and ordered output/reduction, so scores remain comparable across worker counts.
- Select worker count and update mode by response improvement per wall-clock time,
  alongside throughput. A 128-core allocation is not a promise of 128x acceleration.

## If the resources span multiple nodes

Shared-memory atomics cannot operate across nodes. First benchmark a single node, then
consider MPI rounds with one policy replica per rank/node and sparse delta exchange.
A replica needs about 4.701 GiB for raw tables, plus counters/buffers. Define frozen-round
semantics and aggregation weights before implementing MPI; frequent exchange of whole
5 GB tables is not an assumed efficient solution. Independent seed jobs and distributed
frozen-policy evaluations are useful early cluster workloads without merging learners.

## Next concrete implementation

Build the validated SQLite-to-resident import and serial continuation reference first,
then a coherent-snapshot threaded pilot with checkpoint/progress support. Package both
PokerCFR and its sibling PokerLibrary dependency, build Release on the target architecture,
and supply a scheduler-specific pilot script once topology/scheduler are known. No new
128-thread command is offered until the required path exists and passes these gates.

## Implemented pilot (December 12, 2026)

`TaiwaneseResidentSolver.h` and `cfr_taiwanese_resident` now provide validated streaming
SQLite import, native resident checkpoints, disk-equivalent serial continuation, coherent
striped-lock row snapshots/updates and an explicitly experimental 1-128-worker asynchronous
mode. Parallel samples use global iteration/seat counter seeds rather than worker MT
states. Same-worker-count multiworker trajectories remain scheduling-dependent; the
checkpoint contract does not claim exact asynchronous restart. One-worker continuation
and serial import/restart do have byte-level reference tests. See `CLUSTER.md` for measured
local validation, cluster scripts, commands and the unmeasured full-model/cluster gates.
Frozen-round/MPI variants and parallel frozen response evaluation remain unimplemented.

### Fast native startup and SQLite independence

`fast-load-v2` retains TWRES1 compatibility, streams multi-megabyte native blocks and
performs one parallel validation pass. Complete payload/counter checks are retained.
SQLite-free fresh/resume/verify/response builds and tests work with SQLite discovery
explicitly disabled; the executable has no SQLite dynamic dependency. Optional legacy
import uses a consistent in-memory snapshot to avoid repeated fragmented disk scans,
with a smaller-memory streaming opt-out. See CLUSTER.md and the startup experiment
record for warm-file measurements and the unmeasured full-size/cold-cluster boundary.
