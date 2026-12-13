#ifndef POKERCFR_TAIWANESE_JOKER_H
#define POKERCFR_TAIWANESE_JOKER_H
#include "Taiwanese.h"
#include <chrono>
#include <vector>

namespace TAIWANESE::joker {
// Physical IDs 0..51 use PokerLibrary's shcd/A23456789TJQK encoding; 52/53 are jokers.
using Hand = std::array<uint8_t, 7>;
using Board = std::array<uint8_t, 5>;
struct Deal {
    std::array<Hand, 2> hands;
    std::array<Board, 2> board;
};
inline void validate(const Deal &d) {
    uint64_t used = 0;
    auto add = [&](unsigned c, unsigned limit) {
        if (c >= limit)
            throw std::invalid_argument("Invalid joker-variant card (boards must be natural)");
        const uint64_t bit = uint64_t(1) << c;
        if (used & bit)
            throw std::invalid_argument("Duplicate physical card");
        used |= bit;
    };
    for (const auto &h : d.hands)
        for (auto c : h)
            add(c, 54);
    for (const auto &b : d.board)
        for (auto c : b)
            add(c, 52);
}
inline void validate_hand(const Hand &h) {
    uint64_t used = 0;
    for (auto c : h) {
        if (c >= 54 || (used & (uint64_t(1) << c)))
            throw std::invalid_argument("Invalid seven-card joker hand");
        used |= uint64_t(1) << c;
    }
}
inline Deal random_deal(std::mt19937_64 &rng, const Hand *hero = nullptr) {
    Deal d{};
    uint64_t used = 0;
    if (hero) {
        validate_hand(*hero);
        d.hands[0] = *hero;
        for (auto c : *hero)
            used |= uint64_t(1) << c;
    }
    std::array<uint8_t, 54> deck{};
    int n = 0;
    for (int c = 0; c < 54; c++)
        if (!(used & (uint64_t(1) << c)))
            deck[n++] = uint8_t(c);
    const int private_count = hero ? 7 : 14;
    for (int i = 0; i < private_count; i++) {
        std::uniform_int_distribution<int> pick(i, n - 1);
        std::swap(deck[i], deck[pick(rng)]);
    }
    int at = 0;
    for (int p = hero ? 1 : 0; p < 2; p++)
        for (auto &c : d.hands[p]) {
            c = deck[at++];
            used |= uint64_t(1) << c;
        }
    // Draw boards uniformly from the remaining NATURAL cards, never from a 54-card deck.
    n = 0;
    for (int c = 0; c < 52; c++)
        if (!(used & (uint64_t(1) << c)))
            deck[n++] = uint8_t(c);
    for (int i = 0; i < 10; i++) {
        std::uniform_int_distribution<int> pick(i, n - 1);
        std::swap(deck[i], deck[pick(rng)]);
    }
    at = 0;
    for (auto &b : d.board)
        for (auto &c : b)
            c = deck[at++];
    return d;
}
inline const auto &binom() {
    static const auto table = [] {
        std::array<std::array<uint32_t, 6>, 53> t{};
        for (int n = 0; n <= 52; n++) {
            t[n][0] = 1;
            for (int k = 1; k <= 5; k++)
                t[n][k] = n ? t[n - 1][k - 1] + t[n - 1][k] : 0;
        }
        return t;
    }();
    return table;
}
template <size_t N> inline uint32_t subset_index(std::array<uint8_t, N> cards) {
    std::sort(cards.begin(), cards.end());
    uint32_t id = 0;
    for (size_t i = 0; i < N; i++)
        id += binom()[cards[i]][i + 1];
    return id;
}
// Exact completion tables, not a hand-strength abstraction. A completed five is always a
// legal five-natural-card hand. Thus five of a kind and duplicate substitutions are impossible.
class WildTables {
  public:
    std::vector<Rank> one, two;
    WildTables() : one(binom()[52][4]), two(binom()[52][3]) {
        const auto &c = binom();
        std::array<Card, 5> five{};
        for (int e = 4; e < 52; e++)
            for (int d = 3; d < e; d++)
                for (int b = 2; b < d; b++)
                    for (int a = 1; a < b; a++)
                        for (int z = 0; z < a; z++) {
                            five = {Card(z), Card(a), Card(b), Card(d), Card(e)};
                            const Rank value = EVALUATORS::HighPoker::FastRankingHigh5(five.data());
                            const std::array<int, 5> ids{z, a, b, d, e};
                            for (int omit = 0; omit < 5; omit++) {
                                uint32_t id = 0;
                                int k = 1;
                                for (int i = 0; i < 5; i++)
                                    if (i != omit)
                                        id += c[ids[i]][k++];
                                one[id] = std::max(one[id], value);
                            }
                        }
        for (int d = 3; d < 52; d++)
            for (int b = 2; b < d; b++)
                for (int a = 1; a < b; a++)
                    for (int z = 0; z < a; z++) {
                        const std::array<int, 4> ids{z, a, b, d};
                        const Rank value = one[c[z][1] + c[a][2] + c[b][3] + c[d][4]];
                        for (int omit = 0; omit < 4; omit++) {
                            uint32_t id = 0;
                            int k = 1;
                            for (int i = 0; i < 4; i++)
                                if (i != omit)
                                    id += c[ids[i]][k++];
                            two[id] = std::max(two[id], value);
                        }
                    }
    }
    size_t bytes() const { return (one.size() + two.size()) * sizeof(Rank); }
};
inline const WildTables &wild_tables() {
    static const WildTables t;
    return t;
}
// Internal, validated-card evaluator. Substitution legality depends ONLY on this chosen five.
inline Rank five_unchecked(const std::array<uint8_t, 5> &cards) {
    std::array<uint8_t, 4> four{};
    int n = 0;
    for (auto c : cards)
        if (c < 52) {
            if (n < 4)
                four[n] = c;
            ++n;
        }
    if (n == 5) {
        std::array<Card, 5> natural{};
        for (int i = 0; i < 5; i++)
            natural[i] = Card(cards[i]);
        return EVALUATORS::HighPoker::FastRankingHigh5(natural.data());
    }
    if (n == 4)
        return wild_tables().one[subset_index(four)];
    if (n == 3)
        return wild_tables().two[subset_index(std::array<uint8_t, 3>{four[0], four[1], four[2]})];
    throw std::invalid_argument("At most two jokers are supported");
}
inline Rank five(const std::array<uint8_t, 5> &cards) {
    uint64_t used = 0;
    for (auto c : cards) {
        if (c >= 54 || (used & (uint64_t(1) << c)))
            throw std::invalid_argument("Invalid chosen five");
        used |= uint64_t(1) << c;
    }
    return five_unchecked(cards);
}
// Independent substitution oracle: no completion lookup, fast ranker, or row cache.
inline Rank reference_five(const std::array<uint8_t, 5> &cards) {
    std::array<Card, 5> natural{};
    std::array<int, 2> positions{};
    int jokers = 0;
    uint64_t used = 0, physical = 0;
    for (int i = 0; i < 5; i++) {
        const auto c = cards[i];
        if (c >= 54 || (physical & (uint64_t(1) << c)))
            throw std::invalid_argument("Invalid chosen five");
        physical |= uint64_t(1) << c;
        if (c >= 52)
            positions[jokers++] = i;
        else {
            natural[i] = Card(c);
            used |= uint64_t(1) << c;
        }
    }
    Rank best = 0;
    if (!jokers)
        return EVALUATORS::HighPoker::ComputeRankingHigh(natural.data(), 5);
    for (int a = 0; a < 52; a++)
        if (!(used & (uint64_t(1) << a))) {
            natural[positions[0]] = Card(a);
            if (jokers == 1)
                best = std::max(best, EVALUATORS::HighPoker::ComputeRankingHigh(natural.data(), 5));
            else
                for (int b = a + 1; b < 52; b++)
                    if (!(used & (uint64_t(1) << b))) {
                        natural[positions[1]] = Card(b);
                        best = std::max(best, EVALUATORS::HighPoker::ComputeRankingHigh(natural.data(), 5));
                    }
        }
    return best;
}
inline Rank reference_high(const uint8_t *cards, int n) {
    Rank best = 0;
    for (int a = 0; a < n; a++)
        for (int b = a + 1; b < n; b++)
            for (int c = b + 1; c < n; c++)
                for (int d = c + 1; d < n; d++)
                    for (int e = d + 1; e < n; e++)
                        best = std::max(best,
                                        reference_five({cards[a], cards[b], cards[c], cards[d], cards[e]}));
    return best;
}
inline Parts evaluate_parts_unchecked(const Hand &h, const Board &b) {
    TAIWANESE::Hand natural{};
    TAIWANESE::Board board{};
    bool has_joker = false;
    for (int i = 0; i < 7; i++) {
        has_joker |= h[i] >= 52;
        natural[i] = Card(h[i] < 52 ? h[i] : 0);
    }
    for (int i = 0; i < 5; i++)
        board[i] = Card(b[i]);
    if (!has_joker)
        return TAIWANESE::evaluate_parts(natural, board);
    Parts out{};
    std::array<Rank, 21> omaha{};
    std::array<Card, 7> seven{};
    std::copy(board.begin(), board.end(), seven.begin());
    const Rank board_rank = EVALUATORS::HighPoker::FastRankingHigh5(board.data());
    for (int a = 0; a < 7; a++) {
        if (h[a] < 52) {
            seven[5] = natural[a];
            out.top[a] = EVALUATORS::HighPoker::FastRankingHigh(seven.data(), 6);
        } else {
            out.top[a] = board_rank;
            for (int omit = 0; omit < 5; omit++) {
                std::array<uint8_t, 5> f{};
                f[0] = h[a];
                int k = 1;
                for (int i = 0; i < 5; i++)
                    if (i != omit)
                        f[k++] = b[i];
                out.top[a] = std::max(out.top[a], five_unchecked(f));
            }
        }
    }
    for (int a = 0; a < 7; a++)
        for (int z = a + 1; z < 7; z++) {
            const int p = pair_index(a, z);
            for (int i = 0; i < 5; i++)
                for (int j = i + 1; j < 5; j++)
                    for (int k = j + 1; k < 5; k++)
                        omaha[p] = std::max(omaha[p], five_unchecked({h[a], h[z], b[i], b[j], b[k]}));
            if (h[a] < 52 && h[z] < 52) {
                seven[5] = natural[a];
                seven[6] = natural[z];
                out.middle[p] = EVALUATORS::HighPoker::FastRankingHigh(seven.data(), 7);
            } else
                out.middle[p] = std::max({out.top[a], out.top[z], omaha[p]});
        }
    for (int a = 0; a < 7; a++)
        for (int z = a + 1; z < 7; z++)
            for (int c = z + 1; c < 7; c++) {
                std::array<int, 4> ids{};
                int n = 0;
                for (int i = 0; i < 7; i++)
                    if (i != a && i != z && i != c)
                        ids[n++] = i;
                auto &value = out.bottom[triple_index(a, z, c)];
                for (int i = 0; i < 4; i++)
                    for (int j = i + 1; j < 4; j++)
                        value = std::max(value, omaha[pair_index(ids[i], ids[j])]);
            }
    return out;
}
inline Parts evaluate_parts(const Hand &h, const Board &b) {
    validate_hand(h);
    uint64_t used = 0;
    for (auto c : h)
        used |= uint64_t(1) << c;
    for (auto c : b) {
        if (c >= 52 || (used & (uint64_t(1) << c)))
            throw std::invalid_argument("Invalid natural board");
        used |= uint64_t(1) << c;
    }
    return evaluate_parts_unchecked(h, b);
}
inline PartTables evaluate(const Deal &d) {
    validate(d);
    PartTables p{};
    for (int s = 0; s < 2; s++)
        for (int b = 0; b < 2; b++)
            p[s][b] = evaluate_parts_unchecked(d.hands[s], d.board[b]);
    return p;
}
inline ActionRanks reference_action_ranks(const Hand &h, const Board &b, int id) {
    const auto &a = actions().at(size_t(id));
    std::array<uint8_t, 7> cards{};
    std::copy(b.begin(), b.end(), cards.begin());
    cards[5] = h[a.top];
    const Rank top = reference_high(cards.data(), 6);
    cards[5] = h[a.middle[0]];
    cards[6] = h[a.middle[1]];
    const Rank middle = reference_high(cards.data(), 7);
    Rank bottom = 0;
    for (int i = 0; i < 4; i++)
        for (int j = i + 1; j < 4; j++)
            for (int x = 0; x < 5; x++)
                for (int y = x + 1; y < 5; y++)
                    for (int z = y + 1; z < 5; z++)
                        bottom = std::max(bottom,
                                          reference_five({h[a.bottom[i]], h[a.bottom[j]], b[x], b[y], b[z]}));
    return {{top, middle, bottom}};
}
} // namespace TAIWANESE::joker
#endif
