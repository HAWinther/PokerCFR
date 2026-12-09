# CFR solver

`CFR.h` is a solver for two-player zero-sum games with private hands, using counterfactual regret
minimization (CFR+). It finds approximate Nash equilibrium strategies, and measures how far a strategy is
from equilibrium (its *exploitability*: how much a perfect opponent could win against it, on average).

## How it works

A game is a **public tree** (betting actions and public chance events such as upcards) plus, for each player,
a list of **private hands** (e.g. down cards). The solver keeps one strategy per (decision node, hand) and
updates the strategies of all hands at once with vector operations ("range-vector CFR", as poker solvers do).
Every iteration is exact: no sampling.

- **CFR+**: regret matching+, alternating updates of the two players, average strategy weighted by the
  iteration number. Converges much faster than vanilla CFR.
- **Exploitability**: an exact best response against the average strategy, on the same tree.
- **Card abstraction** (for bigger games): hands can be grouped into buckets that share a strategy
  (`Game::num_buckets` / `Game::buckets`).
- **Parallel**: the subtrees below a chance node at the root are solved on all cores.

To add a game, implement `CFR::Game`: the tree, the number of hands, hand names, and `terminal_values`,
which gives the counterfactual values of one player's hands at a terminal node given the opponent's reach
probabilities. **All chance probabilities** (the deal, card removal between the hands, public cards on the
path) are included in `terminal_values`; chance nodes in the tree are simply summed over.

## Validation

`CFRToyGames.h` has Kuhn and Leduc poker, whose solutions are known. The tests check:

| Game | Known game value (first player) | Solver |
|---|---|---|
| Kuhn poker | -1/18 = -0.05556 | -0.055556, exploitability < 1e-5 after 10000 iterations |
| Leduc poker | about -0.0856 | -0.085606, exploitability < 1e-5 after 10000 iterations |

## Razz, third street (`RazzCFR.h`)

Heads-up limit razz, solved on **third street**: two down cards and one upcard each; the highest upcard
(K high, A low) brings in or completes; limit betting up to the cap. If nobody folds, the rest of the hand is
settled by **equity**: each player gets the pot times the probability that their 7-card low ends up better
when both get four more random cards (without further betting).

- Hands are described by ranks only (suits never matter in razz): 91 down-card pairs per player, for each
  of the 13 x 13 upcard combinations. Deal probabilities, including card removal, are exact.
- Equal upcards: the bring-in is decided 50/50 (in a real game the suit decides).
- The equities of all 3-card vs 3-card hands come from `data/razz3_equity.bin` (50,000 simulated hands per
  pair, about +-0.2%), computed once if the file is missing.
- Stakes (in small bets): ante 0.2, bring-in 0.3, small bet 1, cap 4 bets; all configurable.
- The game is symmetric, so the equilibrium value is 0: a useful check.

**What this model leaves out:** fourth to seventh street are not played, so a hand that is ahead now only
needs equity, never has to survive later betting, and cannot be bluffed off later. The solved strategy is
therefore much more aggressive than real third-street razz. Adding later streets (with abstraction) is the
next milestone.

### The `cfr_razz` tool

```sh
cfr_razz solve --iterations 1000 --out razz3.cfr          # about 1-2 minutes; prints exploitability
cfr_razz solve --iterations 1000 --out razz3.cfr --resume  # continue solving
cfr_razz evaluate --strategy razz3.cfr                     # value and exploitability of a saved strategy
cfr_razz query --strategy razz3.cfr --up 2 --opp-up K --down A3        # every decision of (A3)2 vs a K
cfr_razz query --strategy razz3.cfr --up 7 --opp-up 5 --node "bring-in complete"   # whole range at a node
cfr_razz play --strategy razz3.cfr --hands 20              # play against the strategy
```

Other stakes: `--ante 0.25 --bring-in 0.5 --small-bet 1 --cap 4` (the same options must be given to every
command; a strategy file is refused for other stakes). Exploitability is reported in milli-small-bets per
hand (1/1000 of a small bet).

From C++:

```cpp
auto equity = RAZZ::EquityTable3::LoadOrCompute("data/razz3_equity.bin");
RAZZ::ThirdStreetGame game(RAZZ::RazzParams{}, equity);
CFR::Solver solver(game);
solver.iterate(1000);
auto e = solver.exploitability();                  // e.exploitability, e.value
solver.save("razz3.cfr");
int node = game.upcard_node(1, 12);                // my upcard 2 (rank 1) vs K (rank 12)
auto p = solver.average_strategy(node, game.hand_index(0, 2));   // with A3 down
```

# Monte Carlo CFR (`MCCFR.h`)

For games too big for the exact solver. Each iteration samples a deal (all cards up front), explores every
action of one player and samples the opponent's actions from its current strategy (*external sampling*).
A game implements a small state interface (deal, actions, apply, utility) plus `infoset(state)`, a number
for the current player's information set. Card abstraction lives in that function: states that should share
a strategy get the same number. The tables are shared lock-free between threads.

Quality is measured with **best responses**: a second solver is trained against the frozen strategy
(`iterate_best_response`), and its gain is a *lower bound* on the exploitability, because the best response
is restricted to the same abstraction. `Solver::evaluate` gives expected values over sampled deals (exact
over the actions); evaluating everything on the same deals makes the differences precise.

Validated on Kuhn and Leduc poker in state form (`MCCFRToyGames.h`): the average strategy converges to the
known values (Leduc: -0.0873, -0.0869, -0.0863 after 0.1, 1 and 5 million iterations; equilibrium -0.0856)
and the best-response gain goes to 0.

## Razz with 3rd and 4th street betting (`RazzMCCFR.h`, `cfr_razz34`)

Real betting on third and fourth street; fifth to seventh street are dealt without betting and the actual
7-card lows decide the showdown.

- Rules: the highest upcard brings in (equal ranks: spades > hearts > diamonds > clubs); on 4th street the
  better (lower) showing hand acts first (unpaired before paired; on equal boards the player who did not
  bring in). Bets of one small bet on both streets, cap 4.
- **Third street information sets are exact** (own down ranks, both upcards, who brought in, the betting).
- **Fourth street is abstracted**: own 4 cards as one of 20 buckets of equity against the opponent's two
  upcards (table `data/razz4_equity.bin`); each board as its highest card and whether it is paired; the
  third-street line; who acts first; the fourth-street betting. 5.2 million information sets, 124 MB.

**How good is it?** On a 2-core machine about 400,000 iterations per second:

| Iterations | Time (2 cores) | Best-response gain (40M-iteration BR) | Head-to-head |
|---|---|---|---|
| 20 million | 2.5 min | >= 0.016 small bets/hand | |
| 200 million | 21 min | none found (-0.001) | beats the 20M strategy by 0.014 small bets/hand |

The self-play value stays at 0 (the game is symmetric). A best response trained by sampling is a weak
opponent for a strategy with 5 million information sets, so "none found" means "small", not "zero".

```sh
cfr_razz34 solve --iterations 200000000 --out razz34.mccfr     # ~20 min on 2 cores; saves as it goes
cfr_razz34 evaluate --strategy razz34.mccfr                     # self-play value and best-response gains
cfr_razz34 query --strategy razz34.mccfr --down A3 --up 2 --opp-up K
cfr_razz34 query --strategy razz34.mccfr --down A3 --up 2 --opp-up K --third "i C c" --fourth-card 5 --opp-fourth-card Q
cfr_razz34 play --strategy razz34.mccfr --hands 20
```

Actions in `--third`: `i` bring-in, `C` complete, `c` call, `r` raise (and `k` check, `b` bet, `f` fold).
Stakes: `--ante`, `--bring-in-amount`, `--small-bet`, `--cap`; abstraction: `--buckets`.

## Full heads-up limit razz, 3rd to 7th street (`RazzFullMCCFR.h`, `cfr_razz_full`)

Betting on every street; the actual 7-card lows decide the showdown.

- Rules: as above, plus fifth to seventh street with **big bets** (2 small bets by default, `--big-bet`), cap 4
  bets per street. From fourth street the best (lowest) board acts first: unpaired before paired (two pair
  before trips), then the highest card, the next highest, ...; equal boards: the player who did not bring in.
- **Third street: exact. Fourth street: as in `cfr_razz34`.**
- **Fifth to seventh street** (one table of 1.3 million information sets per street):
  - your cards as one of 16 equity buckets. The equity is that of your *low shape* (how many distinct ranks
    you have, up to 5, and the highest and second highest of your best ones) against the opponent's board
    shape, with no further betting. It comes from `data/razz_late_equity.bin`, built from 100 million
    simulated deals (about 45 s on 2 cores, done once); rare shapes are shrunk toward a coarser estimate;
  - each board as its highest card group (A-5, 6, 7, 8, 9-T, J-Q, K) and whether it is paired;
  - the pot when the street starts (7 levels), who bet or raised last on the previous street (you, the
    opponent, nobody), who acts first, and this street's betting.
- 9.1 million information sets in all, 219 MB.

**Regret-based pruning** (`Solver::prune_after`, `prune_threshold`, `prune_probability`), as in Pluribus:
after a warm-up, 95% of the traversals skip actions whose cumulative regret is below the threshold (only
actions the current strategy never plays, and never actions that end the hand). Skipped actions recover
in the other 5%. It is a heuristic: in tiny games such as Leduc it slows convergence (in a million iterations
the strategy ends up a few times more exploitable). In full razz it is a clear win:

| 15 minutes on 2 cores | Iterations | Head-to-head vs no pruning |
|---|---|---|
| no pruning | 30 million (33k/s) | |
| pruning, threshold -300 small bets | 200 million (220k/s) | +0.013 small bets/hand |
| pruning, threshold -3000 | 95 million (105k/s) | +0.018 |

(Pruning also gets faster as the solve goes on, as more regrets fall below the threshold.) The tool
prunes by default after 5 million iterations, with threshold -300 (`--prune-after -1` turns it off).

**How good is it?** On 2 cores:

| Iterations | Time | Best-response gain (20M-iteration BR) | Head-to-head |
|---|---|---|---|
| 50 million | 6 min | >= 0.010 small bets/hand | |
| 1 billion | 54 min (310k iterations/s at the end) | none found (the best response loses 0.019) | beats the 50M strategy by 0.023 small bets/hand |

The self-play value is 0.000 +- 0.001 (the game is symmetric). As before, a sampled best response is a weak
opponent for 9 million information sets, so "none found" means "small", not "zero". The abstraction itself
also costs something that no best response in the same abstraction can see: a strategy that knows the exact
cards on fifth to seventh street could do better. Bigger abstractions are a matter of `infoset()` and memory.

Evaluations sample the actions (`sample_actions`), so 20 million deals take about 20 seconds.

```sh
cfr_razz_full solve --iterations 1000000000 --out razz.mccfr        # ~1 hour on 2 cores; saves every --report iterations
cfr_razz_full solve --minutes 30 --out razz.mccfr --resume          # continue for 30 more minutes
cfr_razz_full evaluate --strategy razz.mccfr                        # self-play value and best-response gains
cfr_razz_full compare --strategy razz.mccfr --vs other.mccfr        # head-to-head
cfr_razz_full query --strategy razz.mccfr --down A3 --up 2 --opp-up K
cfr_razz_full query --strategy razz.mccfr --down A3 --up "2 5 8" --opp-up "7 K 4" --line "i C c | k b c"
cfr_razz_full query --strategy razz.mccfr --down A3Q --up "2 5 8 K" --opp-up "7 K 4 6" --line "i C c | k b c | b c | b c"
cfr_razz_full play --strategy razz.mccfr --hands 20                 # you against the strategy
cfr_razz_full selfplay --strategy razz.mccfr --hands 5              # watch it play itself
```

`--line` gives the betting on the earlier streets (complete lines, separated by `|`); the query prints your
strategy at every decision of the current street. Stakes: `--ante`, `--bring-in-amount`, `--small-bet`,
`--big-bet`, `--cap`. A strategy file is refused for other stakes or abstraction.

### Measuring exploitability: Monte Carlo best response (`BestResponse.h`, `cfr_razz_full br`)

A best response trained by MCCFR against a frozen strategy (`evaluate`) is far too weak for millions of
information sets: against the 1-billion-iteration strategy it *lost* 0.019 small bets per hand. `br` uses
policy iteration instead:

1. Start from the strategy itself. Play sampled hands; at each of the responder's decisions roll out every
   action (same cards and random numbers for all of them) and average each action's advantage per
   information set.
2. Switch only where an action is better by more than 2 standard errors (`--z`); elsewhere keep the strategy,
   so noise never makes the responder worse.
3. Measure the gain on fresh hands with the performance-difference identity (only the decisions where the
   responder deviates contribute), then repeat.

Each round's gain is a valid lower bound on the exploitability. On Leduc poker it reaches 90-100% of the exact
best response (`TestsCFR.h` computes the exact one by enumeration). The responder may use a different (finer)
abstraction than the strategy (`--br-abstraction`), so strategies with different abstractions can be measured
with the same yardstick; `compare --vs-abstraction` plays them head-to-head.

### Abstraction v2 (the default)

Fourth street 30 buckets (v1: 20); fifth to seventh street 24 buckets (v1: 16), plus on fifth and sixth street
two features: **made** (five different ranks already) and **dead cards** (how many A-8 cards you lack show on the
opponent's board: 0, 1, 2+). 33 million information sets, 800 MB. `--abstraction v1` for the old one.

Results on 2 cores (exploitability lower bounds after 3 rounds of 50M sampled hands; small bets per hand):

| Strategy | Solve time | Responder with v1 information | Responder with v2 information | Head-to-head vs v2 |
|---|---|---|---|---|
| v1, 50M iterations | 6 min | >= 0.039 | | |
| v1, 1B iterations | 54 min | >= 0.019 | >= 0.025 | -0.009 |
| v1, 2.6B iterations | 113 min | | >= 0.025 | -0.007 |
| **v2, 2.7B iterations** | **113 min** | | **>= 0.0125** | |

With the same solve time, v2 is half as exploitable and wins head-to-head. Solving v1 longer no longer helps
(0.0248 -> 0.0246): what is left is the abstraction's own loss, which a responder that sees more (made hands,
dead cards) exploits. The bounds still grow by about 10% per round, so the true values are higher.

```sh
cfr_razz_full solve --minutes 110 --out razz.mccfr                       # v2, ~2.7B iterations on 2 cores
cfr_razz_full br --strategy razz.mccfr                                   # lower bound on the exploitability
cfr_razz_full br --abstraction v1 --br-abstraction v2 --strategy old.mccfr
cfr_razz_full compare --strategy razz.mccfr --vs old.mccfr --vs-abstraction v1
```

### Abstraction v4: a finer fourth street (`--abstraction v4`)

With fifth to seventh street solved on the fly in play, the blueprint matters most on third and fourth street.
v4 is v2 with fourth street refined: 40 buckets (v2: 30) and the opponent's two upcards exactly (91 pairs of ranks;
v2: 26 classes, highest card and paired or not). 34 million fourth-street information sets (v2: 7.3 million), 60
million in all; the strategy file is 1.4 GB, the solve needs about 1.5 GB.

How much does v2 give away on fourth street? A best response with v4's information (3 rounds of 50 million
hands) finds 0.0130 small bets per hand in all, of which about 0.0013 on fourth street (v3's responder, which sees
fourth street like v2, found 0.0004 there). That is a lower bound (the responder too only sees buckets); the
measured gains from fifth street on were several times larger than such bounds. Third street (exact cards) shows
no gain above 2%.

```sh
ABSTRACTION=v4 OUT=razz_v4 EXPORT=0 tools/solve_razz.sh 8 8           # 8 hours on 8 cores; keep web/ on v2
build/cfr_razz_full compare --abstraction v4 --strategy razz_v4/razz.mccfr --vs strategies/razz_v2_11B.mccfr --vs-abstraction v2
build/cfr_razz_full br --abstraction v4 --strategy razz_v4/razz.mccfr --br-abstraction v4
```

### Seventh street solved on the fly (`RazzSubgame.h`, and in the explorer and trainer)

When a hand reaches seventh street, the rest is a small game: one big-bet street, each player's three hidden
cards (up to 455 sets of ranks), exact showdowns, exact card removal between the two hands. Both players'
ranges come from the blueprint: how likely each pair of down cards is, given that player's actions on 3rd to
6th street (Bayes), times the card combinations. Vector CFR+ then solves the subgame with exact cards.

Measured on 20 sampled seventh-street spots (blueprint v2, discounting, 2.4B iterations):

| Seventh-street play | Exploitability in the subgame (small bets per hand reaching 7th) |
|---|---|
| blueprint (abstraction) | 0.49 |
| solved, 50 / 100 / 200 / 400 iterations (Discounted CFR) | 0.009 / 0.003 / 0.0007 / 0.0002 |

Seventh street is reached in 11% of hands, so the blueprint gives away about 0.05 small bets per hand there:
four times the abstract best response's bound (0.0124). That bound could not see it because the responder used
the abstraction too. (The checks: actual hands sit where the ranges expect them, and the subgame's predicted
value matches play on the real cards.) A 200-iteration solve takes about 0.6 s in C++ and 1-2 s in the browser.

The trainer solves seventh street for every hand that gets there (the bot plays the solution and your
seventh-street decisions are graded against it); the explorer uses the solution for the strategy and for the
range updates on seventh street. Both have a switch to use the blueprint instead. The ranges are taken as
given ("unsafe" subgame solving): if a player's earlier play was far from the blueprint, their range is
misjudged; the trainer always keeps your actual cards in your range.

### Sixth and seventh street solved on the fly (`RazzSubgame6.h`)

The same from the start of sixth street: sixth-street betting, the seventh cards dealt to both players (chance),
seventh-street betting, the showdown. Perfect recall: on seventh street a player's hand is (down pair, seventh
card), up to 91 x 13. Card removal stays exact and cheap: the probability of a deal is
`L0(pair0)/pair0! * L1(pair1)/pair1! * prod_r (n_r)_(t_r)` (n_r: unseen cards of rank r, t_r: how many the two
players hold together), so showdowns only need the two players' 3-card multisets (up to 455 each).
`RankRemovalKernel.h` computes the showdown and fold values in O(455) per ending instead of a 455 x 455
product: the deal count factors as A_x B_y prod_r (1 + g_r(x_r, y_r)) with g_r nonzero only on ranks both hold,
so expanding over the (at most 3) ranks of a hand needs ~20 lookups in running totals of the opponent's hands
grouped by (ranks, counts) and sorted by strength (inclusion-exclusion). Same results to rounding (1e-14).

Both subgame solvers use Discounted CFR (alpha 1.5, beta 0, gamma 2), about 3 times faster here than CFR+.

| 10 sampled sixth-street spots | Exploitability in the subgame (small bets per hand reaching 6th) | Time (C++, 1 core): with the matrix product / now |
|---|---|---|
| blueprint | 0.43 | |
| solved, 25 / 50 / 100 / 200 iterations | 0.063 / 0.013 / 0.003 / 0.001 | 1.3 / 2.6 / 5.2 / 10 s; now about 6 times faster |

(Per iteration on one sixth-street spot: 23 ms with the 455 x 455 products, 3.9 ms with `RankRemovalKernel.h`;
`threads = 2` about 1.4 times faster again. In the browser: 42 -> 14 ms.)

Sixth street is reached in 17% of hands: the blueprint gives away about 0.07 small bets per hand from sixth
street on. The pages solve 120 iterations in a background worker (a couple of seconds in the browser; before
the faster showdowns: 40) when sixth street starts, and fall back to the seventh-street solver if that fails.

### Fifth street solved on the fly (`RazzSubgame5.h`, `RazzResolve.h`)

Measured with an exact judge (the Razz Spot Solver's exact best responses, `razz_bridge` phase 1), most of what
the strategy gives away is on fifth street: from fifth street on, with sixth and seventh street re-solved as the
pages do, about 0.50 small bets per hand reaching fifth street (0.11 per hand; the blueprint alone 0.61). Re-solving
sixth street with more iterations does not help: the loss is the blueprint's fifth-street play.

`FifthStreetSubgame` solves from the start of fifth street for the blueprint's ranges: fifth- and sixth-street
betting with exact cards (both players' down pairs, all 169 pairs of sixth cards, card removal: the deal weight
`C(x, y) * prod_r (n'_r)_(t_r)` with n' the unseen counts after the sixth cards), then the seventh cards and the
showdown without seventh-street betting (sixth and seventh street are re-solved when they come; this solve is
for the fifth-street decisions). Discounted CFR, the pairs of sixth cards in parallel, seventh-card showdowns with
`RankRemovalKernel.h`. The test checks its expected value under uniform play against a simulation with real cards.

| 20 fifth-street spots from the blueprint's play, exact best response | per hand reaching 5th | per hand |
|---|---|---|
| blueprint | 0.61 +- 0.08 | 0.13 |
| blueprint on 5th, 6th/7th re-solved (the pages) | 0.50 +- 0.10 | 0.11 |
| **5th solved (100 iterations), 6th/7th re-solved** | **0.064 +- 0.015** | **0.014** |

Better in all 20 spots. Fewer iterations do as well (first 8 spots: 25 iterations 0.074 +- 0.022, 50: 0.075,
100: 0.088), so the tools use 25: about 1.6 s on 2 cores. Each iteration does every pair of sixth cards (169)
for every fifth-street line in one pass: reaches forward, then the endings of each pair of sixth cards in
batches (`RankRemovalKernel::apply_batch`, all lines and endings at once), then values and regrets backward.
Sampling the pairs of sixth cards instead was worse at equal time. `RazzResolve.h` plays this way
(blueprint on 3rd and 4th street, fifth street solved, sixth and seventh street solved, each from the ranges the
play so far implies); `cfr_razz_full play` and `selfplay` use it (`--resolve-from 6` or `8` for the old ways).
The browser pages do the same (`RazzEngine.FifthStreet`, checked against the C++ solver: fifth-street strategies
equal to 1e-11): the pairs of sixth cards are split over several Web Workers (`navigator.hardwareConcurrency - 1`,
at most 8) and the page runs fifth street itself (`solveWith`), 25 iterations. JavaScript is about 7 times slower
than the C++ kernels (no SIMD): about 1.8 s per iteration on one core at full ranges, so roughly 5-10 s on an
8-core machine (25 s with a single worker); pairs below 1e-4 of the largest weight are left out.

### Long solves on a bigger machine (`tools/solve_razz.sh`)

```sh
tools/solve_razz.sh 10 8      # 10 hours on 8 cores; ABSTRACTION=v2 OUT=razz_long by default
```

Builds the tool, solves with the best settings found so far (pruning, Linear-CFR discounting), keeps snapshots
after 1, 2, 4, 8, ... hours and measures each snapshot's exploitability (responder with v3 information); at the end it
exports the final strategy to `web/data` and rebuilds the pages in `web/`. Interrupt it any time and run the same command again to continue. Memory:
about 1 GB for the solve and 3.5 GB for each measurement.

### Browser tools (`web/`)

The trainer, the hand explorer and the third-street charts are in `web/`: self-contained HTML pages with a strategy embedded, plus a JavaScript port of the game,
its information sets and the sixth/seventh-street subgame solvers (checked against the C++ code). The solver
writes their data:

```sh
cfr_razz_full export-explorer --strategy razz.mccfr --dir web/data/strategy
cfr_razz_full export --strategy razz.mccfr --out web/data/third_street.json
gzip -9 -f web/data/strategy/*.bin web/data/third_street.json
python3 web/src/build.py
```

### Results of a long run

`results/razz_v2_long_run/` has the log of a 4-hour solve of abstraction v2 on an 8-core laptop (11.2 billion
iterations, 400k to 836k iterations per second as pruning takes hold) and the best-response measurements of
its snapshots (responder with v3 information):

| Snapshot | Iterations | Exploitability lower bound (small bets per hand) |
|---|---|---|
| 1 hour | ~2.4 billion | 0.0123 |
| 2 hours | ~5 billion | 0.0128 |
| 4 hours | 11.2 billion | 0.0132 |

The bound does not fall with more solving: it is dominated by the abstraction (a responder that sees more cards
exploits the blueprint's coarse late-street play), not by convergence. This is what solving sixth and seventh
street on the fly removes in play.

## Multi-player razz (`RazzMulti.h`): the rules

Limit razz for 2 to 7 players, as the base for solving with more players (the strategy work is next):
antes, bring-in by the highest upcard (suit breaks ties), completion, raises up to the cap; on later streets the
best board acts first (equal boards: the first clockwise from seat 0); folds; showdowns with split pots. With
two players it plays exactly like the heads-up game (checked on 20,000 random hands) except for who acts first
on equal boards (heads-up: the player who did not bring in). Eight players would need the community-card rule
(the deck runs out) and is not supported.

The betting tree grows fast with the number of players (decision points on one street, everyone in, cap 4):

| Players | 2 | 3 | 4 |
|---|---|---|---|
| Decision points per street | 10 | 171-176 | 2,180-2,356 |

## Three-handed razz (`RazzMultiMCCFR.h`, `cfr_razz3`)

MCCFR (each iteration traverses for all three players) on abstraction m1, 12.8 million information sets:

- Betting: per street, the bets so far, facing a bet or not, my place in the street's order, and who bet last
  (nobody, me, the player to my left, to my right): 121 states, each fixing the legal actions.
- Cards with three in: on 3rd street my exact three cards and each opponent's upcard (8 groups); later, 12 buckets
  of the geometric mean of my heads-up equities against the two boards, my board, each opponent's top card.
- Cards with two in (about half of all decisions): 16 equity buckets against the remaining board, both boards,
  and the pot (3 levels; the folder's money stays in).

About 60,000 iterations per second on 2 cores (with pruning and discounting). After 100 minutes (360M iterations)
it wins 1.47 small bets per hand against two calling stations and 1.29 against two random players (one seat
against two, all seat orders, the same cards). With three players there is no unbeatable strategy to measure
against; matches between strategies and a best response in one seat are the way to judge it.

```sh
cfr_razz3 solve --minutes 480 --out razz3way.mccfr     # overnight on a laptop
cfr_razz3 match --strategy razz3way.mccfr --vs callstation
cfr_razz3 match --strategy new.mccfr --vs old.mccfr     # one seat new, two seats old
cfr_razz3 play --strategy razz3way.mccfr                # you against two bots
cfr_razz3 selfplay --strategy razz3way.mccfr --hands 5
```
