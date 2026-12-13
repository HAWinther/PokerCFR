---
title: "Building the Taiwanese Poker Solver"
subtitle: "Algorithms, engineering decisions, measurements, and a reproducible implementation path"
author: "PokerCFR project | implementation case study"
date: "13 December 2026"
---

# 1. What this guide describes

This is an implementation guide for the Taiwanese 1/2/4 arrangement solver developed in PokerCFR, using PokerLibrary for natural-card hand evaluation. It explains how a small rules evaluator became a full-resolution, disk-backed and then resident parallel solver; how its strategy was compressed for a browser trainer; and how the two-joker variant was added without introducing a prohibitively expensive wildcard search.

The intended reader can implement array-based algorithms and basic probability, but need not have built a poker solver. The mathematical description is paired with source-file pointers, pseudocode, concrete memory calculations, tests, and measured performance. Details reflect source snapshot **8cd0e35**, before this guide was added.

Three distinctions matter throughout:

- **Exact game representation is not exact equilibrium.** All 105 actions and all suit-canonical private hands can be represented while the learned policy remains approximate.
- **A measured response gain is not an exploitability upper bound.** A weak search can fail to discover a stronger deviation.
- **Throughput is not learning progress.** More deals, more threads, or less variance per update can each fail to improve strategy quality per hour.

The natural-card policy discussed here reached four billion training iterations. Some cluster results were supplied by the project owner; those are explicitly identified as user-reported rather than locally reproduced benchmarks. The joker evaluator and native training path are implemented and validated, including tiny learned restart fixtures. **No full-resolution joker solve had been launched at the time of writing.** Joker compact export and browser deployment remain subsequent work.

Primary implementation entry points are `Taiwanese.h`, `TaiwaneseIndex.h`, `TaiwaneseSharedGame.h`, `TaiwaneseResidentSolver.h`, and the four `TaiwaneseJoker*.h` headers under `taiwanese/`. The shared update kernel is `cfr/SimultaneousUpdate.h`. Appendix A maps the rest of the code and evidence.

# 2. Specify the game before choosing an algorithm

## 2.1 The rules contract

Each player privately receives seven cards and commits to three disjoint rows:

| Row | Private cards | How its final five is evaluated | Points per board |
|---|---:|---|---:|
| Top | 1 | Best five from this card and the five-card board | 1 |
| Middle | 2 | Best five from these cards and the board | 2 |
| Bottom | 4 | Exactly two private cards and three board cards | 3 |

Two five-card boards are shared by all players. The arrangement is fixed before either board is revealed. There is no betting, no Chinese-poker row-order restriction, and no foul rule in this model. A tied row scores zero. Against one opponent, winning all three rows on both boards adds an eight-point scoop bonus. A single tied row prevents that scoop.

Let $s_{br}$ be the sign of the hero's rank minus the opponent's rank on board $b$, row $r$. The heads-up utility is

$$
u = \sum_{b=1}^{2}\sum_{r=1}^{3} r s_{br} + 8 I_{+} - 8 I_{-}.
$$

Here $I_{+}$ is one only when all six signs are positive, and $I_{-}$ is one only when all are negative. Consequently, utility lies between -20 and +20 points. If one row ties and the hero wins the other five, the result is the sum of those five row weights, with no bonus. For example, tying a top row and winning everything else gives 11, not 19.

The rank codes are unsigned: compute a sign with `(x > y) - (x < y)`, rather than subtracting unsigned rank codes and risking underflow.

An implementation must evaluate the six comparisons jointly before applying the scoop. Adding separately estimated row equities cannot recover the probability of a six-row scoop. Similarly, solving each row independently does not solve the arrangement problem: rows compete for the same seven private cards.

## 2.2 Why there are 105 actions

Choose one of seven positions for top, then an unordered pair of the remaining six for middle. Bottom is the complement:

$$
A = 7 \binom{6}{2} = 105.
$$

Use physical positions, not card values, to enumerate actions. A practical action structure stores `top`, two `middle` indices, and four `bottom` indices. Enumerate top in ascending order and the middle pair lexicographically. That ordering becomes part of the checkpoint and export contract: changing it silently would reinterpret every stored probability.

```text
for top in 0..6:
    for m0 in 0..6:
        for m1 in m0+1..6:
            if top equals m0 or m1: continue
            bottom = positions not in {top, m0, m1}
            append(top, {m0, m1}, bottom)
assert number_of_actions == 105
```

Keeping all 105 actions also accommodates equivalent actions in symmetric hands. Their probabilities must be handled through symmetry, rather than by silently changing the action count for selected hands.

## 2.3 A simultaneous decision must remain hidden

A generic extensive-game engine often represents the two commitments as sequential nodes. That is acceptable only if the second player's information set excludes the first player's chosen arrangement. Neither player's policy may inspect the opponent's private cards or either future board.

The simulator can know the entire sampled deal to calculate counterfactual action values. The policy lookup must depend only on the player's observable private hand. Confusing those two roles produces an apparently strong perfect-information oracle, not a legal poker strategy.

# 3. Make one sampled payoff matrix cheap

## 3.1 Separate chance, ranking, scoring, and learning

A sampled world contains both seven-card hands and both boards. For this world, every pair of arrangements has a deterministic payoff. The resulting matrix has 105 x 105 = **11,025 entries**. With signed 16-bit entries it occupies **22,050 bytes**.

Do not store a matrix for every possible combination of private hands and boards. Sample a world, construct its small matrix, use it to evaluate the current policies, and discard or temporarily cache it. The huge objects are the private-hand strategy tables; the local payoff matrix is comparatively small.

A useful architecture is:

```text
physical deal
    -> canonical private-hand IDs and position maps
    -> cached row ranks for both players and boards
    -> 105 x 105 payoff matrix
    -> opponent-mixture action values
    -> projected regret and average-strategy updates
```

This separation also makes validation practical. Each arrow can be checked against an independent implementation before a large training run is attempted.

## 3.2 Cache the 63 reusable row configurations

A seven-card hand does not require 105 entirely separate evaluations on each board. The reusable pieces are:

- Seven possible top cards.
- Twenty-one possible middle pairs.
- Thirty-five possible bottom groups, since choosing four is equivalent to choosing the excluded three.

That is **63 row configurations** per player per board. Store their ranks once. Each action then selects one top rank, one middle rank, and one bottom rank through a precomputed three-index map.

For the bottom, first compute the Omaha value of each of the 21 private pairs against all ten board triples. This costs 21 x 10 = **210 five-card evaluations** per player/board. Each four-card bottom is then the maximum over its six private pairs. Re-evaluating all 35 bottoms separately would cost 35 x 6 x 10 = **2,100** five-card evaluations before even considering duplication across complete arrangements.

For natural top and middle, PokerLibrary's fast six- and seven-card high evaluators are used. The independent reference path instead enumerates all five-card subsets and calls its reference high ranker. Agreement between two wrappers around the same fast lookup would be a weaker test.

## 3.3 Optimize matrix assembly, not only hand ranking

After row ranks were cached, much of the remaining cost was comparing them repeatedly for 11,025 action pairs. The optimized implementation constructs three small comparison tables:

| Row family | Pairwise comparisons across players |
|---|---:|
| Top | 7 x 7 = 49 |
| Middle | 21 x 21 = 441 |
| Bottom | 35 x 35 = 1,225 |
| Total | 1,715 |

Each comparison combines both boards. Its packed integer stores weighted row points in the upper bits and two flags in the low bits: strictly won on every board, and strictly lost on every board. Building a matrix cell becomes three indexed loads, addition of their points, and an AND of their strict-win/strict-loss flags. The scoop follows from those flags.

If a packed value is `4 * points + flags`, decode negative values with floor-like signed shifting, as the C++20 implementation does. Truncating integer division in another language can give the wrong answer for a negative value with nonzero flags. Unit-test negative scores, ties, and scoops explicitly.

The recorded local natural-card benchmark improved from **154.47 microseconds per complete matrix** to **60.33 microseconds**, approximately **2.56x faster**. The component timings changed from 31.77 + 122.71 microseconds for ranking + assembly to 27.71 + 32.62. Assembly, rather than ranking, supplied most of the improvement. These were local warmed benchmarks on the Intel laptop, not 128-core training results. [E1]

A separate ten-million-deal selected-set stress test completed in 111.89 seconds on four threads without a mismatch; it also checked 9,768 sampled matrix cells. This is a different workload from constructing a full matrix on every deal. It must not be used as a full-matrix throughput claim. [E1]

# 4. Reduce the private-hand space exactly

## 4.1 Suit canonicalization is not a strength abstraction

There are 133,784,560 unordered seven-card hands in a 52-card deck. Renaming all four suits does not change the game. The solver therefore stores **6,009,159 suit-canonical hands**, rather than all physical hands. This is an exact quotient by symmetry, provided policies and action mappings respect the symmetry.

Represent each suit by a 13-bit rank mask, then sort the four masks. The sorted multiset is the canonical hand key. Equal masks are allowed: the same ranks in two different suits are different physical cards.

The canonical class size is not always 24. If some suit masks are identical, fewer suit permutations create distinct physical hands. For multiplicities $m_i$ among all four masks, including empty masks,

$$
\operatorname{orbit}(h) = \frac{24}{\prod_i m_i!}.
$$

These multiplicities matter for statistics and export diagnostics. Sampling canonical IDs uniformly would overweight small physical orbits. The training implementation instead samples physical cards without replacement and canonicalizes the result, preserving the correct probabilities automatically.

## 4.2 A dense dynamic-programming index

A hash map with millions of keys and pointer-heavy allocations can consume more memory than the strategy data it is supposed to organize. The solution is a dense rank/unrank mapping for sorted suit-mask multisets.

Let $D(l,s,k)$ count nondecreasing sequences of $s$ masks, each at least $l$, containing $k$ cards in total. For mask population $p(l)$,

$$
D(l,s,k) = D(l+1,s,k) + D(l,s-1,k-p(l)).
$$

The second term is included only when $p(l) \leq k$. It keeps the same lower bound because repeated masks are legal. Base cases include $D(l,0,0)=1$ and zero counts for impossible states. Masks range from 0 through 8,191; 8,192 is the sentinel boundary.

The actual DP allocation is 8,193 x 5 x 8 unsigned 32-bit counts, **1,310,880 bytes**. A rank operation skips whole blocks of lexicographically earlier masks using differences of these counts. Unranking finds the mask interval containing a given ID and repeats for the remaining suits. In the implementation, a binary search avoids scanning all 8,192 masks at every step.

Check the count independently using Burnside's lemma over the 24 suit permutations. Then test rank/unrank at boundaries, on random IDs, and, when practical, exhaustively. The natural implementation recorded exhaustive round trips of all 6,009,159 IDs and an orbit-weight sum of 133,784,560 physical hands. [E1]

## 4.3 Position maps are essential

The solver's action positions refer to canonical card order. The UI and physical evaluator refer to input order. Keep both `input_to_canonical` and `canonical_to_input`; map top and the unordered middle pair, then reconstruct bottom as the complement.

A correct hand ID with an incorrect action map is still a broken solver. It can train and produce normalized probabilities while assigning those probabilities to the wrong arrangements. Tests must verify action meaning, not only ID equality. The test suite includes all 7! input permutations on symmetry examples and all 24 suit permutations.

# 5. Handle the stabilizer of a symmetric hand

Canonicalizing a hand is not sufficient when more than one suit permutation leaves that hand unchanged. For example, the spade and heart masks of `As Ah 2s 2h 3s 3h Kd` coincide. Exchanging those suits changes raw card positions but does not create a new observable poker hand.

The stabilizer acts on the 105 arrangements. Build its action orbits, and average any vector over each orbit. If $O(a)$ is the orbit containing action $a$, define

$$
(P_h x)_a = \frac{1}{|O(a)|}\sum_{b \in O(a)}x_b.
$$

Apply this projection to policy snapshots and sampled action values used for learning. Projecting only the final exported strategy is too late: the regret process would have optimized artificial distinctions during training.

Projection of a sampled value vector is an averaging operation, not a claim that suit-swapped actions have identical payoffs against every fixed board. Their equivalence is conditional on the private hand and the appropriately symmetric chance/opponent model. Averaging each sampled vector yields the correct invariant learning problem.

Adjacent equal nonempty suit masks generate the required suit permutations. Swapping empty suits has no effect on private-card positions and can be skipped for action projection, although empty-mask multiplicities still matter for the physical orbit size. A small union-find over 105 actions constructs orbit representatives. Skip this work entirely for a hand with a trivial stabilizer.

For the two-joker variant, exchange of the two interchangeable jokers is an additional action symmetry. Arbitrary physical joker labels must not become information that a policy can exploit.

# 6. The learning algorithm actually used

## 6.1 Reuse the engine, specialize the update

PokerCFR already supplied generic CFR/MCCFR infrastructure, action buffers, tests, game adapters, and checkpoint mechanisms. The project reused that machinery, then added a simultaneous shared-policy update and a dedicated resident backend.

The original engine also contained small-action assumptions. `cfr/ActionBuffer.h` preserves an allocation-free eight-entry buffer for small poker trees and allocates enough space when the action count exceeds eight. The 105-action adapter must exercise the large path and the highest action index; testing only action zero would miss a silent truncation.

CFR decomposes regret minimization across information sets; MCCFR samples parts of the game to reduce per-iteration cost. The original references provide the general background. [R1, R2] In this game there is one private commitment per player, so the implementation is particularly direct: sample physical chance, but integrate all opponent arrangements on that sampled world.

For payoff matrix $M$ and opponent policy $q$, the action-value vector is

$$
v_a = \sum_{b=0}^{104} M_{ab}q_b.
$$

For player one, use the transposed negative matrix with the appropriate physical/canonical mappings. Project the vector into the hero hand's action orbits before updating regrets.

## 6.2 Regret matching and averages

Each canonical hand stores cumulative regrets $R$ and strategy sums $S$. Current play is proportional to positive regret:

$$
\sigma_a = \frac{\max(R_a,0)}{\sum_b \max(R_b,0)}.
$$

Use a uniform distribution when the denominator is zero. Let $v_\sigma$ be the dot product of the current policy and projected action values. One update is

$$
R_a \leftarrow R_a + v_a-v_\sigma.
$$

After warm-up, average the pre-update own policy once:

$$
S_a \leftarrow S_a+\sigma_a.
$$

Normalize $S$ at query time; an untouched row again falls back to uniform. Regrets and sums are stored as float32, while normalization and local value accumulation use doubles.

**Do not call this resident update CFR+ merely because the repository contains CFR+ code.** Negative cumulative regrets are retained. Positive-part clipping is used to construct the policy, not to truncate the stored regret vector after every update. The resident path does not silently inherit every pruning or discounting feature of the generic engine. CFR+ is a separate algorithmic reference, not the name of all regret-matching code. [R3]

## 6.3 Share the two symmetric seats

Both seats face the same private-hand problem after correcting payoff orientation. Store one row per canonical hand instead of a separate row per seat. An iteration performs two traverser updates, each using its own sampled physical world.

Snapshot both own and opponent policies before committing the update. If their canonical IDs coincide, reuse the same pre-update row snapshot. Otherwise, the second read could see the first write and introduce an order-dependent artifact.

The shared update averages the traverser's own policy once. Do not copy a reach-weight factor or a factor of 105 from a generic artificial sequential traversal without deriving it for the shared simultaneous game. The direct normal-form tests specifically check these weights, warm-up, and action 104.

```text
for iteration in requested_range:
    for traverser in {0, 1}:
        world = sample_physical_world()
        own_id, other_id = canonical_hand_ids(world)
        own, other = coherent_preupdate_policy_snapshots()
        own = project(own_id, own)
        other = project(other_id, other)
        values = project(own_id, action_values(world, other))
        baseline = dot(own, values)
        delta = values - baseline
        average = own if after_warmup else none
        commit_row(own_id, delta, average)  # one coherent commit
```

Physical chance is already sampled from the desired distribution. No additional probability factor is needed merely because an exact canonical class has a different orbit size. A different sampling scheme, such as uniform canonical IDs or biased hand oversampling, would require a separate estimator and weighting derivation.

# 7. Algorithmic experiments that did not automatically solve the problem

## 7.1 Full opponent mixtures versus sampled actions

An early external-sampling path sampled an opponent action. The full-mixture path instead multiplies the complete matrix by the opponent distribution. It removes action-sampling noise, but computing the full matrix can cost more than evaluating one opponent column. The relevant comparison is learning improvement per wall time.

In a 256-bucket prototype, recorded 10,000-iteration times included approximately 2.32-2.37 seconds for sampled opponent actions, 2.98-3.11 seconds for a dense-cache sampled path, and 1.95-2.28 seconds for full mixtures. A recorded resumed 100,000-iteration full-mixture policy had response gain 1.9851 +/- 0.1741, versus 2.0334 +/- 0.1615 for the sampled version. These overlapping intervals do not establish a strength advantage. The prototype used arbitrary modulo buckets, so none of these results establishes full-game quality. [E2]

The earlier cached and on-demand paths also produced identical checkpoint bytes in a controlled comparison. This is useful evidence that a performance change preserved the mathematical updates, rather than merely producing a similar final score.

## 7.2 Conditional chance batches

For a fixed hero hand, sample several opponent/board worlds, hold the relevant policies fixed, average the action values, and make one regret update. For independent worlds and frozen policies, averaging $K$ samples reduces value-estimator variance by a factor of $K$. It does not produce $K$ independent private-hand updates.

The disk prototype supports conditional batches. A roughly 60-second experiment recorded: [E3]

| Worlds per update | New hand updates | Sampled worlds | Learning seconds |
|---:|---:|---:|---:|
| 1 | 186,212 | 186,212 | 61.56 |
| 8 | 52,500 | 420,000 | 60.10 |
| 32 | 19,840 | 634,880 | 60.07 |

More worlds were evaluated, but far fewer private hands were updated. In a six-million-row model, that trade-off can be unfavorable. The current resident production path retains batch size one. Conditional batches are an implemented experiment, not an assumed improvement in the natural or joker cluster run.

An early timing attempt included startup validation in its training budget and performed zero learning updates. Those trials were discarded. Measure startup, actual learning, and checkpoint time separately.

## 7.3 Policy-view diagnostics

At the 1.21-million-iteration disk checkpoint, read-only diagnostics compared the ordinary average policy with current and adjusted-average views. On an independent seed-456 probe, the ordinary average gain was 2.2533, while an adjusted-average diagnostic gave 2.1183; their paired difference was -0.1351 +/- 0.0251. This was evidence about an early noisy average and its initialization convention, not authorization to replace all average policies with current policies. The experiment left the source checkpoint unchanged. [E3]

The general lesson is to record exactly which policy was evaluated. `average`, `current`, and a corrected endpoint diagnostic are different objects, even when they come from the same regret table.

# 8. Coverage explains why short full-resolution runs can disappoint

The disk model after 1,210,000 iterations had 2,420,000 hand updates and 1,978,913 stored rows out of 6,009,159. Approximately **67.1% of rows were still unvisited**. Among visited rows, 1,595,926 had only one update; the maximum was seven. A response estimate of 2.2736 +/- 0.1483 did not clearly improve on 2.2800 +/- 0.1480 at the earlier 210,000-iteration checkpoint. [E4]

This is a concrete reason not to equate a million iterations with a well-trained full game. A raw average of updates over all rows would be about 0.403 at that point, and actual visitation is not uniform because physical orbit sizes differ. Track coverage histograms, not only the global iteration counter.

Four billion iterations correspond to eight billion traverser-world updates in the resident convention. Dividing by 6,009,159 gives about 1,331 updates per canonical row on average, still not a guarantee about rare rows, close decisions, or response quality. Preserve the distinction between iterations, physical sampled worlds, row visits, and action evaluations in every log.

# 9. Memory engineering: from prototypes to full tables

One private-hand row contains 105 float regrets and 105 float strategy sums: 840 bytes. The resident backend adds three uint64 values for update count, averaging count, and row checksum: 24 bytes. Its row size is **864 bytes**, checked by a compile-time assertion.

| Storage | Natural game | Two-joker game |
|---|---:|---:|
| Canonical rows | 6,009,159 | 7,106,606 |
| Two float arrays, bytes | 5,047,693,560 | 5,969,549,040 |
| Resident rows with metadata, bytes | 5,191,913,376 | 6,140,107,584 |
| Resident rows, GiB | 4.835 | 5.718 |
| Fully visited native row payload, bytes | 5,239,986,648 | 6,196,960,432 |
| Eight-byte policy records + header, bytes | 48,073,336 | 56,852,912 |

The last joker export size is a layout projection, not an implemented or deployed joker export. Native payload rows additionally store an eight-byte ID, giving 872 bytes per stored row. The file can omit untouched rows, so early checkpoints are smaller than the fully visited payload. Metadata and headers add a small amount beyond the payload.

The row-allocation budget is not a whole-process RSS limit. Index/evaluator tables, locks, worker stacks, temporary matrices, stream buffers, and runtime allocations are additional. The prepared Slurm job reserves 32 GiB for one node, although the joker row array itself is 5.72 GiB. This is a conservative reservation, not a measured full-joker peak RSS.

Float32 is a deliberate memory choice, not a claim that arbitrary low precision is harmless. Keep value reductions and normalization in doubles, check every loaded row for NaNs/infinities and invalid sums, and compare a small reference in higher precision before changing the storage type. The byte-quantized browser records are deployment data, not suitable replacements for the learning tables.

Share tables across threads. A separate full policy table per worker would multiply gigabytes by 128 and defeat the design. Likewise, a frozen full-table snapshot for synchronized rounds costs another approximately 4.70 GiB in the natural game before counters or buffers.

![Resident learning state and compact deployment payloads. The joker browser payload is projected, not yet implemented.](guide/figures/storage.png)

# 10. Why SQLite was useful, and why it was not the cluster backend

The bounded-memory implementation represented untouched hands as implicit zero rows and stored visited rows in SQLite. This let the complete hand model be represented without allocating its full arrays in RAM. It preserved float regrets, average sums, counters, checksums, and the serial random-generator state.

In local 50,000-iteration tests, an 8 MiB SQLite heap budget took 14.94 seconds with approximately 14.56 MB peak process RSS. A 64 MiB heap budget took 13.88 seconds with approximately 63.30 MB peak RSS. The runs matched the intended comparison checksums. The SQLite heap limit did not include all process memory or the operating system's file cache. [E5]

The model grew large despite a small cache: the 1.21-million-iteration database was about 2.35 GB. Later local observations recorded a 6.83 GB database. Sparsity is not permanent once most private hands are visited. Random row lookups, database page layout, transactional work, integrity scans, and filesystem behavior can dominate the arithmetic.

The user's cluster startup/import experience exceeded 30 minutes. That is an observed symptom, not a controlled diagnosis of shared storage, NFS, or hardware. The correction was to make native resident training independent of SQLite, allow a fresh in-RAM start, and improve the native checkpoint loader. There was no need to require a missing SQLite module merely to train a native checkpoint.

SQLite remains useful when genuinely bounded memory is the main requirement or for controlled legacy import. It is not used as a concurrently updated shared table by 128 training threads.

# 11. Parallelism: atomics alone are not a policy snapshot

## 11.1 The double-read normalization problem

Suppose a worker reads a regret row once to compute its positive-regret total, then reads it again to divide each entry by that total. If another worker changes the row between those reads, the resulting probabilities need not sum to one. Atomic float reads eliminate a C++ data race but do not make those two passes coherent.

The resident backend copies a complete row while holding its stripe lock, then normalizes the private copy. Updates to regrets, average sums, counters, and row checksum are also committed together under the appropriate lock. There are **4,096 lock stripes**, rather than one mutex per private hand. Different rows may collide on a stripe; this trades some contention for small synchronization overhead.

Never hold a row lock while evaluating a deal or multiplying a matrix. Copy the row, release the lock, perform the expensive work, and reacquire it only to apply the delta. The same-ID case must reuse the saved own-row snapshot when reading the opponent. Avoid inventing a two-lock protocol when individually coherent snapshots plus documented staleness are sufficient for the intended asynchronous algorithm.

## 11.2 Coherent does not mean current

Policies may become stale while a worker computes its values. Applying that update later is an asynchronous learning schedule. It is not the serial sequence with a faster evaluator. The current implementation explicitly calls this mode experimental.

Tests establish valid normalized snapshots, complete updates, same-row collision handling, counters, checkpoint integrity, and bounded fixture behavior. These tests do not prove the usual serial CFR convergence guarantee for the multiworker schedule. Select worker count using response improvement per wall time as well as raw iterations per second.

A user-reported natural-card cluster run completed ten million iterations with 128 workers in **15.53 seconds of compute**, approximately **643,895 iterations/s**, with about **1.01 seconds** of checkpointing. At two traverser worlds per iteration, that implies about 1.29 million sampled worlds/s during that particular run. The exact processor topology, cache state, and complete launch environment were not archived with the report. It is evidence of an observed run, not a reproducible 128-core scaling study or a joker throughput measurement. [U1]

## 11.3 Randomness and restart contracts

Serial mode persists the full `mt19937_64` state. A checkpoint must also preserve iteration, warm-up, action count, update/averaging counters, model identity, and all learned floats. Serial split continuation is tested byte-for-byte.

Parallel mode seeds each traverser world from the training seed, global iteration, and player. A deterministic hash avoids tying the chance stream to whichever worker happened to receive the task. This gives stable sample identities across different task partitioning and checkpoint boundaries. It does not fix the order in which stale updates are committed, so multiworker future rows are scheduling-dependent.

A parallel checkpoint must not silently resume through the serial sampler. The tool rejects that mode change. The prepared joker checks compare a 120-iteration learned one-row serial fixture against 47 iterations, save/load, and another 73. Every row byte, RNG state, and digest agrees. A separate two-worker fixture runs 80 iterations, saves, resumes 20, and verifies rows/counters; it does not demand byte equality with a differently scheduled run. [E10]

If resources are on several nodes, ordinary shared-memory locks and atomics do not span them. There is no MPI training implementation here. Independent seed jobs or parallel read-only evaluations are easier to distribute than inventing an unvalidated merge of independently trained regret tables.

# 12. Checkpointing and startup are part of the algorithm's usability

## 12.1 A checkpoint must identify the game

Persist rules, index version, action ordering, projection conventions, and sampling mode, not just arrays. A file with the right number of floats can still describe the wrong game. The joker identity includes the 54-card private deck, natural-only boards, legal-final-five substitution rule, two boards, 1/2/3 weights and eight-point scoop.

The native format checks metadata, row IDs and ordering, exact payload length, finite floats, nonnegative strategy sums, row counters, per-row checksums, and aggregate counts/digest. Checksums detect corruption and implementation mistakes; they are not cryptographic authentication.

Native checkpoints serialize native data structures with explicit compatibility checks. Do not promise arbitrary endian/ABI portability. The compact browser format, in contrast, explicitly encodes its header in little-endian byte fields and has a JavaScript reader tested against C++.

## 12.2 Quiescent, atomic saves

Stop or join workers at the checkpoint boundary. Stream the completed state to a unique temporary file, flush it with the intended durability policy, then atomically rename it into place and sync the directory. Never snapshot a table while its rows and counters are changing.

An operation lock prevents two writers from independently advancing one checkpoint path. A fresh-run command refuses an existing destination; resume requires one. An old lock filename is not itself proof that a live writer still holds the operating-system lock. Do not use unlinking lock files as a generic concurrency fix.

Tests should include truncation, trailing bytes, duplicate row IDs, altered data, missing rows, invalid counters, killed writers where applicable, and exact serial continuation. Checking only that a file can be opened leaves many ways to restart the wrong model.

## 12.3 Replace tiny reads and duplicate scans

The fast native loader reads up to **16,384 records per block**, or **14,286,848 bytes** with 872-byte records. It populates rows sequentially, validates record ordering, and then verifies learned rows in one parallel pass. Stage-specific progress reports allocation bytes, read bytes, and verified row counts. Avoid repeating the same full validation pass unnecessarily during construction or a verify command.

A recorded synthetic checkpoint had 262,144 stored rows, representing 228,589,568 bytes of row payload. Three sequential, warm/uncontrolled-cache trials gave these startup medians: [E6]

| Path | Seconds |
|---|---:|
| Old native loader | 1.1403 |
| New native loader, one validation worker | 0.9211 |
| New native loader, twelve validation workers | 0.5061 |
| Old SQLite import | 1.3681 |
| SQLite RAM-snapshot import | 1.7309 |
| SQLite streaming import | 1.4368 |

The RAM snapshot was slower in this warm-file test. Its rationale was to avoid unfavorable page-order access on other workloads, not a demonstrated universal speedup. Record negative results as carefully as favorable ones.

The user later reported native cluster loads of approximately **5.96-11.73 seconds** on learned natural checkpoints. One report read the full 5,239,986,648-byte row payload in 11.05 seconds and verified 6,009,159 rows in 0.22 seconds; another read 4,987,265,352 bytes in 5.56 seconds and verified rows in 0.20 seconds. These reports differ in payload, cache conditions, and checkpoint age and must not be treated as matched trials. They do show why the earlier 30-minute import experience was not an acceptable startup target. [U1]

## 12.4 Progress must not force a multi-gigabyte save

Reporting progress and saving a checkpoint are different operations. The prepared joker tool processes bounded progress chunks but saves only at the independent checkpoint cadence, completion, or handled stop.

The cluster wrapper defaults to one million iterations between progress messages and ten million between saves. It reports compute seconds and checkpoint seconds separately. For a slow single-worker run, reduce the progress interval. Scheduler termination signals request a quiescent save, and the job template leaves time before its hard limit.

A time budget should begin after startup if it is intended to describe learning time. Otherwise, a cold load can consume the entire budget and yield zero updates while looking like a timed training experiment.

# 13. Evaluate decisions without rewarding the search's noise

## 13.1 Freeze the policy and separate search from assessment

For each physically sampled hero hand, estimate all 105 action values against a frozen opponent policy using selection deals. Pick the best action on those deals. Then use fresh holdout deals to compare that fixed choice with the hero's frozen policy.

For hero hand $h$, selection-chosen action $a_h$, fresh action values $\widehat v_h$, and frozen hero policy $\sigma_h$,

$$
g_h = \widehat v_h(a_h)-\sum_a \sigma_h(a)\widehat v_h(a).
$$

Average these gains over independently sampled hero hands and report their standard error. Using common holdout worlds for the selected action and policy baseline makes the difference paired and often less noisy than subtracting unrelated estimates.

The native response evaluator integrates all 105 opponent actions within each sampled world. It still samples opponent cards and boards. Increasing only the number of outer hero hands does not make a weak inner search discover a difficult best response. The native selection seed is a fixed function of canonical hero ID and global evaluation seed, making the selected response a reproducible private-hand policy.

## 13.2 What a positive, small, or negative gain means

A responding policy selected by this procedure is a feasible deviation. Its true gain is no larger than the true best-response gain. A reliably positive result therefore demonstrates exploitable value, while a small result does not exclude a stronger undiscovered response.

A negative measured gain does not mean negative exploitability. Finite selection samples can choose an inferior response; independent holdout noise can also produce a negative estimate. A self-play value near zero is even less informative: symmetry alone often forces it for a weak symmetric policy.

For the symmetric two-player zero-sum profile, use the same convention throughout: exploitability is half of NashConv, the sum of the two unilateral best-response gains. A one-sided gain against a seat-shared symmetric policy is aligned with that convention. Do not compare a one-sided gain with an unlabelled two-sided sum.

The reported approximate 95% normal margin describes sampling uncertainty for the measured responding procedure. It is not an upper confidence bound on every unsearched deviation, search error, or compression error. Near a 0.01-point target, a margin of 0.0069 is substantial.

## 13.3 The recorded learning observations

The following table deliberately keeps evaluation provenance visible. Cluster rows before the archived four-billion export were reported in the conversation; their exact settings are not all recoverable. They are useful history, not a matched statistical experiment. [U1, E7]

| Natural training iterations | Reported gain | Approx. 95% margin | Qualification |
|---:|---:|---:|---|
| 10 million | 2.0162 | 0.0666 | User-reported; exact probe settings not archived here |
| 221,700,669 | 0.5978 | 0.0294 | User-reported; complete probe settings not archived |
| 1 billion | 0.1584 | 0.0227 | User-reported initial probe |
| 1 billion | 0.2467 and 0.2519 | 0.0105 and 0.0113 | User-reported stronger checks; full settings not preserved |
| 4 billion | -0.0280 | 0.0228 | Settings uncertain; not a convergence certificate |
| 4 billion | 0.07868 | 0.00688 | User-reported full policy; seed 456, selection 1,000 / holdout 2,000 |
| 4 billion, compact policy | 0.04094 | 0.00658 | Locally recorded; 500 heroes, 1,000 / 2,000, seed 456 |

The strong four-billion full-policy reference and compact-policy evaluation are recorded together with strategy identity in `experiments/top4-4b/summary.json`. The full reference's hero-hand count is not stated there; do not silently fill it in from the compact run. The compact policy's favorable result is not proof that removing probability mass improves strategy quality in general.

If the approximately 0.25-at-one-billion and 0.0787-at-four-billion observations are treated as comparable, a fitted power law gives an exponent about 0.834 and reaches a measured gain of 0.01 near **47.5 billion iterations**. A square-root decline would instead suggest approximately **247.6 billion**. This large difference illustrates extrapolation risk; neither is a measured requirement or a confidence interval. Stronger probes and new checkpoints are needed before budgeting the tail. The joker game has no corresponding full-run learning curve yet.

# 14. Compress a strategy for a browser, not a training state

## 14.1 Preserve the policy, discard the learning machinery

A trainer does not need regrets, visit counters, RNG state, or a resumable solver. It needs private-hand policy lookup and an evaluator. The implemented natural-card export stores **eight bytes per canonical hand**, plus a 64-byte header: 48,073,336 bytes, approximately **45.85 MiB**.

An eight-byte record is 108 times smaller than a resident 864-byte row, ignoring the small header. This reduction discards learning state and approximates the policy; it is not lossless checkpoint compression and cannot resume training.

Each record contains four `(action ID, weight byte)` pairs. The action ID represents an **action orbit under the hand stabilizer**, not necessarily one physical arrangement. Pool the full policy mass of each orbit, keep the four largest groups, and expand a group's deployed probability uniformly across its equivalent actions.

Keeping four arbitrary physical actions can break suit invariance. A policy might then appear to prefer spades over hearts in a hand where the player has no meaningful way to distinguish them. Compression must preserve the same symmetry constraints as training.

## 14.2 Keep original retained mass observable

For retained group probabilities $m_i$, quantize their original masses near $255m_i$, with a total target near $255\sum_i m_i$. The implementation uses floors plus largest remainders. A zero-weight slot is encoded with action ID 255 and weight zero. Extremely small retained groups can disappear after quantization.

At lookup, normalize the retained byte weights to obtain a probability distribution, then spread each group's mass over its orbit. The sum of bytes divided by 255 provides an approximate retained-mass diagnostic. If weights were first renormalized to sum to 255 regardless of discarded mass, this diagnostic would falsely look like 100% retention for every hand.

The four-billion natural export had these recorded diagnostics: [E7]

| Quantity | Result |
|---|---:|
| Canonical rows with no training visits | 0 |
| Physically weighted retained mass | 92.8041% |
| Minimum retained mass of any hand | 9.6911% |
| Physically weighted L1 policy difference | 0.14510 |
| Payload CRC32 | `a830153c` |
| Source iteration count | 4,000,000,000 |

A good mean hides severe tails: the worst retained hand had only about 9.7% of its original probability mass represented. Show per-hand retention, inspect low-retention cases, and evaluate the deployed compressed policy itself. Larger records, adaptive storage, or a larger action-group budget may be worthwhile if tail errors matter.

## 14.3 Version every interpretation

The header/manifest identify format, row count, record size, action ordering, card encoding, rules, index, projection/encoding, source iteration count and table digest. Header/payload CRCs catch corruption. Validation rejects wrong rules, wrong sizes, duplicate or invalid action groups, invalid probability totals, and incompatible encodings.

Publish the binary before its matching manifest when updating a deployment. The browser checks integrity before switching strategies. Include the payload identity in the download URL to avoid serving a stale binary under a new manifest. Keep the old mode active if loading fails.

The eight-byte record contains no all-action EV table. Those values are computed on demand in the browser. A complete table of 105 two-byte EVs for every natural hand alone would be **1,261,923,390 bytes**, before uncertainty, metadata, or policy storage. That is a different deployment and statistical budget.

# 15. Browser feedback is an estimated decision aid

The trainer runs simulation in a worker so the page remains responsive. A new job ID and cancellation generation prevent a stale calculation from overwriting the next hand. Physical hero cards block both opponents and boards. The actual revealed showdown is sampled separately from the deals used to grade the decision.

The browser estimates all 105 hero arrangements during selection, but **samples an opponent arrangement** from its policy rather than integrating the entire mixture as the native response evaluator does. The algorithms therefore have different variance and cost. The UI's quick setting is 128 selection + 512 holdout deals; the detailed setting is 500 + 2,000.

The requested labels are `GTO solution` and `GTO arrangement`, but the underlying result remains a sampled comparison against the loaded approximate policy. The trainer explains that limitation. Its result buttons mean:

- **You picked the best solution:** the chosen arrangement equals the comparison selected by this search. It is not proof of global optimality.
- **Good enough:** the comparison has not established a positive EV advantage beyond the estimated margin. The arrangement can still be poor because search or estimation may miss its defect. This category also covers cases where the user's choice outperforms the selected comparison on holdout deals.
- **Mistake:** estimated improvement from switching is greater than the approximate 95% margin, against the opponent model being used. This is statistical evidence, not a mathematical proof of exploitability or a certified solver error bound.

Demo mode uses uniformly random legal arrangements until the trained strategy is loaded. It must not silently imply equilibrium play. Strategy frequency alone is not a decision-error score: a rare arrangement can be close in EV, and a high-frequency action is not an independent certificate.

Show row points separately on each board, with scoop contributions visible outside row scores. In multiway practice, opponent seat scores are comparisons against the hero. The combined-opponents running counter is the negative of the hero total; it is not a complete leaderboard including opponent-versus-opponent transfers. Running scores are realized outcomes, not decision EV. Current session counters persist across New hand and Clear, but are not saved across a page reload; loading a new strategy resets the session.

# 16. Why the heads-up strategy extends to this multiway game

This reduction is exact under the specified rules, not merely a small card-removal approximation. Let $f(a,h,H_j,B)$ be the pairwise payoff against opponent $j$, including that pair's six-row scoop. The hero's total is the sum of these payoffs.

Condition on the hero's private hand. If each opponent uses the same private-hand-only policy, each opponent-and-board marginal matches heads-up play. Linearity of expectation gives, for $m$ opponents,

$$
\mathbb{E}[U_m(a)\mid h] = m\mathbb{E}[U_1(a)\mid h].
$$

This applies to every arrangement, so the best-response ranking is unchanged. A symmetric heads-up equilibrium therefore supplies a multiplayer equilibrium under these rules. Even against a fixed approximate common policy, the EV-scaling statement still holds. An approximation's absolute deviation gain in total points can scale by the number of opponents.

Opponents' hands do not have to be independent. They are correlated by dealing without replacement. Those correlations change joint outcomes and variance, not the marginal expected pairwise scores. In the joker variant, after conditioning on a particular pair of private hands, the remaining unseen private draws are exchangeable over natural-card labels; integrating them out leaves the same uniform legal natural-board marginal. The private-only joker rule therefore does not itself break the reduction.

The argument fails if arrangements can use extra exposed cards, different multiway/global bonuses, collusion or shared information, opponent-specific nonidentical policies in a claim about one repeated policy, or a risk-sensitive objective instead of expected additive points. It also does not let one optimize rows separately: the six-row scoop remains nonlinear inside each pair's payoff.

# 17. Add jokers without searching quadratically in the hot loop

## 17.1 The exact joker rules

There are two physical jokers in the private 54-card deck. Deal all private hands without replacement, then draw boards only from remaining natural cards. For a chosen final five, each joker may become any natural card that produces five distinct natural cards and an ordinary poker ranking. Five of a kind is forbidden.

Only the chosen five restrict substitution. A replacement can match a card in another row, an opponent's hand, the other board, or a board card omitted from this five. It is re-optimized independently for every row and board.

A useful targeted test is bottom `Joker, Ks, 2h, 3h` against `As Qs Js Ts 9d`. The legal Omaha five can be `Joker Ks Qs Js Ts`, with the joker becoming `As`. The actual `As` on the board is omitted and does not block this substitution. Globally excluding every dealt card would incorrectly reject the royal flush.

## 17.2 Precompute legal completions

A naive one-joker five evaluates up to 48 natural replacements. With two jokers and three natural cards, it may enumerate 1,176 unordered replacement pairs. Repeating those searches across private pairs, board triples and millions of sampled worlds would be expensive.

Instead, precompute exact universal completion values:

| Chosen natural subset | Jokers | Number of subsets | Stored value |
|---|---:|---:|---|
| Four natural cards | 1 | 270,725 | Best legal completed five |
| Three natural cards | 2 | 22,100 | Best legal completed five |

At eight bytes per rank, the two arrays total **2,342,600 bytes**, or **2.23 MiB**. Index a sorted natural subset by its combinatorial number-system rank: for sorted IDs $c_0<\cdots<c_{k-1}$,

$$
\operatorname{index}(c) = \sum_{i=0}^{k-1}\binom{c_i}{i+1}.
$$

Build the one-joker table by enumerating all 2,598,960 legal natural five-card hands once. Rank each five, remove each of its five cards in turn, and maximize the corresponding four-card table entry. Then enumerate the four-card subsets, remove each card, and propagate their completion maxima into the three-card/two-joker table.

This performs about 13 million first-stage maximum updates and about 1.08 million second-stage updates. Every stored rank comes from a legal natural five, so duplicate substitutions and five of a kind cannot appear. The tables are read-only after thread-safe initialization; workers do not maintain separate copies.

The independent reference evaluator still explicitly enumerates substitutions and uses the slower reference ranker. Never validate a completion table by reconstructing the same recurrence with the same fast ranker and calling that an independent oracle.

## 17.3 Reuse the row decomposition

For a pair of private cards, its Hold'em-style middle value equals the maximum of: best board with the first card, best board with the second card, and the pair's best value with a board triple. That covers final fives using zero, one, or two private cards. It is particularly convenient for joker-containing pairs because those top and Omaha-pair values are already cached.

Natural-only hands use the existing natural evaluator. Joker-containing hands use the completion tables for selected fives involving a joker. The arrangement count, 63-part structure and point-matrix kernel remain unchanged.

## 17.4 Joker indexing and measured cost

A seven-card private hand contains zero, one, or two jokers. Its natural-card suit quotient therefore has respectively 7, 6, or 5 natural cards. The dense blocks contain 6,009,159 + 962,988 + 134,459 = **7,106,606 canonical rows**, representing **177,100,560** physical seven-card hands. A one-joker class has an additional factor of two in its physical multiplicity, because either physical joker can be present. The two-joker class contains both and requires action symmetry under their exchange.

The local Release benchmark used an Intel i7-8850H, 30,000 inputs per case, seed 456, and the median of three warmed passes. Input generation was excluded. Full-deal timings include two players, two boards and the complete scoring matrix, but exclude CFR updates, canonicalization and checkpointing. [E8]

| Full evaluation/scoring case | One thread, deals/s | Four threads, deals/s |
|---|---:|---:|
| Original natural evaluator | 16,968 | 84,858 |
| Joker implementation, zero jokers | 16,899 | 74,675 |
| One joker forced into hero hand | 13,984 | 58,232 |
| Both jokers forced into hero hand | 12,654 | 53,311 |
| Actual 54-card private-deal mixture | 15,136 | 67,881 |

Completion-table construction took about **0.21-0.22 seconds**. The actual mixture cost approximately **1.12x** the natural evaluator/scoring time on one thread and **1.25x** on four. Thread scheduling, cache state and host load contribute variation; for example, some individual microbenchmarks do not scale monotonically with joker count. Do not turn these local rates into a prediction of 128-core training speed or convergence.

![Measured full-deal evaluation/scoring throughput. Local benchmark only; not training iterations per second.](guide/figures/joker-throughput.png)

# 18. Validation as an implementation tool

The test strategy evolved alongside the solver. Each optimization needed a reference that could disagree with it for the right reason.

| Layer | Independent or adversarial check |
|---|---|
| Natural row evaluation | Enumerate permitted fives with reference high ranking |
| Complete arrangement | Construct the chosen rows directly from card indices |
| Matrix assembly | Direct six-row scoring, including strict ties/scoops |
| Action enumeration | 105 distinct disjoint partitions, complete coverage |
| Canonical index | Burnside count, rank/unrank, physical orbit totals |
| Policy mapping | All suit permutations, input-card permutations, orbit projection |
| Learning update | Direct finite normal-form regrets and averages |
| Tiny-game convergence | Independent linear program and exact best response |
| Resident concurrency | Same-row collisions, coherent normalized snapshots, counters |
| Restart | Raw row bytes, RNG state, metadata and corruption cases |
| Joker completion | Explicit legal substitutions, including omitted/outside cards |
| Cluster scripts | Fake executable records exact flags and paths with spaces |
| Source package | Fresh extraction, build and tests with bundled PokerLibrary |

A two-private-type/three-action fixture has nine pure strategies per player, so an independent 9 x 9 normal-form LP is manageable. One recorded fixture had exact value -3; after 200,000 iterations, its learned value was -2.999972917 and exact exploitability approximately 0.00001578125. This fixture is not the symmetric natural-card game, whose self-play value is zero by symmetry. [E1]

A 24-card poker deck is not automatically a tiny exact reference: it already has 346,104 seven-card hands. Choose an explicitly small type/action game whose entire chance law and best responses can genuinely be enumerated.

AddressSanitizer and UndefinedBehaviorSanitizer complement numerical oracles; they do not replace them. Resident/native ThreadSanitizer checks are recorded in the earlier validation logs. The new joker fixture was additionally built and tested with GCC 15 and strict warnings, alongside Apple Clang. This exposed and corrected several pre-existing misleading-indentation warnings in included helper code. Compiler compatibility is distinct from actually running on the cluster's operating system and scheduler.

For a floating-point optimization, first ask whether the algorithm is intended to be unchanged. Caching, serialization and serial restart can often be checked byte-for-byte. Changing the update schedule, averaging weights, or asynchronous ordering needs a different stated reference; demanding the old bytes is then inappropriate, but a similar final win rate is insufficient validation.

# 19. A practical reproduction path

Build correctness in this order: rules and actions, independent evaluator, cached parts, complete payoff matrix, canonicalization and action maps, direct learning-update fixture, exact small game, controlled storage, then parallelism. A faster kernel will only train the wrong game faster if these layers are not independently checked.

The prepared package contains complete PokerCFR and sibling PokerLibrary sources. It deliberately includes all CMake tool source files to avoid the earlier failure where configuration referenced a missing `tools/cfr_razz.cpp`. A new build directory also avoids accidentally reusing a CMake cache pointing at an older checkout.

For the joker variant, from `PokerCFR`:

```bash
bash taiwanese/cluster/joker/build.sh
THREAD_COUNTS="1 32 64 128" bash taiwanese/cluster/joker/benchmark.sh joker-benchmark
```

On one appropriately allocated shared-memory node, a first full-resolution stage is:

```bash
THREADS=128 bash taiwanese/cluster/joker/train.sh new joker.twres 1000000000
bash taiwanese/cluster/joker/evaluate.sh joker.twres joker-eval-1b-seed456 456
bash taiwanese/cluster/joker/evaluate.sh joker.twres joker-eval-1b-seed123 123
```

Continue using an additional-iteration count:

```bash
THREADS=128 bash taiwanese/cluster/joker/train.sh resume joker.twres 1000000000
```

These are reproduction instructions, not a record that a billion joker iterations were run. The prepared default response uses 500 hero hands, 1,000 selection deals and 2,000 holdout deals. The script records exact command lines, policy/source information available from the checkpoint, seed, and CSV observations. Transfer the small result directories; leave the multi-gigabyte checkpoint on the cluster.

Use explicit `new` versus `resume`; refuse accidental overwrites and missing inputs. Keep build paths independent of the natural-card tool. Make SQLite optional for legacy imports, not an incidental dependency of the full resident run. Print the expected row count and memory geometry after building. The included Slurm file is a template, not a submitted job, and requests one 128-CPU node with 32 GiB. Account, partition, topology and filesystem behavior still require local verification.

The complete package at source snapshot 8cd0e35 was extracted into a clean temporary directory and its own build script compiled the solver and passed all four joker test groups. The learned serial fixture, parallel resume, CLI cadence and script-argument tests were exercised; no production joker checkpoint was generated. [E10]

# 20. Lessons worth carrying to another solver

1. **Write a testable rules contract.** Specify timing of information, legal actions, board sharing, ties, bonuses, and wildcard legality before creating a checkpoint format.
2. **Exploit reusable evaluation parts before changing the learning rule.** Here the 63-part cache and 1,715 comparison tables supplied large gains without approximating the game.
3. **Measure the actual bottleneck.** Matrix assembly initially cost much more than ranking. Later startup and storage dominated acceptable turnaround.
4. **Separate exact symmetry from abstraction.** Suit quotienting preserves the game; arbitrary modulo buckets do not. Stabilizer action projection is part of that exactness.
5. **Derive shared-table update weights.** A generic tree's traversal factors cannot be copied unquestioningly into a simultaneous seat-shared learner.
6. **Do not confuse independent atomics with coherent state.** Normalize one copied row, and commit its associated counters/checksum consistently.
7. **Define what restart promises.** Serial byte equality and asynchronous sample provenance are different contracts, both useful when stated honestly.
8. **Preserve unfavorable measurements.** Warm-file SQLite snapshots were slower; conditional batches reduced hand coverage; weak response searches understated remaining gains.
9. **Treat deployment as a new model.** Quantization, truncation and orbit expansion can change the opponent policy; evaluate that actual deployed object.
10. **Log enough to compare runs later.** Iterations, update count, policy view, rule/index identity, training seed, probe seed, all sample counts, thread mode, compute/save/load time and table digest should travel with every result.
11. **Make independent small failures cheap.** A 9 x 9 LP, a one-row collision test, a malformed checkpoint and an omitted-card joker case are more diagnostic than a billion-iteration mystery.
12. **Keep the claim narrower than the evidence.** A complete representation, a fast evaluator, a successful cluster run and an equilibrium certificate are four different achievements.

# Appendix A. Source map

Paths below are relative to the PokerCFR repository unless explicitly prefixed with PokerLibrary.

| Concern | Entry points |
|---|---|
| Natural rules, parts, scoring | `taiwanese/Taiwanese.h` |
| Dense natural index and mappings | `taiwanese/TaiwaneseIndex.h` |
| Canonical and shared game adapters | `taiwanese/TaiwaneseCanonicalGame.h`, `taiwanese/TaiwaneseSharedGame.h` |
| Shared and conditional update kernels | `cfr/SimultaneousUpdate.h` |
| Generic MCCFR infrastructure | `cfr/MCCFR.h` |
| Bounded SQLite backend | `taiwanese/TaiwaneseDiskSolver.h` |
| Row/checkpoint definitions | `taiwanese/TaiwaneseCheckpoint.h` |
| Resident serial/parallel backend | `taiwanese/TaiwaneseResidentSolver.h` |
| Natural resident CLI | `tools/cfr_taiwanese_resident.cpp` |
| Compact natural policy format | `taiwanese/TaiwaneseTop4.h`, `taiwanese/TOP4.md` |
| Joker evaluator and reference | `taiwanese/TaiwaneseJoker.h` |
| Joker index and game | `taiwanese/TaiwaneseJokerIndex.h`, `taiwanese/TaiwaneseJokerGame.h` |
| Joker read-only response | `taiwanese/TaiwaneseJokerResponse.h` |
| Joker CLI and cluster workflow | `tools/cfr_taiwanese_joker.cpp`, `taiwanese/cluster/joker/` |
| Browser core, worker, UI | `web/src/taiwanese-core.js`, `web/src/taiwanese-worker.js`, `web/src/taiwanese-app.js` |
| Natural rankers | `PokerLibrary/EvaluatorHigh.h` in the sibling repository |

The natural C++/JavaScript card encoding is suit times 13 plus rank, suits `shcd` and ranks `A23456789TJQK`. Do not accidentally reuse another package's 2-through-A or different-suit-order IDs. The general PokerLibrary JavaScript calculator has different internal conventions. Cross-language fixtures are required when bridging them.

# Appendix B. Evidence ledger and limitations

The guide synthesizes source code and archived measurements. It does not rerun expensive training or treat planning documents as new measurements. Read older experiment files as historical snapshots: a statement such as "cluster not yet run" may have been true at that date and later superseded by a user report.

- **[E1] Natural evaluator, matrix, index, and tiny LP results:** `taiwanese/README.md`, especially its benchmark table and reference-validation sections; `tests/test_taiwanese.cpp`, `tests/test_taiwanese_index.cpp`, `taiwanese/check_toy_lp.py`. Historical local timings are reported at their recorded precision, not newly benchmarked for this guide.
- **[E2] Sampled action/full-mixture comparison:** `taiwanese/experiments/2026-12-12-full-mixture.json`. Intel i7-8850H, Apple Clang 16 Release, one thread, 256 modulo buckets. Not full-resolution strength or cluster timing.
- **[E3] Conditional batches and policy views:** `taiwanese/experiments/2026-12-12-conditional.json` and its CSV directory. Matched baseline copies, approximately 60-second learning budgets; startup excluded; some competing desktop I/O noted. Policy diagnostics are read-only.
- **[E4] Early full-resolution coverage:** `taiwanese/experiments/2026-12-12-disk-1210000.json`. Records sparse visit histogram and a specific independent response probe.
- **[E5] Bounded-memory storage:** `taiwanese/experiments/2026-12-12-disk-solver.json`. Fresh-process RSS measurements are macOS bytes. SQLite heap budgets are not process RSS limits.
- **[E6] Native startup:** `taiwanese/experiments/startup-v2.json` and `startup-v2/warm-file-results.json`. Synthetic 262,144-row payload, three warm/uncontrolled-cache trials. Not a cold full-size cluster experiment.
- **[E7] Four-billion natural compact export:** `taiwanese/experiments/top4-4b/summary.json` and `response-seed456.csv`. Full-policy reference is explicitly user-reported; compact response and retention diagnostics are recorded locally. Source digest `17564566207396719610`; payload CRC `a830153c`.
- **[E8] Joker evaluator benchmark:** `taiwanese/experiments/joker-evaluator-2026-12-13/`. Local Intel i7-8850H, Apple Clang 16 Release, 30,000 inputs per case, median of three warmed passes, sequential one/four-thread runs. Includes raw JSON and source hashes. Not CFR training throughput.
- **[E9] Resident/concurrency validation:** `taiwanese/experiments/2026-12-12-resident.json`, native/resident tests, and `PARALLEL_PLAN.md`. Historical roadmap text is not a measurement of completed 128-core scaling.
- **[E10] Full-joker preparation:** `taiwanese/experiments/joker-full-preparation-2026-12-13.json`, `tests/test_taiwanese_joker.cpp`, CLI/script tests, and `taiwanese/cluster/joker/README.md`. Only tiny learned fixtures and package/build checks, no full joker solve.
- **[U1] User-reported cluster observations:** the project conversation supplied the 128-worker ten-million-iteration timing, approximately 6-12-second native loads, and intermediate natural response gains. Those earlier raw command transcripts were not independently archived as benchmark files. They lack enough metadata for a controlled scaling/convergence comparison. The four-billion strong reference is separately preserved in [E7].

The JSON accompanying this guide records the numeric tables and provenance used for its figures. It is a convenience index, not a replacement for the original logs.

# Appendix C. Algorithmic references

These references explain the general algorithms. They do not establish the correctness or convergence of this implementation's asynchronous schedule.

- **[R1]** Martin Zinkevich, Michael Johanson, Michael Bowling and Carmelo Piccione. *Regret Minimization in Games with Incomplete Information*. NeurIPS, 2007. [Paper](https://papers.neurips.cc/paper_files/paper/2007/file/08d98638c6fcd194a4b1e6992063e944-Paper.pdf).
- **[R2]** Marc Lanctot, Kevin Waugh, Martin Zinkevich and Michael Bowling. *Monte Carlo Sampling for Regret Minimization in Extensive Games*. NeurIPS, 2009. [Paper](https://proceedings.neurips.cc/paper/2009/file/00411460f7c92d2124a67ea0f4cb5f85-Paper.pdf).
- **[R3]** Oskari Tammelin. *Solving Large Imperfect Information Games Using CFR+*. 2014. [arXiv:1407.5042](https://arxiv.org/abs/1407.5042).

Code: [PokerCFR](https://github.com/HAWinther/PokerCFR) and [PokerLibrary](https://github.com/HAWinther/PokerLibrary). The rule specification in Section 2 and the joker interpretation in Section 17 are the implemented project rules; changing either requires a new game identity and validation.
