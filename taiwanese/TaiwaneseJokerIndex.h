#ifndef POKERCFR_TAIWANESE_JOKER_INDEX_H
#define POKERCFR_TAIWANESE_JOKER_INDEX_H
#include "TaiwaneseIndex.h"
#include "TaiwaneseJoker.h"
namespace TAIWANESE::joker {
class Indexer {
    std::vector<uint32_t> counts_;
    static size_t at(int lower, int slots, int cards) { return (size_t(lower) * 5 + slots) * 8 + cards; }
    uint32_t count(int lower, int slots, int cards) const { return counts_[at(lower, slots, cards)]; }
    Indexer() : counts_(8193 * 5 * 8) {
        for (int lower = 0; lower <= 8192; lower++)
            counts_[at(lower, 0, 0)] = 1;
        for (int lower = 8191; lower >= 0; lower--) {
            const int bits = std::popcount(unsigned(lower));
            for (int slots = 1; slots <= 4; slots++)
                for (int cards = 0; cards <= 7; cards++) {
                    uint64_t n = count(lower + 1, slots, cards);
                    if (bits <= cards)
                        n += count(lower, slots - 1, cards - bits);
                    if (n > UINT32_MAX)
                        throw std::overflow_error("Joker hand index count");
                    counts_[at(lower, slots, cards)] = uint32_t(n);
                }
        }
        if (count(0, 4, 7) != 6009159 || count(0, 4, 6) != 962988 || count(0, 4, 5) != 134459)
            throw std::logic_error("Joker canonical counts");
    }

  public:
    static constexpr uint32_t HANDS = 7106606;
    static constexpr std::array<uint32_t, 3> offsets{0, 6009159, 6972147};
    static const Indexer &instance() {
        static const Indexer i;
        return i;
    }
    uint32_t rank(const SuitMasks &masks, int jokers) const {
        if (jokers < 0 || jokers > 2)
            throw std::invalid_argument("Invalid joker count");
        uint32_t id = offsets[jokers];
        int lower = 0, remaining = 7 - jokers, slots = 4;
        for (auto mask : masks) {
            if (mask >= 8192 || mask < lower || std::popcount(mask) > remaining)
                throw std::invalid_argument("Invalid joker suit masks");
            id += count(lower, slots, remaining) - count(mask, slots, remaining);
            lower = mask;
            remaining -= std::popcount(mask);
            --slots;
        }
        if (remaining)
            throw std::invalid_argument("Wrong natural-card count");
        return id;
    }
    std::pair<SuitMasks, int> unrank(uint32_t id) const {
        if (id >= HANDS)
            throw std::out_of_range("Joker hand index");
        const int jokers = id < offsets[1] ? 0 : id < offsets[2] ? 1 : 2;
        id -= offsets[jokers];
        SuitMasks masks{};
        int lower = 0, remaining = 7 - jokers, slots = 4;
        for (auto &mask : masks) {
            const auto base = count(lower, slots, remaining);
            int lo = lower, hi = 8191;
            while (lo < hi) {
                const int mid = (lo + hi) / 2;
                if (id < base - count(mid + 1, slots, remaining))
                    hi = mid;
                else
                    lo = mid + 1;
            }
            mask = uint16_t(lo);
            id -= base - count(lo, slots, remaining);
            remaining -= std::popcount(mask);
            lower = lo;
            --slots;
        }
        if (id || remaining)
            throw std::logic_error("Invalid joker unrank");
        return {masks, jokers};
    }
    static Hand hand(const SuitMasks &masks, int jokers) {
        Hand h{};
        int n = 0;
        for (int s = 0; s < 4; s++)
            for (int r = 0; r < 13; r++)
                if (masks[s] & (1 << r)) {
                    if (n >= 7)
                        throw std::invalid_argument("Too many cards");
                    h[n++] = uint8_t(s * 13 + r);
                }
        if (jokers < 0 || jokers > 2 || n + jokers != 7)
            throw std::invalid_argument("Invalid indexed joker hand");
        for (int j = 0; j < jokers; j++)
            h[n++] = uint8_t(52 + j);
        return h;
    }
};
struct CanonicalHand {
    SuitMasks masks{};
    uint32_t index = 0;
    int jokers = 0;
    unsigned orbit = 0;
    std::array<uint8_t, 7> input_to_canonical{}, canonical_to_input{};
    int canonical_action(int a) const { return mapped_action(a, input_to_canonical); }
    int input_action(int a) const { return mapped_action(a, canonical_to_input); }
    std::array<int, ACTIONS> action_orbits() const {
        std::array<int, ACTIONS> reps{};
        std::iota(reps.begin(), reps.end(), 0);
        auto root = [&](int a) {
            while (reps[a] != a) {
                reps[a] = reps[reps[a]];
                a = reps[a];
            }
            return a;
        };
        auto merge = [&](const std::array<uint8_t, 7> &perm) {
            for (int a = 0; a < ACTIONS; a++) {
                const int x = root(a), y = root(mapped_action(a, perm));
                if (x != y)
                    reps[std::max(x, y)] = std::min(x, y);
            }
        };
        const auto h = Indexer::hand(masks, jokers);
        std::array<int, 54> pos{};
        pos.fill(-1);
        for (int i = 0; i < 7; i++)
            pos[h[i]] = i;
        for (int s = 0; s < 3; s++)
            if (masks[s] && masks[s] == masks[s + 1]) {
                std::array<uint8_t, 7> perm{};
                for (int i = 0; i < 7; i++) {
                    const int c = h[i], suit = c / 13, other = suit == s ? s + 1 : suit == s + 1 ? s : suit;
                    perm[i] = uint8_t(c >= 52 ? i : pos[other * 13 + c % 13]);
                }
                merge(perm);
            }
        if (jokers == 2) {
            std::array<uint8_t, 7> perm{0, 1, 2, 3, 4, 6, 5};
            merge(perm);
        }
        for (auto &a : reps)
            a = root(a);
        return reps;
    }
    bool nontrivial() const {
        if (jokers == 2)
            return true;
        for (int s = 0; s < 3; s++)
            if (masks[s] && masks[s] == masks[s + 1])
                return true;
        return false;
    }
    std::array<double, ACTIONS> project(const std::array<double, ACTIONS> &v) const {
        if (!nontrivial())
            return v;
        const auto orbit = action_orbits();
        std::array<double, ACTIONS> sums{}, out{};
        std::array<int, ACTIONS> n{};
        for (int a = 0; a < ACTIONS; a++) {
            sums[orbit[a]] += v[a];
            ++n[orbit[a]];
        }
        for (int a = 0; a < ACTIONS; a++)
            out[a] = sums[orbit[a]] / n[orbit[a]];
        return out;
    }
};
inline CanonicalHand canonicalise(const Hand &h) {
    validate_hand(h);
    CanonicalHand out{};
    SuitMasks masks{};
    std::array<int, 54> pos{};
    pos.fill(-1);
    for (int i = 0; i < 7; i++) {
        pos[h[i]] = i;
        if (h[i] >= 52)
            ++out.jokers;
        else
            masks[h[i] / 13] |= uint16_t(1 << (h[i] % 13));
    }
    std::array<int, 4> suits{0, 1, 2, 3};
    std::sort(suits.begin(), suits.end(),
              [&](int a, int b) { return masks[a] != masks[b] ? masks[a] < masks[b] : a < b; });
    int n = 0;
    for (int s = 0; s < 4; s++) {
        const int physical = suits[s];
        out.masks[s] = masks[physical];
        for (int r = 0; r < 13; r++)
            if (pos[physical * 13 + r] >= 0) {
                const int p = pos[physical * 13 + r];
                out.input_to_canonical[p] = uint8_t(n);
                out.canonical_to_input[n++] = uint8_t(p);
            }
    }
    for (int j = 52; j < 54; j++)
        if (pos[j] >= 0) {
            out.input_to_canonical[pos[j]] = uint8_t(n);
            out.canonical_to_input[n++] = uint8_t(pos[j]);
        }
    out.index = Indexer::instance().rank(out.masks, out.jokers);
    unsigned stabiliser = 1;
    for (int i = 0; i < 4;) {
        int j = i + 1;
        while (j < 4 && out.masks[j] == out.masks[i])
            ++j;
        for (int k = 2; k <= j - i; k++)
            stabiliser *= unsigned(k);
        i = j;
    }
    out.orbit = (24 / stabiliser) * (out.jokers == 1 ? 2 : 1);
    return out;
}
} // namespace TAIWANESE::joker
#endif
