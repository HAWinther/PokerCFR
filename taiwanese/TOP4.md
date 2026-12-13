# Experimental top-four strategy and browser trainer

The browser supports natural-card and two-joker variants, with separate trained exports. Until a trained
export is installed it explicitly uses a **random-opponent demo**, with no GTO claim.
The full training checkpoint stays on the cluster. Deployment needs two files totalling
48,073,336 bytes for natural cards or 56,852,912 bytes for two jokers, plus a small manifest (about 46 or 54 MiB before HTTP compression).

## Export and test on the cluster

Build the updated `cfr_taiwanese_resident`, then use a completed immutable checkpoint:

```bash
./build-cluster/cfr_taiwanese_resident export-top4 fresh.twres export-final

./build-cluster/cfr_taiwanese_resident response-top4 export-final/strategy.bin \
  500 1000 2000 --eval-seed 123 --csv top4-seed123.csv
./build-cluster/cfr_taiwanese_resident response-top4 export-final/strategy.bin \
  500 1000 2000 --eval-seed 456 --csv top4-seed456.csv
```

The export directory must be new. Export reads the full checkpoint once, writes only the
average policy and emits `manifest.json` last. It reports physically weighted retained
probability and L1 distance from the suit-projected full average, minimum retained mass,
unvisited rows, and canonical-row tail-mass counts in bins <=1%, <=5%, <=10%, <=25%, >25%.
Compare compressed response scores with full-checkpoint scores using identical seeds and
sampling budgets. A response gain remains a lower bound, not a certificate. Evaluate each installed strategy independently; a completed export does not certify convergence.

## Install later without rebuilding the trainer

Copy `strategy.bin` and `manifest.json` into `web/taiwanese-data/` (or the main PHP
website's `taiwanese-data/`). Install the joker variant in `taiwanese-data/joker/` instead; see [joker export commands](cluster/joker/README.md#export-the-top-four-and-evaluate-the-exported-strategy). Publish the binary first and manifest last. The browser
checks versions, rules, source identity, length and CRC before switching modes; a mixed
or corrupt pair fails rather than silently selecting a different strategy. Manifest
fetching bypasses caching and the binary URL includes its checksum as a cache key.

The browser asks before downloading the approximately 46 MiB natural strategy or 54 MiB joker strategy. Use the Cards selector before loading; each variant has its own matching strategy. Switching variants cancels pending grading, unloads the previous strategy, deals a new hand and resets the running score. Alternatively,
choose both files with **Load local strategy** for a private preview. Strategy lookup,
showdowns and EV calculations run on the device; loading local files does not upload them.
To restore the demo, use the tracked `status: not-installed` placeholder manifest.

Do not deploy purely on the strength of small file size. Inspect retention diagnostics
and rerun stronger response probes; four entries can lose substantial probability. If
compression degrades the policy too much, change the deployment representation before
labelling the trained mode ready.

## Exact v1 record and indexing contract

Native cards use `suit*13+rank`, suits `shcd`, ranks `A23456789TJQK`. This differs from
the existing JavaScript equity engine. The browser implements the same suit-mask DP rank,
input-to-canonical mapping and 105 top/middle lexicographic action order as PokerCFR.

A 64-byte little-endian header precedes 6,009,159 eight-byte records. Header offsets:

| Offset | Field |
|---|---|
| 0 | Eight ASCII bytes `TWTOP4v1` |
| 8 / 12 / 16 | uint32 row count / action count / record bytes |
| 20 | uint32 CRC32 of record payload |
| 24 / 32 | uint64 source iterations / source table digest |
| 40 / 44 | uint32 boards=2 / scoop=8 |
| 48..50 | uint8 row weights=1,2,3 |
| 51 / 52 / 53 | uint8 index version / action version / natural-card orbit encoding=1 |
| 54..59 | Reserved zero bytes |
| 60 | uint32 CRC32 of header bytes 0..59 |

Each record is four `(representative action ID, byte weight)` pairs. Empty entries are
`(255,0)`. Nonempty weights sum to 1..255. The weight sum divided by 255 approximates the
original retained mass; decoding renormalizes by the sum. Largest-remainder allocation
quantizes original group mass, not already-normalized top-four frequencies.

**Four suit-equivalence groups, not four arbitrarily suit-labelled moves:** policies
must remain invariant under stabilisers of the private hand. The exporter pools each
action orbit, keeps the four largest groups (deterministic action-ID tie breaks), and
stores group mass. The reader expands each group uniformly over equivalent arrangements
before mapping back to the player's cards. A group can therefore represent several
physical arrangements. This keeps the eight-byte budget without introducing suit bias.

## Joker v1 format and evaluator

The joker format uses magic `TWJTOPv1`, manifest format `taiwanese-joker-top4-v1`,
7,106,606 rows, and index version `joker-suit-multiset-dp-v1`. The first 6,009,159
rows have no jokers, the next 962,988 have one, and the final 134,459 have two.
Private IDs 52 and 53 are interchangeable jokers. Header bytes 54, 55 and 56 are
2 (private jokers), 1 (natural-only boards) and 1 (`legal-final-five-v1`), with
57..59 reserved zero. Other header offsets and the eight-byte record shape match
the natural format. The two formats deliberately reject each other's headers.

The browser expands action orbits under both repeated-suit stabilisers and the swap
of two jokers. Joker lookup uses the count-specific DP block and appends jokers
after canonical natural cards, preserving the native action order. Private cards
are drawn without replacement from 54 cards, then both boards from remaining
natural cards. This also applies with two opponents.

The native evaluator uses completion lookup tables. The browser instead completes
poker categories from strongest to weakest within each selected five: straight
flush, quads, full house, flush, straight, trips, two pair and pair. Missing ranks
can consume at most the available jokers; duplicate natural substitutions and five
of a kind are excluded. This avoids enumerating up to 1,176 substitutions in every
Monte Carlo evaluation. The implementations are checked against each other and an
independent exhaustive substitution oracle.

## Practice and grading

Players choose a 1/2/4 split before either board or opponent hand is exposed. The top
and middle use best five-of-six / five-of-seven high poker; the bottom uses exactly two
hole cards and three board cards. Two boards score 1/2/3 per row; a strict six-row scoop
adds eight. There is no foul constraint or betting. Natural-card mode uses 52 cards. Two-joker mode uses 54 private cards, but both boards are drawn only from remaining natural cards. Jokers can become any natural card absent from the selected final five, ignoring cards in other rows, hands or boards. Five of a kind is impossible. Custom hands use `J1` and `J2`.

The worker samples physical cards with hero blockers and chooses the opponent's one
arrangement from its private hand only. Both boards use that arrangement. A selection
batch compares all 105 hero arrangements. A fresh estimation batch evaluates all 105 sets. The displayed comparison is the
highest mean in that batch, with action-ID tie breaks matching the table. Cached
per-deal values supply the paired error margin against that displayed set. Because
the winner is selected from the same estimates, its value can be optimistic and
the pointwise error bars do not provide post-selection 95% coverage. Thus a suggestion's frequency does not itself grade the user's decision.
An estimated EV loss strictly greater than 0.2 points is labelled Mistake, regardless of its error margin. Loss at or below 0.2 is Good enough; matching the searched arrangement retains the best-solution label. Error margins remain visible for context. One realised showdown
is shown separately and is not used as an EV sample or decision-quality score.

The browser sampler samples an opponent action rather than integrating its full mixture;
this adds Monte Carlo variance. Quick feedback is 128 selection / 512 holdout deals;
detailed feedback is 500 / 2,000. Cancellation is cooperative and stale results are ignored.
A zero interval when comparison and user action coincide is not a claim that the action
is globally optimal; it only means their paired difference is identically zero.

## Build and validation

```bash
python3 web/src/build.py --taiwanese-only
# Also update the local main website's wrapper/assets, preserving installed strategy data:
python3 web/src/build.py --taiwanese-only --website-dir /path/to/WinthersComing_Poker
```

A normal full website build includes this page and updates all navigation. The worker
and assets are separate files; preview through an HTTP server. Tests cover C++/browser
hand IDs and input mappings, all 24 suit relabelings, independent chosen-set showdown
oracles, normalization/CRC/version validation, a full-size synthetic payload, worker
cancellation and fresh evaluation sampling. Joker tests additionally compare 48 complete 105-by-105 payoff matrices (529,200 action pairs), 900 native five-card rankings, 160 exhaustive substitution cases, and variant switching in the worker. A synthetic full export is used only for
validation outside the served website and must never be presented as a trained strategy.

## Table layout and extra opponent

The hand tray holds seven compact selectable cards. Each player has a 1/2/4 pyramid
on the shared table, with the two boards between the opponents and hero. Opponent
seats can be added or removed, up to two; changing seats clears the review but
preserves the chosen arrangement. With no opponents, arranging is available and
play is disabled until an opponent is added.

Two-opponent practice uses one physical deck and the same two boards for everyone.
The hero score and EV are sums of the two pairwise scores, including each pair's
scoop independently. Each opponent samples its arrangement using only its own
seven cards and the loaded heads-up policy (or a random arrangement in demo mode).
Under these rules, a symmetric heads-up equilibrium also supplies a multiplayer
equilibrium in expected points: conditional on the hero's seven cards, every
opponent-and-board marginal is the same as in heads-up play. Expected pairwise
scores add, so against two opponents using the same policy every arrangement's
expected score is twice its heads-up EV, and its best-response ranking is unchanged.
Independence between opponents' hands is not required. Hidden card-removal
correlations change joint outcomes and variance, not these marginal expectations.

This reduction requires additive pairwise scoring (including each pair's scoop),
private-hand-only decisions before any boards or other cards are exposed, and the
same opponent policies. Global multiplayer bonuses or additional information
would define a different game. The trained/compressed policy is approximate rather
than a certified equilibrium; any unilateral deviation gain in total points can
scale with the number of opponents. No separate multiway training is required for
the unchanged rules. Strategy suggestions therefore apply with one or two opponents.

Trained export directories and the installed `web/taiwanese-data/strategy.bin`
and `manifest.json` are intentionally excluded from the source repository.
A clean build creates a demo manifest; install the trained binary and matching
manifest separately when deploying the trainer.

## All 105 sets and the validation page

After grading, **All 105 sets and EVs** expands a scrollable table sorted by fresh
evaluation EV. Every physical arrangement has an EV, an approximate 95% Monte Carlo
margin, and a paired difference from the top-ranked set in that same table. The chosen
arrangement and displayed comparison are labelled. The comparison EV is never
lower than the chosen EV, including when the initial search preferred a different
set. Close ranks remain uncertain; selecting the maximum can bias its estimate
upwards, and the error bars do not adjust for this selection.

Frequency is the per-arrangement probability in the loaded compressed policy after
symmetry expansion. A displayed zero can mean an action was discarded by compression.
Demo mode shows no trained frequency. The table clears for a new hand or card variant.
All row estimates share the same fresh deals; expanding the table does not rerun
sampling or change the result. Native/browser tests and an analytic synthetic case
check normalization, summary consistency, paired covariance and error margins.

The trainer and main Solvers page link to `taiwanese-validation.php` (or
`taiwanese-validation.html` in the static build). Its figures are generated from
`experiments/sfd-example/`, with the Standard reference clearly distinguished from
our additional joker calculation. Numerical data and the C++ reproducer are served
in `taiwanese-data/validation/`. This is a one-hand external cross-check and evaluator
validation, not a global equilibrium certificate.
