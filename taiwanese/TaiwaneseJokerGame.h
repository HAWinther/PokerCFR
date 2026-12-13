#ifndef POKERCFR_TAIWANESE_JOKER_GAME_H
#define POKERCFR_TAIWANESE_JOKER_GAME_H
#include "MCCFR.h"
#include "TaiwaneseJokerIndex.h"
namespace TAIWANESE::joker {
// Reuses PokerCFR's simultaneous CFR update and resident checkpoint backend unchanged.
class Game {
    size_t rows_;
    uint32_t first_;

  public:
    static constexpr bool shared_simultaneous_policy = true;
    struct Cached {
        Deal physical;
        std::array<CanonicalHand, 2> canonical;
        Matrix matrix;
    };
    struct State {
        std::shared_ptr<const Cached> data;
        int stage = 0;
        std::array<int, 2> chosen{-1, -1};
    };
    explicit Game(size_t rows = Indexer::HANDS, uint32_t first = 0) : rows_(rows), first_(first) {
        if (!rows || first >= Indexer::HANDS || rows > Indexer::HANDS - first)
            throw std::invalid_argument("Invalid joker hand window");
    }
    std::string name() const {
        return "Taiwanese joker2 shared-exact v1 joker-index-v1 legal-final-five-v1 private54-board52 "
               "weights=1,2,3 scoop=8 boards=2 first=" +
               std::to_string(first_) + " rows=" + std::to_string(rows_);
    }
    size_t num_infosets() const { return rows_; }
    int max_actions() const { return ACTIONS; }
    bool full_resolution() const { return first_ == 0 && rows_ == Indexer::HANDS; }
    uint32_t first_id() const { return first_; }
    size_t row(uint32_t id) const {
        return id >= first_ && uint64_t(id) - first_ < rows_ ? size_t(id - first_)
                                                             : std::numeric_limits<size_t>::max();
    }
    State prepare(Deal d) const {
        auto data = std::make_shared<Cached>();
        data->physical = d;
        for (int p = 0; p < 2; p++)
            data->canonical[p] = canonicalise(d.hands[p]);
        data->matrix = payoff_matrix(evaluate(d));
        return {std::move(data), 0, {-1, -1}};
    }
    State deal(std::mt19937_64 &rng) const { return prepare(random_deal(rng)); }
    State conditional_deal(const State &s, int p, std::mt19937_64 &rng) const {
        if (p < 0 || p > 1 || !s.data)
            throw std::invalid_argument("Invalid conditional seat");
        auto d = random_deal(rng, &s.data->physical.hands[p]);
        if (p)
            std::swap(d.hands[0], d.hands[1]);
        return prepare(d);
    }
    bool is_terminal(const State &s) const { return s.stage == 2; }
    int current_player(const State &s) const { return s.stage; }
    int num_actions(const State &) const { return ACTIONS; }
    void apply(State &s, int a) const {
        if (s.stage < 0 || s.stage > 1 || a < 0 || a >= ACTIONS)
            throw std::invalid_argument("Invalid joker action");
        s.chosen[s.stage++] = a;
    }
    size_t simultaneous_infoset(const State &s, int p) const {
        if (p < 0 || p > 1 || !s.data)
            throw std::invalid_argument("Invalid joker seat");
        return row(s.data->canonical[p].index);
    }
    size_t infoset(const State &s) const { return simultaneous_infoset(s, s.stage); }
    void simultaneous_project(const State &s, int p, double *values) const {
        if (!s.data || p < 0 || p > 1)
            throw std::invalid_argument("Invalid joker projection");
        if (!s.data->canonical[p].nontrivial())
            return;
        std::array<double, ACTIONS> v{};
        std::copy(values, values + ACTIONS, v.begin());
        const auto projected = s.data->canonical[p].project(v);
        std::copy(projected.begin(), projected.end(), values);
    }
    void simultaneous_values(const State &s, int p, const double *opponent, double *values) const {
        if (p < 0 || p > 1 || !s.data)
            throw std::invalid_argument("Invalid joker seat");
        std::array<double, ACTIONS> physical{};
        const auto &own = s.data->canonical[p];
        const auto &other = s.data->canonical[1 - p];
        for (int a = 0; a < ACTIONS; a++)
            physical[other.input_action(a)] = opponent[a];
        const auto ev = mixture_values(s.data->matrix, physical, p);
        for (int a = 0; a < ACTIONS; a++)
            values[a] = ev[own.input_action(a)];
        simultaneous_project(s, p, values);
    }
    double utility(const State &s, int p) const {
        if (!is_terminal(s) || !s.data || p < 0 || p > 1)
            throw std::invalid_argument("Invalid joker terminal");
        const int a = s.data->canonical[0].input_action(s.chosen[0]),
                  b = s.data->canonical[1].input_action(s.chosen[1]);
        const int v = s.data->matrix[a * ACTIONS + b];
        return p ? -v : v;
    }
};
} // namespace TAIWANESE::joker
#endif
