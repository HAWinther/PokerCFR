# Comparison with the Stud Flop Draw Taiwanese example

Comparison date: 2026-12-13. Reference: [public Standard example](https://studflopdraw.com/taiwanese).
This compares one public example, not the full opponent strategy or an overall exploitability test.

Hero: **Kd 6c 6s 8c 7s 5d 4d**. Both native searches selected
**Kd / 5d 4d / 6c 6s 8c 7s** (action 14 in that input order).
The displayed alternative is **Kd / 6c 6s / 8c 7s 5d 4d** (action 0).
Order within a row has no effect. Points are net per heads-up deal, across both
boards, including the strict six-row eight-point scoop.

## EVs and paired decision loss

| Quantity | Published Standard | Our natural cards | Our two-joker game |
|---|---:|---:|---:|
| Best set EV | -1.14 | -1.127877 +/- 0.007418 | -2.399727 +/- 0.007867 |
| 66-middle EV | -1.68 | -1.653788 +/- 0.007845 | -2.835644 +/- 0.008004 |
| Loss from choosing 66-middle | 0.53 | 0.525911 +/- 0.006661 | 0.435918 +/- 0.006490 |
| Best set frequency in loaded/exported strategy | 100% displayed | 98.4127% | 85.6000% |

All +/- values are approximate 95% Monte Carlo margins. The paired loss uses
common deals, not independent errors on the two EVs. The website reports a
rounded loss of 0.53; its separately rounded EVs subtract to 0.54. We preserve the
reported loss rather than reconstructing it from rounded values.

The natural result agrees on the selected set and approximately 0.53-point penalty.
Absolute EVs are slightly less negative in our evaluation; in particular the
alternative's difference is larger than our sampling error plus display rounding.
The two evaluations use different opponent policies. Our compressed trained
strategy, the website's unpublished policy, finite training and the website's
unreported numerical uncertainty can all affect this comparison. This single
example cannot identify the cause or establish equal solving accuracy.

The public example is labelled Standard. The joker result evaluates the same
seven natural cards in our two-joker game; it is not a comparison with an independently
published joker EV. Opponents may hold jokers even though hero has none, which
changes hand values and the relative merits of arrangements. Our joker rules are
private-only jokers, natural-only boards, best legal completion within each chosen
five, and no five of a kind.

## Row-by-row contributions

Each value includes both boards. Entries are mean +/- approximate 95% margin.

### Best set

| Contribution | Published Standard | Our natural cards | Our two-joker game |
|---|---:|---:|---:|
| Top | +0.07 | +0.067687 +/- 0.001916 | +0.020846 +/- 0.001848 |
| Middle | -1.51 | -1.509901 +/- 0.003457 | -1.626049 +/- 0.003366 |
| Bottom | +0.41 | +0.425238 +/- 0.005576 | -0.559904 +/- 0.005762 |
| Scoop | -0.11 | -0.110902 +/- 0.001594 | -0.234621 +/- 0.001939 |
| Total | -1.14 | -1.127877 +/- 0.007418 | -2.399727 +/- 0.007867 |

### 66-middle alternative

| Contribution | Published Standard | Our natural cards | Our two-joker game |
|---|---:|---:|---:|
| Top | +0.07 | +0.067687 +/- 0.001916 | +0.020846 +/- 0.001848 |
| Middle | -0.63 | -0.624209 +/- 0.003995 | -0.817713 +/- 0.003849 |
| Bottom | -0.98 | -0.960190 +/- 0.005437 | -1.782025 +/- 0.005368 |
| Scoop | -0.14 | -0.137076 +/- 0.001831 | -0.256753 +/- 0.002068 |
| Total | -1.68 | -1.653788 +/- 0.007845 | -2.835644 +/- 0.008004 |

## Method and provenance

- Natural export: 16,753,593,689 training iterations; source digest
  `7781230519078998620`, record CRC32 `b2df5cb4`.
- Joker export: 5,000,000,000 training iterations; source digest
  `839384857592616064`, record CRC32 `f1ece86e`.
- Both are actual deployed top-four average-policy exports. No full checkpoint
  was available or substituted; reported frequencies are the renormalized byte-weight
  frequencies in those exports. They are not claims about exact equilibrium frequencies.
- Each model searches all 105 actions on 50,000 conditional physical deals.
  Its two named arrangements are evaluated on 2,000,000 fresh conditional deals.
- Opponent actions are integrated over their entire exported mixture on every
  deal, rather than sampling one action. Opponent policy lookup uses only the
  opponent's private hand. Hero blockers are respected.
- Both boards and all rows are scored jointly; the scoop is not estimated by
  multiplying marginal win probabilities.
- Six independent worker RNG streams per phase, seed 456, and disjoint selection/
  holdout seed families. `results.jsonl` records the budgets, errors, source identity
  and wall times. Standard errors treat independent physical deals as the samples.
- A separate check compares all five component totals with native direct scoring
  and the native dense matrix for 42,000 action pairs. Component additivity and
  paired-mean identities are checked in the result files.
- The natural and joker runs took approximately 11.1 and 15.8 seconds respectively
  on this Mac; this is an evaluation measurement, not training throughput.

## Reproduce

From the PokerCFR root, with PokerLibrary in the sibling directory:

```bash
c++ -O3 -DNDEBUG -std=c++20 -pthread -Itaiwanese -Icfr -Irazz -I../PokerLibrary \
  taiwanese/experiments/sfd-example/compare.cpp -o /tmp/taiwanese-example
/tmp/taiwanese-example /path/to/natural/strategy.bin /path/to/joker/strategy.bin \
  > /tmp/taiwanese-example-results.jsonl
```

`check.cpp` includes the same implementation and checks component scoring without
running the Monte Carlo comparison; compile it with the same flags. The code does
not train, alter checkpoints, contact the website, or require SQLite. The website's
reference numbers are preserved separately in `reference.json`.
