#include "TaiwaneseJokerResponse.h"
#include "TaiwaneseResidentSolver.h"
#include <iostream>
#include <set>
namespace J = TAIWANESE::joker;
using namespace TAIWANESE;
static void check(bool b, const char *message) {
    if (!b)
        throw std::runtime_error(message);
}
template <class F> static void rejects(F f) {
    bool rejected = false;
    try {
        f();
    } catch (const std::exception &) {
        rejected = true;
    }
    check(rejected, "Invalid input accepted");
}
static uint8_t c(const char *text) { return uint8_t(card_id(Card(text))); }
static uint32_t burnside(int cards) {
    std::array<int, 4> perm{0, 1, 2, 3};
    uint64_t total = 0;
    do {
        std::array<bool, 4> seen{};
        std::vector<int> lengths;
        for (int s = 0; s < 4; s++)
            if (!seen[s]) {
                int n = 0, t = s;
                do {
                    seen[t] = true;
                    ++n;
                    t = perm[t];
                } while (!seen[t]);
                lengths.push_back(n);
            }
        std::array<uint64_t, 8> dp{};
        dp[0] = 1;
        for (int rank = 0; rank < 13; rank++)
            for (int len : lengths)
                for (int k = cards; k >= len; k--)
                    dp[k] += dp[k - len];
        total += dp[cards];
    } while (std::next_permutation(perm.begin(), perm.end()));
    check(total % 24 == 0, "Burnside integrality");
    return uint32_t(total / 24);
}
// A single active hand exercises real joker updates without a full table or production solve.
class FixtureGame : public J::Game {
  public:
    static J::Hand fixed() { return {52, 53, 0, 13, 26, 1, 14}; }
    FixtureGame() : J::Game(1, J::canonicalise(fixed()).index) {}
    std::string name() const { return "joker-native-restart-fixture-v1"; }
    State deal(std::mt19937_64 &rng) const {
        const auto hero = fixed();
        auto d = J::random_deal(rng, &hero);
        if (rng() & 1)
            std::swap(d.hands[0], d.hands[1]);
        return prepare(d);
    }
};
int main() {
    try {
        std::mt19937_64 rng(456);
        const auto &tables = J::wild_tables();
        check(tables.bytes() == 2342600, "Completion-table size");
        check(std::all_of(tables.one.begin(), tables.one.end(), [](Rank r) { return r != 0; }),
              "Unfilled one-joker entry");
        check(std::all_of(tables.two.begin(), tables.two.end(), [](Rank r) { return r != 0; }),
              "Unfilled two-joker entry");
        const std::array<std::array<uint8_t, 5>, 7> cases{{{52, c("Ks"), c("Qs"), c("Js"), c("Ts")},
                                                           {52, 53, c("Qs"), c("Js"), c("Ts")},
                                                           {52, c("As"), c("Ah"), c("Ac"), c("Ad")},
                                                           {52, 53, c("As"), c("Ah"), c("Ac")},
                                                           {52, 53, c("2s"), c("3s"), c("4s")},
                                                           {52, 53, c("As"), c("2h"), c("3c")},
                                                           {52, c("As"), c("Ah"), c("Ks"), c("Kh")}}};
        for (const auto &f : cases)
            check(J::five(f) == J::reference_five(f), "Targeted joker five oracle");
        const std::array<Card, 5> quads{Card("As"), Card("Ah"), Card("Ac"), Card("Ad"), Card("Ks")};
        check(J::five(cases[2]) == EVALUATORS::HighPoker::ComputeRankingHigh(quads.data(), 5),
              "Five of a kind must be impossible");
        for (int n = 0; n < 600; n++) {
            auto d = J::random_deal(rng);
            std::array<uint8_t, 5> five{};
            std::copy(d.board[0].begin(), d.board[0].end(), five.begin());
            if (n % 3 > 0)
                five[0] = 52;
            if (n % 3 == 2)
                five[1] = 53;
            check(J::five(five) == J::reference_five(five), "Random substitution oracle");
        }
        rejects([] { (void)J::five({52, 52, 0, 1, 2}); });
        rejects([] { (void)J::five({54, 53, 0, 1, 2}); });
        rejects([] { (void)J::five({52, 53, 0, 0, 1}); });
        const auto &index = J::Indexer::instance();
        check(burnside(7) == 6009159 && burnside(6) == 962988 && burnside(5) == 134459,
              "Independent joker index counts");
        for (uint32_t edge : {0u, 6009158u, 6009159u, 6972146u, 6972147u, 7106605u}) {
            const auto [m, j] = index.unrank(edge);
            check(index.rank(m, j) == edge, "Index boundary");
        }
        for (int n = 0; n < 2500; n++) {
            const auto id = uint32_t(rng() % J::Indexer::HANDS);
            const auto [m, j] = index.unrank(id);
            const auto h = J::Indexer::hand(m, j);
            const auto canonical = J::canonicalise(h);
            check(canonical.index == id, "Joker index round trip");
            for (int a = 0; a < ACTIONS; a++)
                check(canonical.input_action(canonical.canonical_action(a)) == a, "Joker action round trip");
            if (!j)
                check(HandIndexer::instance().rank(m) == id, "Natural IDs changed");
        }
        rejects([&] { index.unrank(J::Indexer::HANDS); });
        // All suit permutations and both physical joker identities must produce the same physical policy.
        const std::array<J::Hand, 3> hands{{{c("As"), c("Ah"), c("2s"), c("2h"), c("3s"), 52, 53},
                                            {c("As"), c("Ah"), c("2s"), c("2h"), c("3s"), c("3h"), 53},
                                            {c("As"), c("Ah"), c("2s"), c("2h"), c("3s"), c("3h"), c("Kd")}}};
        std::array<double, ACTIONS> raw{};
        for (int a = 0; a < ACTIONS; a++)
            raw[a] = double(a + 1);
        for (const auto &h : hands) {
            const auto original = J::canonicalise(h);
            std::set<J::Hand> physical_orbit;
            const auto projected = original.project(raw);
            check(original.project(projected) == projected, "Joker projection idempotence");
            std::array<int, 4> suits{0, 1, 2, 3};
            do {
                for (int swap = 0; swap < 2; swap++) {
                    auto changed = h;
                    for (auto &card : changed)
                        card = uint8_t(card < 52 ? suits[card / 13] * 13 + card % 13
                                       : swap    ? 105 - card
                                                 : card);
                    auto key = changed;
                    std::sort(key.begin(), key.end());
                    physical_orbit.insert(key);
                    const auto other = J::canonicalise(changed);
                    check(other.index == original.index, "Joker identity or suit changed index");
                    const auto q = other.project(raw);
                    for (int a = 0; a < ACTIONS; a++)
                        check(std::abs(projected[original.canonical_action(a)] -
                                       q[other.canonical_action(a)]) < 1e-12,
                              "Joker symmetry changed policy");
                }
            } while (std::next_permutation(suits.begin(), suits.end()));
            check(physical_orbit.size() == original.orbit, "Physical joker orbit multiplicity");
        }
        // Every card-order permutation, including moving either physical joker through all slots.
        std::array<int, 7> order{0, 1, 2, 3, 4, 5, 6};
        const auto base = J::canonicalise(hands[0]);
        const auto base_policy = base.project(raw);
        do {
            J::Hand h{};
            std::array<uint8_t, 7> map{};
            for (int i = 0; i < 7; i++) {
                h[i] = hands[0][order[i]];
                map[order[i]] = uint8_t(i);
            }
            const auto other = J::canonicalise(h);
            const auto q = other.project(raw);
            check(other.index == base.index, "Card order changed joker index");
            for (int a = 0; a < ACTIONS; a++)
                check(std::abs(q[other.canonical_action(mapped_action(a, map))] -
                               base_policy[base.canonical_action(a)]) < 1e-12,
                      "Card order changed joker policy");
        } while (std::next_permutation(order.begin(), order.end()));
        // Natural fast path and every selected-set rank against independent subset/substitution enumeration.
        for (int n = 0; n < 9; n++) {
            const auto natural = TAIWANESE::random_deal(rng);
            J::Deal d{};
            for (int p = 0; p < 2; p++)
                for (int i = 0; i < 7; i++)
                    d.hands[p][i] = uint8_t(card_id(natural.hands[p][i]));
            for (int b = 0; b < 2; b++)
                for (int i = 0; i < 5; i++)
                    d.board[b][i] = uint8_t(card_id(natural.board[b][i]));
            const auto a = TAIWANESE::evaluate(natural), z = J::evaluate(d);
            check(payoff_matrix(a) == payoff_matrix(z), "Natural-card equivalence");
            if (n % 3)
                d.hands[0][0] = 52;
            if (n % 3 == 2)
                d.hands[0][1] = 53;
            const auto parts = J::evaluate(d);
            const auto matrix = payoff_matrix(parts);
            check(matrix == payoff_matrix_reference(parts), "Joker matrix scoring");
            for (int b = 0; b < 2; b++)
                for (int action = 0; action < ACTIONS; action += n < 3 ? 1 : 21)
                    check(action_ranks(parts[0][b], action).ranks ==
                              J::reference_action_ranks(d.hands[0], d.board[b], action).ranks,
                          "Joker selected-set oracle");
            std::swap(d.hands[0], d.hands[1]);
            const auto swapped = payoff_matrix(J::evaluate(d));
            for (int x = 0; x < ACTIONS; x++)
                for (int y = 0; y < ACTIONS; y++)
                    check(matrix[x * ACTIONS + y] == -swapped[y * ACTIONS + x], "Joker payoff antisymmetry");
        }
        // Replacements may match an omitted board card, an opponent card, or the other board.
        J::Deal d = J::random_deal(rng, &hands[0]);
        const auto before = J::evaluate_parts(d.hands[0], d.board[0]);
        std::swap(d.hands[1][0], d.board[1][0]);
        const auto after = J::evaluate_parts(d.hands[0], d.board[0]);
        check(before.top == after.top && before.middle == after.middle && before.bottom == after.bottom,
              "Outside cards restrict substitution");
        d.board[0][0] = 53;
        rejects([&] { J::validate(d); });
        // A joker can copy As even though As is on the board, when that As is omitted
        // from the final Omaha five: J,Ks + Qs,Js,Ts becomes the royal flush.
        const J::Hand omitted_hand{52, c("Ks"), c("2h"), c("3h"), c("4h"), c("5h"), c("6h")};
        const J::Board omitted_board{c("As"), c("Qs"), c("Js"), c("Ts"), c("9d")};
        const int omitted_action = action_id(4, (1 << 5) | (1 << 6));
        const auto royal = J::five({c("As"), c("Ks"), c("Qs"), c("Js"), c("Ts")});
        check(action_ranks(J::evaluate_parts(omitted_hand, omitted_board), omitted_action).ranks[2] == royal,
              "Omitted board card incorrectly blocks substitution");
        const J::Hand independent{52, c("As"), c("Ah"), c("Ac"), c("2s"), c("2h"), c("2c")};
        const J::Board spades{c("Ks"), c("Qs"), c("Js"), c("Ts"), c("2d")},
            hearts{c("Kh"), c("Qh"), c("Jh"), c("Th"), c("3d")};
        check(J::evaluate_parts(independent, spades).top[0] == royal &&
                  J::evaluate_parts(independent, hearts).top[0] == royal,
              "Joker must optimize separately on each board, ignoring other rows");
        uint64_t hero_jokers = 0, conditional_second = 0;
        for (int n = 0; n < 20000; n++) {
            const auto deal = J::random_deal(rng);
            J::validate(deal);
            for (auto card : deal.hands[0])
                hero_jokers += card >= 52;
            const auto conditional = J::random_deal(rng, &hands[1]);
            J::validate(conditional);
            check(conditional.hands[0] == hands[1], "Conditional hand changed");
            for (auto card : conditional.hands[1])
                conditional_second += card >= 52;
        }
        check(std::abs(double(hero_jokers) / 20000 - 14.0 / 54) < .02, "Wrong private joker probability");
        check(std::abs(double(conditional_second) / 20000 - 7.0 / 47) < .02,
              "Wrong conditional joker probability");
        // The game adapter applies canonical actions to the same physical payoff matrix.
        const J::Game game;
        const auto state = game.prepare(J::random_deal(rng, &hands[0]));
        std::array<double, ACTIONS> opponent{}, values{};
        for (int p = 0; p < 2; p++) {
            opponent = state.data->canonical[1 - p].project(raw);
            double total = std::accumulate(opponent.begin(), opponent.end(), 0.0);
            for (auto &value : opponent)
                value /= total;
            game.simultaneous_values(state, p, opponent.data(), values.data());
            std::array<double, ACTIONS> expected{};
            for (int a = 0; a < ACTIONS; a++)
                for (int b = 0; b < ACTIONS; b++) {
                    auto terminal = state;
                    game.apply(terminal, p == 0 ? a : b);
                    game.apply(terminal, p == 0 ? b : a);
                    expected[a] += opponent[b] * game.utility(terminal, p);
                }
            expected = state.data->canonical[p].project(expected);
            for (int a = 0; a < ACTIONS; a++)
                check(std::abs(expected[a] - values[a]) < 1e-12,
                      "Joker game adapter nonuniform terminal-value oracle");
        }
        // Zero-iteration native checkpoint smoke test. No learning or training is run here.
        const auto base_path =
            (std::filesystem::temp_directory_path() / "taiwanese-joker-test-XXXXXX").string();
        std::vector<char> temp(base_path.begin(), base_path.end());
        temp.push_back(0);
        char *directory = ::mkdtemp(temp.data());
        if (!directory)
            throw std::runtime_error("Cannot create test directory");
        const std::filesystem::path path = std::filesystem::path(directory) / "zero.twres";
        try {
            const J::Game small(8);
            resident::Solver<J::Game> fresh(small, 1024 * 1024, 42);
            fresh.save(path);
            resident::Solver<J::Game> loaded(small, path, 1024 * 1024, false);
            loaded.verify();
            check(loaded.iterations() == 0, "Checkpoint must not train");
            const auto response = J::evaluate_response(small, loaded, 2, 2, 2, 456);
            check(std::isfinite(response.gain) && std::isfinite(response.standard_error),
                  "Joker response finite");
            check(loaded.iterations() == 0, "Response must not train");
            rejects([&] {
                SharedCanonicalGame wrong(8);
                resident::Solver<SharedCanonicalGame> bad(wrong, path, 1024 * 1024, false);
            });
            const FixtureGame fixture;
            using FixtureSolver = resident::Solver<FixtureGame>;
            FixtureSolver continuous(fixture, 1024 * 1024, 71), split(fixture, 1024 * 1024, 71);
            continuous.iterate(120, 1, false);
            split.iterate(47, 1, false);
            const auto learned = std::filesystem::path(directory) / "fixture.twres";
            split.save(learned);
            FixtureSolver resumed(fixture, learned, 1024 * 1024, false);
            resumed.iterate(73, 1, false);
            resumed.verify();
            const auto a = continuous.raw_row(0), b = resumed.raw_row(0);
            check(a.updates > 0 && a.averaged > 0, "Fixture must exercise real regret and average updates");
            check(std::memcmp(&a, &b, sizeof(a)) == 0, "Learned joker serial restart row mismatch");
            check(continuous.state().rng == resumed.state().rng &&
                      continuous.state().digest == resumed.state().digest && resumed.iterations() == 120,
                  "Learned joker restart metadata mismatch");
            const auto sample = fixture.deal(rng);
            std::array<double, ACTIONS> policy{};
            resumed.average_strategy(0, ACTIONS, policy.data());
            const auto projected =
                sample.data->canonical[sample.data->canonical[0].index == fixture.first_id() ? 0 : 1].project(
                    policy);
            for (int action = 0; action < ACTIONS; action++)
                check(std::abs(policy[action] - projected[action]) < 1e-12, "Learned joker policy symmetry");
            FixtureSolver parallel(fixture, 1024 * 1024, 72);
            parallel.iterate(80, 2, true);
            parallel.verify();
            check(parallel.raw_row(0).updates > 0, "Parallel fixture must update real joker row");
            const auto parallel_path = std::filesystem::path(directory) / "parallel.twres";
            parallel.save(parallel_path);
            FixtureSolver resumed_parallel(fixture, parallel_path, 1024 * 1024, false);
            rejects([&] { resumed_parallel.iterate(1, 1, false); });
            resumed_parallel.iterate(20, 2, true);
            resumed_parallel.verify();
            std::filesystem::remove_all(directory);
        } catch (...) {
            std::filesystem::remove_all(directory);
            throw;
        }
        std::cout << "Joker evaluator/oracle, canonical symmetry, dealing, scoring, game adapter and "
                     "checkpoint/restart checks passed. Tiny fixtures only; no full solve.\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
