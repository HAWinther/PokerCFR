# Razz tools (web/)

Browser tools for **heads-up limit razz** (seven-card stud, ace-to-five low), built on a strategy computed with
counterfactual regret minimisation (CFR). Open `index.html`, or any of the pages directly: each page is a single
self-contained HTML file with the strategy embedded, so it works from disk or from GitHub Pages, with no server
and no install.

| Page | What it does |
|---|---|
| `trainer.html` | **Play against the solver.** You get random hands against a bot that plays the strategy. After each of your decisions you see what the strategy does in your spot (good / fine but uncommon / mistake, with its full action mix). You can stop after mistakes and take them back, show hints, and keep session statistics. |
| `explorer.html` | **Explore a hand.** Deal any upcards street by street and choose the actions. A 13 x 13 grid of the down cards shows the acting player's range (how likely each pair still is, from Bayes on the actions so far and the visible cards) and the strategy for each pair; switch to see the other player's range. |
| `third_street.html` | **Third-street charts.** Hold'em-style grids: for every upcard matchup and every third-street decision, what each pair of down cards does (complete/raise, call, fold) and how often it gets there. |

## The game

Heads-up limit razz: ante 0.2, bring-in 0.3, small bet 1 (3rd and 4th street), big bet 2 (5th to 7th), at most
4 bets a street. The highest upcard brings in (suits break ties: spades, hearts, diamonds, clubs); from fourth
street the lowest board acts first. All amounts are in small bets.

## How the strategy was made

- **Blueprint:** Monte Carlo CFR (external sampling, regret-based pruning, Linear-CFR discounting) on a card and
  betting abstraction: third street exact; fourth street 30 equity buckets; fifth to seventh street 24 buckets
  plus "made low" and "dead outs" features; 33 million information sets. 11.2 billion iterations, about 4 hours on
  an 8-core laptop.
- **Fifth street solved on the fly:** when a hand reaches fifth street, the pages solve fifth and sixth street
  for both players' ranges with every card exact (the seventh street as a showdown in that solve), on several
  background workers (several seconds). Measured with exact best responses, this makes play from fifth street on
  about 8 times less exploitable than the blueprint there (0.63 -> 0.074 small bets per hand reaching fifth street).
- **Sixth and seventh street solved on the fly:** when a hand reaches sixth street, the pages compute both
  players' ranges from the blueprint and solve the rest of the hand exactly (every card, exact card removal,
  Discounted CFR, in a background worker; a few seconds). Measured in sampled sixth-street spots, the blueprint
  alone can be exploited by about 0.43 small bets per hand reaching sixth street; the on-the-fly solution by about
  0.015. Both pages have a switch to use the blueprint instead.
- **How good is it overall?** A best response that sees the cards in finer detail than the blueprint wins at least
  0.013 small bets per hand against the blueprint (a lower bound; with sixth and seventh street solved exactly the
  real figure in play is lower). For comparison, typical human mistakes cost tenths of a small bet.

The grading in the trainer is by frequency: an action the strategy takes at least 25% of the time is good, 5-25%
is fine, below 5% is a mistake. Mixed strategies are normal: several actions can be right in one spot.

## Files

```
index.html              landing page
trainer.html            built pages (all four generated: python3 web/src/build.py)
explorer.html
third_street.html
src/
  razz_engine.js        the game, the information sets (exactly as the C++ solver numbers them), A-5 low
                        evaluation, range likelihoods, and the fifth-, sixth- and seventh-street subgame solvers
  *.template.html       all four pages before shared styling/data are embedded
  site.css              shared Poker Tools colours, typography and responsive layout
  site-header.html      common desktop/mobile navigation and banner
  site-footer.html      common footer
  assets/banner_poker.jpg  shared Poker Tools banner, inlined into every page
  build.py              embeds the engine and the data into the templates
data/
  strategy/             the blueprint as exported by cfr_razz_full (gzipped)
  third_street.json.gz  the third-street strategy for the charts
```

## Rebuilding with another strategy

The data comes from the `cfr_razz_full` tool in this repository (`tools/solve_razz.sh` does all of this at the end
of a long solve). From the repository root:

```sh
build/cfr_razz_full solve --minutes 240 --out razz.mccfr
build/cfr_razz_full export-explorer --strategy razz.mccfr --dir web/data/strategy
build/cfr_razz_full export --strategy razz.mccfr --out web/data/third_street.json
gzip -9 -f web/data/strategy/*.bin web/data/third_street.json
python3 web/src/build.py
```

The JavaScript engine reproduces the C++ information sets exactly; it was checked against tens of thousands of
positions from the C++ code, and the subgame solvers against their C++ versions.

## Shared website style

All four pages use the Poker Tools dark navigation, banner, light surfaces, Inter typography and teal
accents. Edit `src/site.css`, `src/site-header.html` and `src/site-footer.html`, then rebuild; avoid editing
the generated HTML directly. Application-specific layout remains in the tool templates. The shared
CSS, navigation and banner image are inlined, so individual HTML files remain portable. Web fonts are
optional; system fallbacks work offline. There is no PHP or JavaScript framework dependency.

The styling rebuild preserves the application scripts and embedded strategy data. Navigation includes
links between the overview, trainer, hand explorer and third-street charts, with a compact Tools menu on phones.

## Taiwanese prototype

`web/taiwanese.html` and `web/taiwanese/` provide the experimental 1/2/4 two-board trainer.
Choose natural cards or two jokers. Each variant begins in clearly labelled random-opponent demo mode until its trained top-four export is loaded. Install natural data in `web/taiwanese-data/` and joker data in `web/taiwanese-data/joker/`; generated placeholders preserve existing exports. The two-joker variant keeps boards natural-only, uses normal poker rankings and accepts `J1`/`J2` in custom hands. See
[format, export and installation instructions](../taiwanese/TOP4.md). This page uses
separate worker/assets and needs HTTP(S), unlike the self-contained Razz pages.
