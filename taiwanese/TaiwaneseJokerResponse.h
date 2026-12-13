#ifndef POKERCFR_TAIWANESE_JOKER_RESPONSE_H
#define POKERCFR_TAIWANESE_JOKER_RESPONSE_H
#include "TaiwaneseCanonicalGame.h"
#include "TaiwaneseJokerGame.h"
namespace TAIWANESE::joker {
template <class Solver>
inline std::array<double, ACTIONS> frozen_policy(const Game &game, const Solver &solver, const Hand &hand) {
    const auto c = canonicalise(hand);
    const auto id = game.row(c.index);
    std::array<double, ACTIONS> raw{};
    if (id == std::numeric_limits<size_t>::max())
        raw.fill(1.0 / ACTIONS);
    else
        solver.average_strategy(id, ACTIONS, raw.data());
    const auto projected = c.project(raw);
    std::array<double, ACTIONS> physical{};
    for (int a = 0; a < ACTIONS; a++)
        physical[a] = projected[c.canonical_action(a)];
    return physical;
}
template <class Solver>
inline std::array<double, ACTIONS> estimate_values(const Game &game, const Solver &solver, const Hand &hand,
                                                   uint64_t deals, uint64_t seed) {
    if (!deals)
        throw std::invalid_argument("Response needs positive deal count");
    std::mt19937_64 rng(seed);
    std::array<double, ACTIONS> mean{};
    for (uint64_t i = 0; i < deals; i++) {
        const auto d = random_deal(rng, &hand);
        const auto matrix = payoff_matrix(evaluate(d));
        const auto opponent = frozen_policy(game, solver, d.hands[1]);
        const auto values = mixture_values(matrix, opponent, 0);
        for (int a = 0; a < ACTIONS; a++)
            mean[a] += values[a];
    }
    for (auto &v : mean)
        v /= double(deals);
    return mean;
}
template <class Solver>
inline ResponseReport
evaluate_response(const Game &game, const Solver &solver, uint64_t hands, uint64_t selection,
                  uint64_t holdout, uint64_t seed = 123,
                  const std::function<void(const ResponseObservation &)> &observe = {}) {
    if (hands < 2 || selection < 2 || holdout < 2)
        throw std::invalid_argument("Response counts must be at least two");
    std::mt19937_64 rng(seed);
    double mean = 0, m2 = 0;
    for (uint64_t i = 0; i < hands; i++) {
        const auto physical = random_deal(rng).hands[0];
        const auto canonical = canonicalise(physical);
        const auto hand = Indexer::hand(canonical.masks, canonical.jokers);
        const auto selected = estimate_values(game, solver, hand, selection,
                                              uint64_t(canonical.index) * 0x9E3779B97F4A7C15ULL +
                                                  (seed ^ 0xA0761D6478BD642FULL));
        const int action = int(std::max_element(selected.begin(), selected.end()) - selected.begin());
        const auto fresh = estimate_values(game, solver, hand, holdout, rng());
        const auto policy = frozen_policy(game, solver, hand);
        double baseline = 0;
        for (int a = 0; a < ACTIONS; a++)
            baseline += policy[a] * fresh[a];
        const double gain = fresh[action] - baseline, delta = gain - mean;
        mean += delta / double(i + 1);
        m2 += delta * (gain - mean);
        if (observe)
            observe({i, canonical.index, action, fresh[action], baseline, gain});
    }
    return {mean, std::sqrt(std::max(0.0, m2) / double(hands - 1) / double(hands)), hands, selection,
            holdout};
}
} // namespace TAIWANESE::joker
#endif
