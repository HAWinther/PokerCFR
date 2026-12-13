# Taiwanese poker solver and trainer plan

Updated December 12, 2026.

## Goal and rules

Build an approximate heads-up equilibrium for two-board Taiwanese poker, with a trainer showing the expected points and loss relative to the best of all 105 sets. Reuse **PokerLibrary's evaluators** and **PokerCFR's existing CFR infrastructure**. A small validation prototype comes before any standard-deck solve.

Rules reference: https://studflopdraw.com/taiwanese. Seven private cards are set into top / middle / bottom rows of 1 / 2 / 4 cards before boards are revealed. Top and middle use best-five Hold'em evaluation; bottom uses exactly two hole cards and three board cards. Score both five-card boards: top ±1, middle ±2, bottom ±3. Win all six comparisons to receive an additional 8 points. Ties score zero and prevent a scoop. All 105 partitions are legal. Standard payoff is between −20 and +20.

Keep board count, row weights and scoop bonus in a validated Rules configuration. Each configuration needs its own solve and checkpoint identity. Initial implementation handles natural cards; do not silently interpret jokers as natural cards.

Deliverables:

1. Independently checked evaluator, all-set payoff matrix and reproducible benchmarks.
2. Correct simultaneous hidden-information game adapter and a tiny exact reference solve.
3. Canonical hand/action indexing and a baseline policy.
4. Sampled full-game training, checkpoints and honest best-response measurements.
5. A separately budgeted EV export and trainer lookup service.
6. A subsequent joker implementation and independent validation.

## Game model and multiplayer interpretation

A one-shot simultaneous zero-sum game with private card types, not a betting tree. A top card and middle pair specify one of 7 × C(6,2) = 105 actions. The seven top parts, 21 middle parts and 35 bottom parts give 63 reusable evaluations per player and board.

Represent simultaneous choice as two sequential decisions **without revealing the first action to the second player**. Information-set keys include only the acting player's private cards (and seat where needed), never the opponent's cards, action, sampled board or sample ID. All chance events may be sampled up front internally but remain hidden from policies. Tests must vary those hidden fields while keeping the observed hand fixed.

For additive pairwise multiplayer scoring, a symmetric heads-up equilibrium also supplies a multiplayer equilibrium in expected points under the same rules: conditional on one's private hand, each opponent/board marginal matches the heads-up distribution, and expected payoffs add. Independence between opponents is unnecessary. Hidden card-removal correlations change joint outcomes/variance, not those marginal expected utilities. This conclusion assumes no extra exposed cards before setting, no multiplayer/global bonuses, and opponents using the same private-hand policies. Treat altered information or scoring as a different game. Retain a four-player simulation as an implementation/marginal-distribution check, rather than describing an unspecified card-removal approximation.

## Existing engine integration

- `cfr/MCCFR.h`: reuse external sampling, average policies, best-response training, pruning controls, thread-safe tables and checkpoints. Its regret matcher retains negative regrets; this is **not** the exact solver's CFR+ clipping scheme.
- `cfr/CFR.h`: reuse applicable exact-game infrastructure and existing regression tests. Its public-tree node strategies do not automatically merge second-player nodes reached after different hidden first-player sets. Do not model those as publicly observed actions just to force a Taiwanese adapter into this interface.
- `cfr/BestResponse.h`: reuse independent holdout evaluation of learned responses, with the lower-bound interpretation already documented there.
- Remove the existing eight-action scratch-buffer assumption from MCCFR and best-response utilities, retaining inline storage for small games and sized storage for 105-action games. Exercise action 104 under sanitizers.
- First implement a small explicit chance distribution/private-type set using the MCCFR interface. Compare its learned average policy with a separately constructed normal-form matrix solved by linear programming. This is a reference test, not a production abstraction advertised as full-game GTO.
- Only after reference correctness and profiling, add a specialised batched update that evaluates all 105 actions against the opponent's full mixture. Keep it alongside the generic reference path, reusing storage/averaging/checkpoint code where appropriate.

A full matrix can reduce variance relative to one sampled opponent set, but its 11,025 payoff entries and mixture products cost more than a generic sampled-opponent update. Measure both end-to-end; do not assume this work is free. Disable pruning initially. Regret-matching+ clips negatives, whereas the existing negative-regret pruning requires retained negative regrets and periodic unpruned exploration. Do not permanently delete an action because it currently looks bad.

## Fast natural-card evaluator

For each board:

1. Compute Omaha values for **42 within-player hole-card pairs**, not 91 cross-player pairs. Each pair uses the ten board triples: **420 five-card evaluations per board, 840 across both boards**.
2. Evaluate 14 single-card-plus-board six-card hands and 42 pair-plus-board seven-card hands using PokerLibrary's fast high evaluator.
3. Each four-card bottom is the maximum of six cached Omaha pair values.
4. Expand 63 parts into each of the 105 action triples once. Assemble the payoff matrix with integer comparisons, applying the scoop only if every comparison is strictly won.

Start with PokerLibrary's existing rank tables rather than a new rank-only hash. Profile before additional flush paths, partial board keys, SIMD or GPU work. The historical 10–20 µs full-deal target is an **unverified target**, not a planning assumption.

Reference evaluation enumerates all five-card subsets for top/middle and all 60 legal Omaha subsets for a chosen bottom, using the slower reference high ranker. Avoid using only the optimised pair-table path as its own oracle. Verify action enumeration, ties/board-playing, scoops and blocked scoops, swaps/antisymmetry, suit relabeling, duplicate-card rejection, one-board rules and non-default weights. Include a bottom that ties the board in Hold'em but cannot play the board in Omaha.

Gate: both (a) a seeded 1,000-deal every-part/every-matrix oracle check and (b) a 10M-physical-deal selected-action-pair check against direct card construction and brute-force scoring, with actual duration recorded. The large stress test samples an optimised matrix cell every 1,024 deals per worker; it does not enumerate every reference matrix on 10M deals. Smaller deterministic/random regression checks run in ordinary CI. Benchmark table initialisation separately from warmed-up part evaluation, matrix construction, generic CFR traversal and specialised matrix updates. All performance reports identify build flags, hardware, thread count and sample count.

## Hand index, chance weights and action mapping

There are C(52,7) = 133,784,560 physical hands and exactly **6,009,159 suit-canonical seven-card hands** (verify independently with Burnside counting). Dense indexing remains a dedicated milestone; a canonical key is not yet a dense index.

Sample physical deals uniformly without replacement, then canonicalise. Canonical classes have different suit-orbit multiplicities, so sampling canonical IDs uniformly would change the game unless explicitly reweighted. If visits are allocated adaptively, derive and test the importance weights for regret updates and averaging.

Store mappings between physical input-card positions, canonical positions and suit labels. Map each of the 105 actions in both directions. Suit stabilisers may leave several canonicalising permutations: action-equivalent policies must be symmetrised or otherwise handled consistently. Test under all 24 suit permutations and all relevant card reorderings, including symmetric hands. A shared suit-invariant policy table must not leak seat, card order or hidden deal information.

With two float arrays, dense shared symmetric storage is approximately 6,009,159 × 105 × 8 = 5.05 GB (decimal), before index data, evaluator tables, metadata, checkpoints and working memory. Seat-separated storage doubles that. Measure actual allocations before choosing a 16 GB machine; never allocate independent full tables per thread.

## Baseline, training and compute decisions

Define the baseline precisely: for example maximise expected points against uniformly random legal opponent sets, integrating opponent cards and boards conditional on one's cards. A finite noisy baseline is neither equilibrium nor proof that most hands have pure optimal strategies. Measure best/second-best gaps and uncertainty rather than assuming purity.

Prototype order:

1. Natural-card evaluator, targeted tests and benchmark/check CLI.
2. Finite two-type game with full 105-action smoke tests and a three-action normal-form LP reference.
3. Canonical indexing/mapping and a sampled baseline.
4. Generic MCCFR training on a bounded abstraction, evaluated with holdout responses.
5. Batched/full-resolution training if measurements justify the budget.

The old estimate of 10,000 samples per canonical hand is not a convergence guarantee. At the assumed 20 µs/deal, 3×10^10 deals would take about seven core-days before traversal, memory contention and validation/export; neither that speed nor 64-core scaling has been established. A visit/error histogram must account for rare suit orbits and close actions. Replace compute estimates with measured sampling throughput and regret/response learning curves. Schedule long runs explicitly after those gates; do not launch a full solve from a successful smoke test.

## Validation and exploitability claims

Freeze the **average strategy** before evaluation. Report the convention: exploitability = (BR value for player 0 + BR value for player 1) / 2, in points per heads-up deal; NashConv is twice this. Evaluate a seat-shared symmetric policy where intended.

- **Tiny exact reference:** a handful of private types and actions, a small explicit chance distribution, and an independent normal-form LP. A 24-card deck alone is not tiny: C(24,7) = 346,104 private hands and a naive type-pair matrix is enormous. Enumerate the small chosen game exactly and compare value, action EVs and best-response gap.
- **Independent best response:** train/select a responding policy on one sample set, then evaluate its gain on independent deals, with common random numbers where useful. This estimates a **lower bound** on exploitability. A small lower bound does not certify a small exploitability.
- **Selection bias:** maximising 105 noisy per-action EV estimates on the same samples is optimistic. An ordinary confidence interval across the selected maxima does not remove this inner estimation bias. Use separate action selection/holdout data, and simultaneous per-action confidence bounds if reporting an upper bound. Budget both inner and outer sampling uncertainty.
- **Certification:** the target remains 0.01 points/deal, but the gate requires a justified upper confidence bound (including sampling/type coverage and abstraction error), or an explicit weaker claim such as “estimated exploitability” / “measured response lower bound.” Do not call the full game solved on the basis of a weak response or self-play.
- **Self-play:** zero expected value follows from symmetry and is a plumbing check, not equilibrium evidence.
- **Other checks:** baseline match, independent seeds, checkpoint/resume identity, rare-type coverage, multithreading races, stable averaging and manual review of uncertain/mixed hands.

## Trainer and separate EV export budget

For each canonical hand, integrate each set's EV against the **frozen final average policy**, with physical card removal, and store estimates and uncertainty sufficient to avoid grading noisy differences as mistakes. The 100,000-hand validation sample does not fill a six-million-hand table. Budget the export as a separate computation and measure it first on a subset.

105 signed 16-bit values per hand require about 1.26 GB before metadata, strategies and uncertainty. Choose an explicit fixed-point scale and test that both ±20 and the desired grading resolution are represented. Compression and pure-strategy prevalence are measurements, not guarantees. Store rules/version, strategy identity, sample provenance and EV uncertainty with exports.

Canonicalise user hands, map actions back to original cards and display all sets with their point EV, EV loss and approximate mixes. Near-equal sets should be marked indistinguishable when uncertainty warrants. A memory-mapped lookup service is the initial hosting option; target under 100 ms including lookup/mapping. Browser-only shipping of the entire table is not assumed.

## Joker variant (native implementation; training not started)

Rules confirmed by the user on 2026-12-13: two physical jokers enter the 54-card private-card deck; boards contain only remaining natural cards. Each joker optimizes independently within each chosen final five-card hand. Substitutions must produce five distinct natural cards and ordinary poker rankings; five of a kind is forbidden. Cards outside that final five, including omitted board cards, other rows, opponents and the other board, do not block substitutions.

The native implementation and evaluator benchmark are documented in [JOKERS.md](JOKERS.md). Exact completion tables replace repeated substitution searches in production; independent brute-force substitution remains the validation oracle. Joker-aware indexing identifies interchangeable jokers and projects their action symmetries. Natural and joker checkpoints have separate game identities. No joker training has been started. Trained compact export/browser integration remains a separate deployment gate.

Do not reuse the old “14 × 47 extra evaluations” cost estimate: replacing a joker within an Omaha pair still requires choosing legal board triples, and the two-joker pair may require quadratic replacement searches. Benchmark independently before optimising shared tables. Validate natural-card equivalence first, then repeat training and export gates.

## Gates and current status

1. **Evaluator and integration:** rules/actions, natural-card cached evaluation, independent reference checks, >8-action engine support and measurements. Ordinary tests plus a separately recorded 10M-deal stress gate.
2. **Tiny solver reference:** correct hidden information; exact normal-form LP comparison; generic solver regression and sanitizer checks.
3. **Indexer/baseline:** exact class count, orbit weights, dense index, action/stabiliser mapping and measured baseline uncertainty.
4. **Training:** measured compute/memory budget, frozen average policies, holdout response curves and accurately qualified exploitability claims.
5. **Export/trainer:** independently budgeted all-hand EV pass, rounding/uncertainty checks and lookup target.
6. **Jokers:** rules validation, independent evaluator gate and new compute/memory measurements.

Implementation and experiment results belong in `taiwanese/README.md`. Do not mark a large-run, indexing, full-game convergence or joker gate complete merely because the finite prototype passes.

### Implementation snapshot: December 12, 2026

- **Natural-card evaluation:** cached parts, independently constructed chosen-set oracle, optimised packed
  comparisons and configurable scoring are implemented. The 1,000-deal full-part/full-matrix check and
  10M-deal selected-pair stress both pass. The latter took 111.89 s on four threads and included 9,768
  sampled matrix-cell checks; see the precise complementary coverage above.
- **Indexer:** dense rank/unrank implemented using sorted suit masks. All 6,009,159 IDs round-trip and
  orbit multiplicities sum to 133,784,560 physical hands. Card/action mappings, suit stabilisers and
  policy projection pass permutation and sanitizer tests.
- **Reference solve:** the finite two-type/three-action MCCFR adapter agrees with an independent 9×9 LP;
  exact finite-game exploitability is about 1.58×10⁻⁵ points after 200k iterations.
- **Baseline:** conditional-deal, uniform-opponent-set EV estimation and all-105-set CSV export work on
  demand, with per-action standard errors. An all-hand baseline table has not been computed.
- **Training pipeline:** bounded index-modulo buckets, physical chance, private random canonicalisers,
  105-action MCCFR, safe checkpoints/resume, frozen symmetric queries and independent response holdouts
  are implemented. Sampled-on-demand and dense-cache scoring produce byte-identical checkpoints.
  This arbitrary abstraction is a mechanics experiment, not a proposed final strategy.
- **Performance:** a quiet 10,000-deal benchmark measures 60.33 µs per complete matrix, down from 154.47 µs.
  Generic 10k-iteration training took 2.75 s with on-demand scoring versus 3.58 s with dense caches in a
  comparison run. A specialised full-mixture regret updater is now implemented; see the follow-up measurements in README.md.
- **Full-mixture integration:** optional one-shot simultaneous-game hooks integrate all 105 opponent
  actions, reusing MCCFR regrets, averaging, discounts, threads and checkpoint code. Both the finite game
  and canonical game implement the hooks. Direct normal-form updates validate regrets/averages including
  warm-up and discounting, action 104 and canonical/physical action maps; pruning is disabled. This
  integrates opponent actions, not private-hand/board chance or the discarded bucket information.
- **Quality:** a held-out learned response gains approximately 2.13 ± 0.15 points against the 20k-iteration
  coarse policy. This demonstrates substantial exploitability; it does not satisfy the full-game target.

**Still open:** mature full-model I/O and learning/visit/compute curves; all-hand baseline export;
full-game convergence and exploitability certification;
frozen all-hand EV export; trainer; jokers. The natural-card selected-set stress and dense index gates are
complete under their stated coverage. Commands and detailed measurements are in [README.md](README.md).

### Shared full-resolution design and production gate

The full-mixture bounded experiment is complete: it is modestly faster locally, but the 100k policies
still lose about two points per deal to a learned response. See the reproducible follow-up report in
README.md. Do not extend the index-modulo experiment into a long production run.

The **seat-shared, suit-invariant exact-hand table** is now implemented with a guarded exact-ID
window for validation. It pools alternating seat updates, projects both policy snapshots and action EVs,
and handles both hands mapping to the same row. Independent normal-form and real-card collision tests
exercise these rules. The original generic and finite reference paths remain independent checks.
Unallocated hands play uniformly, so a window is a restricted strategy-space experiment, not full-game
training or a new abstraction that merges unrelated hands.

For 6,009,159 rows × 105 actions, two float arrays require exactly **5,047,693,560 bytes** (4.70 GiB).
The seat-separated layout would double this. Checkpoint I/O now uses a fixed 64 KiB float buffer instead
of a full-array temporary. Shared saves use a versioned accidental-corruption checksum; loads validate
the file before a second streaming installation pass. Legacy compatibility and malformed-file/chunk-
boundary tests pass. The shared tiny reference's exact response gap is 0.00279574 points after 200k
iterations; this is not a full-game quality measurement.

Progressive 4,096 / 65,536 / 524,288-row pilots passed allocation, save, fresh-process load and resume.
The largest tables use 440,401,920 bytes; peak RSS stayed below 447 MB across those stages, including
checkpointing. Only 1,808 distinct rows were averaged in the 10k-iteration largest-window run, mostly
once. Per-hand/orbit visit reports make that sparse coverage explicit. Details and raw reports are in
README.md and experiments/2026-12-12-shared-table.json.

The active 16 GiB desktop already had about 9 GiB swap in use, so a full resident-table allocation was
not attempted. The subsequent disk backend below resolves this memory obstacle for the full hand model.
Window pilot timings do not predict full-model training cost or accuracy.

### Full-model bounded-memory backend: implemented and validated

`cfr_taiwanese_disk` uses SQLite >=3.31 with a hard heap limit, a bounded pager cache, database memory
mapping disabled and a transaction cap of 10,000 iterations / 20,000 row updates. All 6,009,159 canonical
hands remain distinct and eligible; missing rows represent the dense solver's untouched zero state.
There is no restricted training window or lossy memory compression. The existing evaluator, physical
chance sampler, canonical mappings, stabiliser projection and common shared-CFR update kernel are reused.

Rows, exact visit counters and the sampler RNG commit atomically. Resume restores the exact one-thread
trajectory across process restarts and memory-budget changes. Bad checksums, missing rows, half-iteration
exceptions and a real killed writer are covered by tests. Long-lived readers that block WAL truncation
stop further writer progress after a committed checkpoint, preventing continued WAL growth.

Full-model tests completed 50k iterations at 8 MiB SQLite budget using **14.6 MB peak total process RAM**,
and 200k iterations at 64 MiB using **63.7 MB peak RAM**. The retained checkpoint is at **210,000 iterations**,
420,000 hand updates and 405,240 stored classes. A complete verification of its 480.9 MB database succeeds
with an 8 MiB budget. Raw reports are in `experiments/2026-12-12-disk-solver.json`; commands and validation
coverage are in README.md. The binary and checkpoint are present on this machine in `build-taiwanese/`
and `strategies/` respectively.

Memory is no longer the immediate barrier to running the full model here. **Convergence is still open:**
only about 6.74% of canonical classes have updates, and the independent response gains 2.2800 ± 0.1480
points/deal. Next measure mature-database throughput and controlled learning/visit/orbit curves, with
independent seeds and response holdouts. Long-run compute, exploitability certification, frozen EV export,
trainer integration and jokers remain explicitly separate gates. Do not equate the working full-model
pipeline or its small-memory footprint with a solved game.

### Follow-up: 1,210,000 iterations

The additional million-iteration run completed and its checkpoint verifies. It now holds 2,420,000
updates across 1,978,913 classes (32.93%). Of those, 1,595,926 have only one update; no class has more
than seven. The matched independent response evaluation gains 2.2736 ± 0.1483 points/deal, compared
with 2.2800 ± 0.1480 at 210k. There is no clear measured strength improvement yet.

Before budgeting a long run, implement and validate a variance-reduced update path and compare its
response curve per wall-clock time with the current sampler. A candidate is a fixed-size conditional
batch of opponent/board deals for each physically sampled hero hand, integrating the opponent's full
mixture and averaging action values before the regret update. Derive its chance/averaging weights,
maintain private-hand-only policies and suit projection, and account for changed update/sample counts.
Do not introduce adaptive hand-selection weights or assume this candidate improves convergence without
measurement. Retain exact dense/storage/restart references. Data are in README.md and
`experiments/2026-12-12-disk-1210000.json`.

### Conditional batching and averaging startup: measured

Fixed conditional batches (1..256) are implemented with correct physical hero conditioning, pinned
canonical actions, frozen within-batch policies, mean EVs, no K scaling and reproducible extra-world
substreams. Batch 1 preserves the historical sampler fingerprint. Dense/disk floats and same-K resumed
trajectories agree; a tiny correlated private-type game passes an independent exact-response gate.
Sampler/sample counts persist in backward-readable metadata; RAM remains bounded independently of K.

An unchanged 1.21M checkpoint was copied and compacted for equal 60-second learning trials. K=8 and
K=32 reduced conditional estimator variance by about 8x/30x, but did not demonstrate faster improvement
in the standard average's response metric. They completed fewer hand updates; batch 1 remains default.
A first averaging visit records uniform play, making average-policy progress particularly slow when
most visited types have only one update. Compaction and startup-validation cost were measured separately;
initial zero-update timed trials were discarded.

An experimental read-only updated-average view replaces each hand's initial uniform endpoint with its
current strategy, with native zero-start/zero-warm-up provenance. It does not change training. Its
paired response gain was lower by 0.1560 ± 0.0291 points/deal on 500 hero hands, confirmed by a reduction
of 0.1351 ± 0.0251 on 500 new hands/holdouts (seed 456). This is promising for finite-run inspection,
not an exploitability certificate; the remaining response gain is about two points. The original
average remains the default and must remain available for convergence/certification comparisons.

The 1.21M snapshot is preserved in compacted and batch-1-control copies. The main checkpoint advanced
externally during the work and remains separate; the experiment did not write to it.
Next compare learning curves and stronger independent response probes across average views before
committing a long run or changing defaults. Results, CSVs, commands and caveats are in README.md and
`experiments/2026-12-12-conditional.json`.

### Later main checkpoint: 10,513,429 iterations

The main file advanced outside the conditional experiment and remains separate from its 1.21M
snapshot. It now records 21,026,858 updates across 5,755,794 classes (95.78%). The matched 100-hand
response check gives 1.89925 for the standard average and 1.67267 for the experimental updated average.
Paired changes are −0.37436 ± 0.06594 versus the earlier standard profile, and −0.22658 ± 0.04059 for
the updated view versus the newer standard profile. These are learned-response measurements, not
certification. Metadata/accessed-row checks passed; a full cold scan was not repeated here.
