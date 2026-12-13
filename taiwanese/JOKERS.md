# Two-joker Taiwanese: native implementation and evaluator benchmark

Rules confirmed on 2026-12-13:

- Seven private cards come from 52 natural cards plus two physical jokers.
- Both five-card boards use only remaining natural cards.
- Each joker becomes the best legal natural card within the chosen final five.
  The five must contain distinct physical cards. Five of a kind is not allowed.
- A replacement may match a card outside that chosen five, including an omitted
  board card, another row, an opponent's card, or the other board. Optimization
  is independent for every row and board.
- Top/middle use the best five from their hole cards plus the board; bottom uses
  exactly two of four hole cards and three board cards. Weights 1/2/3 and the
  pairwise six-row scoop of 8 remain unchanged. All 105 arrangements are legal.

## Implementation

`TaiwaneseJoker.h` uses physical IDs 0..51 with the existing shcd/A23456789TJQK
encoding, and 52/53 for jokers. The natural evaluator is unchanged. Exact lookup
completion tables cover all 270,725 four-natural-card subsets with one joker and
22,100 three-natural-card subsets with two jokers. Initialization enumerates all
legal natural fives and propagates maxima to their four-card subsets, then from
those to three-card subsets. No strength abstraction is introduced. The tables
are immutable after thread-safe initialization and take 2,342,600 bytes (2.23 MiB).

The independent reference evaluator enumerates every legal replacement and every
permitted chosen five, using PokerLibrary's reference high ranker. It does not
use completion tables or the optimized row cache.

`TaiwaneseJokerIndex.h` has 6,009,159 zero-joker, 962,988 one-joker and 134,459
two-joker suit-canonical hands: **7,106,606 rows**, representing 177,100,560 physical
seven-card hands. Natural IDs occupy the first block but are still part of a
separate game. Stabilizer projection includes exchange of two interchangeable
jokers, so physical joker labels cannot create different legal policies.

`TaiwaneseJokerGame.h` reuses the existing simultaneous CFR update and native
resident/checkpoint backend. Full row storage is **6,140,107,584 bytes (5.72 GiB)**,
plus evaluator, index, locks and other overhead. Allow at least the default
8192 MiB table budget and extra process headroom. The game identity explicitly
includes joker rules and index version; natural-card checkpoints are rejected.

## Build and benchmark, without training

Run from PokerCFR with PokerLibrary available alongside it:

```bash
cmake -S . -B build-cluster -DCMAKE_BUILD_TYPE=Release -DCFR_BUILD_DISK_SOLVER=OFF
cmake --build build-cluster --target cfr_taiwanese_joker test_taiwanese_joker -j 16
ctest --test-dir build-cluster -R taiwanese_joker --output-on-failure
./build-cluster/cfr_taiwanese_joker benchmark --samples 100000 --threads 1
./build-cluster/cfr_taiwanese_joker benchmark --samples 100000 --threads 128
```

`benchmark` never constructs a solver or trains. It reports initialization
separately and takes the median of three warmed passes per case. Inputs are
prepared before timing. Cases include the same natural deals as the original
evaluator, forced one/two-joker hero hands, and the actual 54-card private-only
joker distribution. The full-deal metric evaluates both players on both boards
and builds the 105 x 105 scoring matrix. It excludes CFR updates, canonicalization,
checkpoint I/O, and convergence; these rates do not predict training throughput.

Local Release benchmark, Intel i7-8850H (6 physical / 12 logical cores), 30,000
inputs per case, seed 456:

| Evaluator/scoring case | 1 thread, deals/s | 4 threads, deals/s |
|---|---:|---:|
| Original natural-card evaluator | 16,968 | 84,858 |
| Joker variant, no jokers dealt | 16,899 | 74,675 |
| One joker in hero's hand | 13,984 | 58,232 |
| Both jokers in hero's hand | 12,654 | 53,311 |
| Actual 54-card mixture | 15,136 | 67,881 |

The actual mixture was 1.12x / 1.25x the original elapsed evaluation/scoring time.
Initial completion-table construction took 0.21-0.22 seconds. Multithreaded rates
can vary with load, scheduling and cache state; measure the cluster directly.
Raw JSON and reproduction metadata are in
`experiments/joker-evaluator-2026-12-13/`.

## Native operations and validation boundary

The tool provides `info`, `benchmark`, `train-new`, `train`, `verify`, and `response`;
run `help` for options. Training is always an explicit command and uses a separate
checkpoint. Fresh training refuses an existing destination. Resume validates the
full checkpoint. Multiple training threads require explicit `--parallel`; this
inherits the existing experimental stale-policy behavior, not serial equivalence.
`--rows` and `--first-id` select validation windows, never a full-game solution.

`response` freezes the average policy, integrates all opponent actions on sampled
conditional deals, selects a response on one sample and evaluates it on independent
holdout deals. It reports gain/SE and can write a new CSV. This is a measured response
lower bound, not a convergence certificate.

Tests cover targeted and random independent replacement oracles; all 105 sets on
zero/one/two-joker deals; natural-card equivalence; Omaha constraints; omitted board
cards and outside-card independence; different optimal substitutions on the two
boards; ties/scoops through shared scoring; physical dealing probabilities; dense
index boundaries/round trips; all 24 suit permutations and all 7! input permutations
on symmetry cases; joker identity exchange; nonuniform canonical policies against
terminal utilities; a zero-iteration checkpoint round trip with cross-variant rejection; exact byte-for-byte
serial restart of learned one-row fixtures; and a two-worker parallel resume smoke test.
Only tiny validation fixtures learn during these tests, never a full-resolution strategy.

## Trained export and browser deployment

A supplied full-resolution average strategy from **5,000,000,000 iterations** is
installed in the local website's `taiwanese-data/joker/`. Source digest:
`839384857592616064`; record CRC32: `f1ece86e`. The compact file is 56,852,912 bytes
(54.22 MiB), with no unvisited rows and physical-weighted retained mass 93.8818%.
Its two supplied 500-hero response probes report gains 0.0395791 +/- 0.0066194
(seed 456) and 0.0419755 +/- 0.0059026 (seed 123), using approximate 95% margins.
These remain measured-response lower bounds, not convergence certificates.

The browser trainer now has Natural cards and Two jokers options. Each uses a
separate file format and strategy, checked by rules, size, identity and CRC.
Switching variants cancels pending grading, unloads the previous strategy and
resets the score. Custom hands accept `J1` and `J2`. Jokers are visibly marked,
boards remain natural-only, and both one- and two-opponent practice are supported.

The browser uses exact category completion within each chosen five rather than
the native lookup table. Tests compare 48 full native/browser action-pair payoff
matrices, 900 native rank orderings, and independent exhaustive substitutions,
including forbidden five of a kind and an omitted board card reused by a joker.
See [format and installation](TOP4.md) for the full browser contract.

## Full-solve preparation

The complete single-node workflow is in [cluster/joker/README.md](cluster/joker/README.md),
including build/checks, a cluster evaluator benchmark, explicit fresh/resume commands,
strong response evaluation with small transferable reports, and an unsubmitted Slurm
template. Progress reporting is independent of checkpoint saves. The suggested first
stage is one billion iterations, followed by evaluations with seeds 456 and 123.
