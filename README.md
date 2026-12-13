# PokerCFR

Game-theory solvers for poker in C++20 (header-only): counterfactual regret minimisation (CFR+ and Monte Carlo
CFR), best responses and subgame solving, with **limit razz** (seven-card stud, ace-to-five low) solved heads-up
and three-handed as the worked example. Comes with a browser trainer, a hand explorer and third-street charts
built on the solved strategy (`web/`).

Cards and hand evaluation come from [PokerLibrary](../../../PokerLibrary), a separate repository.

## What it can do

- **Solve games with CFR** ([CFR.md](CFR.md)):
  - an exact range-vector CFR+ solver for two-player zero-sum games (validated on Kuhn and Leduc poker), used
    for third-street razz;
  - Monte Carlo CFR for large games: external sampling, regret-based pruning, Linear-CFR discounting, any number
    of players, lock-free multi-threading, save/resume;
  - **full heads-up limit razz**, all streets, with card abstractions (v1, v2, v3, v4);
  - **sixth and seventh street solved exactly on the fly** for the players' actual ranges (subgame solving with
    exact card removal, Discounted CFR), and **fifth street solved on the fly** in the command-line tools
    (about 8 times less exploitable from fifth street on);
  - **three-handed limit razz** (rules for 2-7 players, a three-handed abstraction and solver).
- **Measure how good a strategy is**: a Monte Carlo best response (a lower bound on exploitability, also across
  abstractions, validated against an exact best response on Leduc), head-to-head matches, and a breakdown of
  where a strategy loses.
- **Command-line tools** (`tools/`): solve, query, play against and evaluate razz strategies; long solves with
  snapshots on a bigger machine (`tools/solve_razz.sh`).
- **Browser tools** (`web/`): self-contained pages with the strategy embedded, no server needed:
  - `trainer.html`: play random hands against the solver, every decision graded;
  - `explorer.html`: deal any upcards and actions street by street and watch the ranges and strategy update;
  - `third_street.html`: hold'em-style grids of the third-street strategy.

  A JavaScript port of the game, its information sets and the sixth/seventh-street subgame solvers (checked
  against the C++ code) runs the pages. See [web/README.md](web/README.md).

## Results

A 4-hour solve of abstraction v2 on an 8-core laptop (11.2 billion iterations, 33 million information sets):
a best response that sees the cards in finer detail wins at least **0.013 small bets per hand** against it.
Solving sixth and seventh street on the fly cuts the exploitability in sampled sixth-street spots from about
0.43 to 0.015 small bets. Logs and measurements are in `results/`; details in [CFR.md](CFR.md).

## Taiwanese poker (experimental)

The [Taiwanese project](taiwanese/README.md) provides the natural-card 1/2/4 two-board
solver and browser trainer, with all 105 arrangements, exact suit-canonical indexing,
parallel resident CFR and native streaming checkpoints. The compressed strategy
is approximate, not a certified equilibrium. Optional legacy SQLite support remains
separate from the native resident tool.

The [two-joker native variant](taiwanese/JOKERS.md) adds exact legal wildcard evaluation,
private-only joker dealing, joker-aware indexing, and a separate native solver/evaluator
CLI. Its trained top-four export is supported by the browser trainer through a
Natural cards / Two jokers selector; see [deployment and validation](taiwanese/TOP4.md).
The [plan](taiwanese/PLAN.md) records the validation and compute gates.
For algorithms, performance numbers, design corrections and implementation advice, see the
[detailed implementation guide](taiwanese/SOLVER_IMPLEMENTATION_GUIDE.md) and its
[PDF edition](taiwanese/guide/Taiwanese_Solver_Implementation_Guide.pdf).

## Building

PokerLibrary has to be next to this folder (or pass `-DPOKERLIBRARY_DIR=...`, or `-DPOKERLIBRARY_GIT=<url>` to
fetch it):

```
local/
  PokerLibrary/
  PokerCFR/
```

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure      # ~1 minute
```

Without CMake:
`g++ -std=c++20 -O2 -pthread -I../PokerLibrary -Icfr -Irazz -Itests tests/run_tests.cpp tests/second_translation_unit.cpp -o run_tests`.

From your own CMake project, add both and link `poker::cfr`:

```cmake
add_subdirectory(PokerLibrary)
add_subdirectory(PokerCFR)       # finds ../PokerLibrary, or set POKERLIBRARY_DIR
target_link_libraries(my_program PRIVATE poker::cfr)
```

## Using the tools

Run them from the repository root (they read the equity tables in `data/`).

Third street, exactly (the rest of the hand settled by equity):

```sh
./build/cfr_razz solve --iterations 1000 --out razz3.cfr
./build/cfr_razz query --strategy razz3.cfr --up 2 --opp-up K --down A3
./build/cfr_razz play --strategy razz3.cfr
```

Full heads-up limit razz:

```sh
./build/cfr_razz_full solve --minutes 110 --out razz.mccfr   # about 2 hours on 2 cores
./build/cfr_razz_full br --strategy razz.mccfr               # exploitability lower bound, and where it comes from
./build/cfr_razz_full query --strategy razz.mccfr --down A3 --up 2 --opp-up K
./build/cfr_razz_full play --strategy razz.mccfr
tools/solve_razz.sh 10 8                                     # 10 hours on 8 cores, snapshots, measurements, pages
```

Three-handed:

```sh
./build/cfr_razz3 solve --minutes 480 --out razz3way.mccfr
./build/cfr_razz3 match --strategy razz3way.mccfr --vs callstation
./build/cfr_razz3 play --strategy razz3way.mccfr              # you against two bots
```

Strategy files (`*.mccfr`, hundreds of MB) are not kept in git; `strategies/` is a place for them.

## Files

| Path | Contents |
|---|---|
| `cfr/CFR.h`, `cfr/CFRToyGames.h` | the exact CFR+ solver (best response, save/load, buckets); Kuhn and Leduc poker |
| `cfr/MCCFR.h`, `cfr/MCCFRToyGames.h` | Monte Carlo CFR (any number of players); Kuhn and Leduc for it |
| `cfr/BestResponse.h` | Monte Carlo best response (exploitability lower bounds) and evaluation of strategies |
| `razz/RazzCFR.h` | razz rules, third street exactly, the 3-card equity table |
| `razz/RazzMCCFR.h` | razz with 3rd and 4th street betting |
| `razz/RazzFullMCCFR.h` | full heads-up razz and its abstractions v1, v2, v3, v4 |
| `razz/RazzSubgame.h`, `razz/RazzSubgame6.h`, `razz/RazzSubgame5.h` | seventh street; sixth plus seventh street; fifth street (with the seventh as a showdown), solved for given ranges |
| `razz/RankRemovalKernel.h`, `razz/RazzResolve.h` | fast showdowns with exact card removal; playing with the later streets solved on the fly |
| `razz/RazzMulti.h`, `razz/RazzMultiMCCFR.h` | limit razz for 2-7 players and the three-handed abstraction |
| `tools/` | `cfr_razz`, `cfr_razz34`, `cfr_razz_full`, `cfr_razz3`, `solve_razz.sh` |
| `data/` | razz equity tables (built on first use if missing) |
| `web/` | the trainer, explorer and third-street pages, their sources and data |
| `results/` | logs of a 4-hour heads-up solve and its exploitability measurements |
| `tests/` | the tests (CFR on Kuhn/Leduc against known values, razz games, subgames, multi-player rules) |
| `CFR.md`, `CHANGES.md` | how it works and what was measured; the history |
