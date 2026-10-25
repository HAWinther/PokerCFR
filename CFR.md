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
