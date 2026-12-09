# CFR solver

- `CFR.h`: generic range-vector CFR+ solver for two-player zero-sum games with private hands; exact best
  response / exploitability; save/load (with a check that the file belongs to the same game); optional buckets.
- `CFRToyGames.h`: Kuhn and Leduc poker; the solver reproduces their known values (-1/18 and -0.0856).
- `RazzCFR.h`: heads-up limit razz, third street, rest of the hand settled by equity; exact rank-based deal
  probabilities; configurable stakes; 3-card equity table in `data/razz3_equity.bin`.
- `tools/cfr_razz`: solve, evaluate, query and play. 1000 iterations take about a minute and reach an
  exploitability of about 0.00001 small bets per hand.
- Tests in `TestsCFR.h`.

# Monte Carlo CFR and razz with 4th-street betting

- `MCCFR.h`: external-sampling Monte Carlo CFR for large games (state interface, card abstraction through the
  information-set function, lock-free multithreaded tables, save/load), best-response training with greedy
  policies for an approximate exploitability, policy evaluation over sampled deals.
- `MCCFRToyGames.h`: Kuhn and Leduc in state form; MCCFR converges to their known values.
- `RazzMCCFR.h`: heads-up limit razz with betting on 3rd and 4th street (5th-7th dealt out): exact third-street
  information sets, fourth street abstracted by equity buckets against the opponent's board
  (`data/razz4_equity.bin`); suit-based bring-in, best board acts first on 4th.
- `tools/cfr_razz34`: solve, evaluate, query and play.

# Full heads-up limit razz (3rd to 7th street)
- `RazzFullMCCFR.h`: the whole game with betting on every street (big bets from fifth street), the
  board-order rule for who acts first, and a card/betting abstraction for fifth to seventh street
  (`LateEquityTable`, built from 100M simulated deals into `data/razz_late_equity.bin`). 9.1M information sets.
- `MCCFR.h`: regret-based pruning (Pluribus-style; a 7-10x speedup on full razz), action-sampled
  evaluation (`sample_actions`; seconds instead of minutes for big games), standard errors of the
  best-response gains.
- `tools/cfr_razz_full.cpp`: solve (with `--minutes` and `--resume`), evaluate, compare, query (any street),
  play and selfplay.
- A 1-billion-iteration solve (54 min on 2 cores) beats a 50M-iteration one by 0.023 small bets/hand; a
  trained best response finds no gain against it. Details in CFR.md.

# Measuring exploitability, and a finer razz abstraction
- `BestResponse.h`: Monte Carlo best response by policy iteration (validated against an exact best response on
  Leduc), any responder abstraction; `cfr_razz_full br`, and `compare` across abstractions.
- Razz abstraction v2 (now the default): more buckets, made-low and dead-card features on 5th/6th street. Half
  as exploitable as v1 at the same solve time, and +0.007 small bets/hand head-to-head. Details in CFR.md.
- The explorer and trainer pages understand v2 exports (the JS engine was re-checked against C++).

# Seventh street solved on the fly
- `RazzSubgame.h`: seventh street as an exact subgame for both players' blueprint ranges (vector CFR+, exact card
  removal); `razz_engine.js` has the same solver (checked against C++). The blueprint's seventh-street play is
  exploitable by about 0.49 small bets per seventh-street hand; the solve brings that to about 0.003.
- The trainer and the explorer use it on seventh street.
- Convergence experiments: discounting for the whole run is best (0.0124); no pruning on 7th street does not pay.

# Sixth street solved on the fly
- `RazzSubgame6.h` (and `SixthStreet` in `razz_engine.js`, checked against it): sixth and seventh street as one
  exact subgame. The blueprint gives away about 0.43 small bets per sixth-street hand; 40-50 iterations bring that
  to about 0.015. Both subgame solvers now use Discounted CFR.
- The trainer and the explorer solve from sixth street on, in a Web Worker.

# Split from PokerLibrary
- The solvers moved out of PokerLibrary into this repository, with their history: the game-independent solvers in
  `cfr/`, the razz games, abstractions and subgame solvers in `razz/`, the tools in `tools/`, and the browser
  pages (trainer, hand explorer, third-street charts, formerly the razz_explorer repository) in `web/`.
  PokerLibrary (cards, evaluators, ranges, equity) is a dependency, found next to this folder or fetched by CMake.
- `tools/solve_razz.sh` exports the final strategy to `web/data` and rebuilds the pages.
- `results/razz_v2_long_run/`: the log and the exploitability measurements of a 4-hour solve (11.2B iterations).
- Strategy files go in `strategies/` (not tracked).
- GitHub Actions: tests with GCC, Clang and macOS (checking out PokerLibrary next to it); an optional workflow
  publishes `web/` with GitHub Pages.

# Faster sixth-street solving
- `razz/RankRemovalKernel.h`: showdown and fold values with exact card removal in O(M) instead of O(M^2)
  (inclusion-exclusion over the shared ranks, running totals of the opponent's hands sorted by strength).
  `RazzSubgame6.h` uses it: about 6 times faster per iteration (23 -> 3.9 ms on a sixth-street spot), same
  results to rounding; `threads` solves subtrees near the root in parallel.
- The browser engine does the same (42 -> 14 ms per iteration); the trainer and explorer now solve sixth street
  with 120 iterations instead of 40 in about the same time (about 0.002 small bets from exact instead of 0.02).
- Test: the kernel against the direct sum on random ranges.

# Fifth street solved on the fly
- `razz/RazzSubgame5.h` (`FifthStreetSubgame`): fifth and sixth street with exact cards, the seventh cards and the
  showdown without seventh-street betting. From fifth street on, measured with exact best responses on 20 spots:
  0.50 -> 0.064 small bets per hand reaching fifth street (with sixth and seventh street re-solved).
- `razz/RazzResolve.h` (`Resolver`): plays with fifth, sixth and seventh street solved on the fly, ranges from the
  play so far. `cfr_razz_full play` and `selfplay` use it (`--resolve-from 5|6|8`, `--iterations5`, `--iterations6`).
- The fifth-street solver does all endings of a pair of sixth cards in one batch (`apply_batch`): 2.3-2.8 times
  faster; 25 iterations are enough (as good as 100 measured with exact best responses): about 1.6 s on 2 cores.
- Tests: the fifth-street solver against a simulation with real cards; the resolver plays valid strategies.
- The trainer and the explorer solve fifth street too (`RazzEngine.FifthStreet`, on several Web Workers, 25
  iterations); the sixth-street ranges then come from the solved fifth-street play. The switch on the pages
  turns all on-the-fly solving off.

# Trainer: a poker table
- The trainer shows a table as in the Razz Spot Solver's practice room: a dark stage with an oval felt, the bot at
  the top and you at the bottom, nameplates with the player's status and a turn light, drawn playing cards (your
  down cards raised and outlined, the bot's face down until the showdown), each player's bet this street as chips,
  and the street, pot and result in the middle. Fold, call/check and bet/raise buttons have their own colours.

# Abstraction v4
- `--abstraction v4`: v2 with a finer fourth street (40 buckets, the opponent's upcards exactly): 60 million
  information sets. The pages and the explorer export support it (`opp_boards4` in the manifest).
- A v4 best response against the v2 blueprint finds about 0.0013 small bets per hand on fourth street (lower bound).
- `tools/solve_razz.sh`: `BR_ABSTRACTION` (the measurements' responder), `EXPORT=0` (do not replace web/'s data).


# CI test fixtures
- Share coarse in-memory equity fixtures between the third/fourth-street, full-hand and v4
  abstraction tests. CTest runs from the build directory; the v4 test no longer tries to load
  or create production `data/*.bin` caches there. Its information-set assertions are unchanged.
