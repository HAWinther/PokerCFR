#ifndef POKERCFR_TAIWANESE_JOKER_TOP4_H
#define POKERCFR_TAIWANESE_JOKER_TOP4_H
#include "TaiwaneseCheckpoint.h"
#include "TaiwaneseJokerGame.h"
#include <fstream>
#include <iomanip>
namespace TAIWANESE::joker::top4 {
    constexpr size_t RECORD_BYTES = 8, HEADER_BYTES = 64;
    using Record = std::array<uint8_t, RECORD_BYTES>;
    inline uint32_t crc32(uint32_t crc, const uint8_t * data, size_t length) {
        static const auto table = [] {
            std::array<uint32_t, 256> t{};
            for (uint32_t i = 0; i < 256; i++) {
                uint32_t x = i;
                for (int k = 0; k < 8; k++)
                    x = (x >> 1) ^ (0xedb88320u & uint32_t(-int(x & 1)));
                t[i] = x;
            }
            return t;
        }();
        for (size_t i = 0; i < length; i++)
            crc = table[(crc ^ data[i]) & 255] ^ (crc >> 8);
        return crc;
    }
    using Header = std::array<uint8_t, HEADER_BYTES>;
    inline uint64_t get(const Header & h, size_t at, int bytes) {
        uint64_t n = 0;
        for (int k = 0; k < bytes; k++)
            n |= uint64_t(h[at + size_t(k)]) << (8 * k);
        return n;
    }
    inline void put(Header & h, size_t at, uint64_t value, int bytes) {
        for (int k = 0; k < bytes; k++)
            h[at + size_t(k)] = uint8_t(value >> (8 * k));
    }
    inline Header make_header(uint32_t crc, uint64_t iterations, uint64_t digest) {
        Header h{};
        std::memcpy(h.data(), "TWJTOPv1", 8);
        put(h, 8, Indexer::HANDS, 4);
        put(h, 12, ACTIONS, 4);
        put(h, 16, RECORD_BYTES, 4);
        put(h, 20, crc, 4);
        put(h, 24, iterations, 8);
        put(h, 32, digest, 8);
        put(h, 40, 2, 4);
        put(h, 44, 8, 4);
        h[48] = 1;
        h[49] = 2;
        h[50] = 3;
        h[51] = h[52] = h[53] = 1;
        h[54] = 2; // Two interchangeable private jokers.
        h[55] = 1; // Boards contain only natural cards.
        h[56] = 1; // Best legal final-five completion, no five of a kind.
        put(h, 60, crc32(0xffffffffu, h.data(), 60) ^ 0xffffffffu, 4);
        return h;
    }
    inline void validate_header(const Header & h) {
        if (std::memcmp(h.data(), "TWJTOPv1", 8) || get(h, 8, 4) != Indexer::HANDS || get(h, 12, 4) != ACTIONS ||
            get(h, 16, 4) != RECORD_BYTES || get(h, 40, 4) != 2 || get(h, 44, 4) != 8 || h[48] != 1 || h[49] != 2 ||
            h[50] != 3 || h[51] != 1 || h[52] != 1 || h[53] != 1 || h[54] != 2 || h[55] != 1 || h[56] != 1 ||
            get(h, 60, 4) != (crc32(0xffffffffu, h.data(), 60) ^ 0xffffffffu))
            throw std::runtime_error("Unsupported or corrupt top-four header");
        for (size_t i = 57; i < 60; i++)
            if (h[i])
                throw std::runtime_error("Unsupported top-four flags");
    }
    inline CanonicalHand canonical(uint32_t id) {
        const auto [masks, jokers] = Indexer::instance().unrank(id);
        return canonicalise(Indexer::hand(masks, jokers));
    }
    inline std::array<int, ACTIONS> orbits(const CanonicalHand & hand) {
        if (hand.nontrivial())
            return hand.action_orbits();
        std::array<int, ACTIONS> out{};
        std::iota(out.begin(), out.end(), 0);
        return out;
    }
    inline std::array<double, ACTIONS> decode(const Record & record, const CanonicalHand & hand) {
        const auto group = orbits(hand);
        std::array<int, ACTIONS> count{};
        for (int a : group)
            ++count[a];
        std::array<double, ACTIONS> mass{}, out{};
        unsigned total = 0;
        for (int i = 0; i < 4; i++) {
            const int a = record[2 * i], w = record[2 * i + 1];
            if (!w) {
                if (a != 255)
                    throw std::runtime_error("Invalid unused top-four entry");
                continue;
            }
            if (a >= ACTIONS || group[a] != a || mass[a])
                throw std::runtime_error("Invalid top-four arrangement group");
            mass[a] = w;
            total += unsigned(w);
        }
        if (!total || total > 255)
            throw std::runtime_error("Invalid top-four probability mass");
        for (int a = 0; a < ACTIONS; a++)
            out[a] = mass[group[a]] / double(total * count[group[a]]);
        return out;
    }
    struct Packed {
        Record bytes{};
        double retained = 0, l1 = 0;
    };
    inline Packed encode(const std::array<double, ACTIONS> & input, const CanonicalHand & hand) {
        std::array<double, ACTIONS> mass{};
        double total = 0;
        const auto group = orbits(hand);
        for (int a = 0; a < ACTIONS; a++) {
            if (!std::isfinite(input[a]) || input[a] < 0)
                throw std::runtime_error("Invalid source policy");
            total += input[a];
            mass[group[a]] += input[a];
        }
        if (!(total > 0))
            throw std::runtime_error("Empty source policy");
        for (auto & x : mass)
            x /= total;
        std::array<int, ACTIONS> order{};
        std::iota(order.begin(), order.end(), 0);
        std::partial_sort(order.begin(), order.begin() + 4, order.end(), [&](int a, int b) {
            return mass[a] != mass[b] ? mass[a] > mass[b] : a < b;
        });
        Packed result;
        std::array<int, 4> weight{};
        std::array<double, 4> fraction{};
        int allocated = 0;
        for (int i = 0; i < 4; i++) {
            const double exact = 255 * mass[order[i]];
            weight[i] = int(std::floor(exact));
            fraction[i] = exact - weight[i];
            allocated += weight[i];
            result.retained += mass[order[i]];
        }
        const int target = std::clamp(int(std::lround(255 * result.retained)), 1, 255);
        std::array<int, 4> remainder{0, 1, 2, 3};
        std::stable_sort(remainder.begin(), remainder.end(), [&](int a, int b) { return fraction[a] > fraction[b]; });
        for (int i = 0; i < target - allocated; i++)
            ++weight[remainder[size_t(i)]];
        for (int i = 0; i < 4; i++) {
            result.bytes[2 * i] = weight[i] ? uint8_t(order[i]) : 255;
            result.bytes[2 * i + 1] = uint8_t(weight[i]);
        }
        const auto deployed = decode(result.bytes, hand);
        std::array<int, ACTIONS> count{};
        for (int a : group)
            ++count[a];
        for (int a = 0; a < ACTIONS; a++)
            result.l1 += std::abs(deployed[a] - mass[group[a]] / count[group[a]]);
        return result;
    }
    // Distinct joker format: interchangeable joker labels and suit-stabiliser orbits.
    // The disk/native arrays are indexed by canonical private hands. No boards or opponent
    // cards enter policy lookup. Four entries store suit-stabiliser ORBITS, with total mass;
    // expansion treats equivalent arrangements equally and never selects a suit labelling.
    template <class Backend>
    void export_policy(const Backend & backend,
                       const std::filesystem::path & directory,
                       const std::function<void(uint32_t, uint32_t)> & progress = {}) {
        const auto & state = backend.state();
        if (state.rows != Indexer::HANDS || state.actions != ACTIONS || state.game != Game().name())
            throw std::runtime_error("Top-four export requires the complete two-joker private-card, natural-board model");
        if (!std::filesystem::create_directory(directory))
            throw std::runtime_error("Export directory already exists; choose a new version directory");
        try {
            std::ofstream binary(directory / "strategy.bin", std::ios::binary);
            if (!binary)
                throw std::runtime_error("Cannot create top-four strategy");
            const auto placeholder = make_header(0, uint64_t(state.iterations), state.digest);
            binary.write(reinterpret_cast<const char *>(placeholder.data()), HEADER_BYTES);
            std::vector<char> buffer;
            buffer.reserve(1024 * 1024);
            uint32_t crc = 0xffffffffu;
            double retained = 0, l1 = 0, minimum = 1;
            uint64_t physical = 0, unvisited = 0;
            std::array<uint64_t, 5> tail_bins{};
            for (uint32_t id = 0; id < Indexer::HANDS; id++) {
                const auto h = canonical(id);
                const auto row = backend.raw_row(id);
                std::array<double, ACTIONS> policy{};
                disk::policy_strategy(row, ACTIONS, disk::PolicyKind::Average, policy.data());
                const auto packed = encode(policy, h);
                buffer.insert(buffer.end(), packed.bytes.begin(), packed.bytes.end());
                crc = crc32(crc, packed.bytes.data(), packed.bytes.size());
                if (buffer.size() >= 1024 * 1024) {
                    binary.write(buffer.data(), std::streamsize(buffer.size()));
                    buffer.clear();
                    if (!binary)
                        throw std::runtime_error("Top-four payload write failed");
                }
                physical += h.orbit;
                retained += h.orbit * packed.retained;
                l1 += h.orbit * packed.l1;
                minimum = std::min(minimum, packed.retained);
                unvisited += !row.averaged;
                const double tail = 1 - packed.retained;
                ++tail_bins[tail <= .01 ? 0 : tail <= .05 ? 1 : tail <= .1 ? 2 : tail <= .25 ? 3 : 4];
                if (progress && ((id + 1) % 250000 == 0 || id + 1 == Indexer::HANDS))
                    progress(id + 1, Indexer::HANDS);
            }
            binary.write(buffer.data(), std::streamsize(buffer.size()));
            const auto header = make_header(crc ^ 0xffffffffu, uint64_t(state.iterations), state.digest);
            binary.seekp(0);
            binary.write(reinterpret_cast<const char *>(header.data()), HEADER_BYTES);
            binary.close();
            if (!binary)
                throw std::runtime_error("Cannot finish top-four payload");
            if (physical != 177100560ULL)
                throw std::runtime_error("Export orbit weighting mismatch");
            std::ofstream manifest(directory / "manifest.json");
            manifest << std::setprecision(17)
                     << "{\n  \"format\": \"taiwanese-joker-top4-v1\",\n  \"status\": \"experimental-trained-average\",\n"
                     << "  \"rowCount\": " << Indexer::HANDS << ",\n  \"recordBytes\": 8,\n  \"actions\": 105,\n"
                     << "  \"indexVersion\": \"joker-suit-multiset-dp-v1\",\n  \"actionVersion\": \"top-middle-lex-v1\",\n"
                     << "  \"cardEncoding\": \"suit*13+rank;shcd;A23456789TJQK;52,53=jokers\",\n"
                     << "  \"encoding\": \"four-suit-orbits-original-mass-u8\",\n  \"rules\": {\"boards\": 2, "
                        "\"weights\": [1,2,3], \"scoop\": 8, \"jokers\": true, \"privateDeck\": 54, \"boardsNaturalOnly\": true, \"wildRule\": \"legal-final-five-v1\"},\n"
                     << "  \"source\": {\"iterations\": " << state.iterations << ", \"tableDigest\": \"" << state.digest
                     << "\", \"policy\": \"average\"},\n"
                     << "  \"payload\": {\"url\": \"strategy.bin\", \"bytes\": "
                     << (HEADER_BYTES + uint64_t(Indexer::HANDS) * 8) << ", \"crc32\": \"" << std::hex
                     << std::setw(8) << std::setfill('0') << (crc ^ 0xffffffffu) << std::dec << "\"},\n"
                     << "  \"diagnostics\": {\"physicalWeightedRetainedMass\": " << retained / physical
                     << ", \"minimumRetainedMass\": " << minimum << ", \"physicalWeightedL1\": " << l1 / physical
                     << ", \"unvisitedRows\": " << unvisited << ", \"tailMassBins\": [";
            for (size_t i = 0; i < tail_bins.size(); i++)
                manifest << (i ? "," : "") << tail_bins[i];
            manifest << "]}\n}\n";
            manifest.close();
            if (!manifest)
                throw std::runtime_error("Cannot finish top-four manifest");
        } catch (...) {
            std::error_code error;
            std::filesystem::remove_all(directory, error);
            throw;
        }
    }
    class Policy {
        std::vector<Record> rows_;
        Header header_{};

      public:
        explicit Policy(const std::filesystem::path & path) {
            std::ifstream in(path, std::ios::binary);
            if (!in)
                throw std::runtime_error("Cannot open top-four policy");
            in.read(reinterpret_cast<char *>(header_.data()), HEADER_BYTES);
            if (!in)
                throw std::runtime_error("Truncated top-four header");
            validate_header(header_);
            in.seekg(0, std::ios::end);
            if (in.tellg() != std::streamoff(HEADER_BYTES + uint64_t(Indexer::HANDS) * 8))
                throw std::runtime_error("Top-four file size mismatch");
            in.seekg(HEADER_BYTES);
            rows_.resize(Indexer::HANDS);
            in.read(reinterpret_cast<char *>(rows_.data()), std::streamsize(rows_.size() * 8));
            if (!in)
                throw std::runtime_error("Truncated top-four payload");
            if ((crc32(0xffffffffu, reinterpret_cast<const uint8_t *>(rows_.data()), rows_.size() * 8) ^ 0xffffffffu) !=
                get(header_, 20, 4))
                throw std::runtime_error("Top-four payload checksum mismatch");
            for (const auto & r : rows_) {
                unsigned total = 0;
                std::array<bool, ACTIONS> seen{};
                for (int i = 0; i < 4; i++) {
                    const auto a = r[2 * i], w = r[2 * i + 1];
                    if (!w) {
                        if (a != 255)
                            throw std::runtime_error("Invalid unused top-four entry");
                    } else {
                        if (a >= ACTIONS || seen[a])
                            throw std::runtime_error("Invalid top-four action");
                        seen[a] = true;
                        total += w;
                    }
                }
                if (!total || total > 255)
                    throw std::runtime_error("Invalid top-four mass");
            }
        }
        uint64_t iterations() const { return get(header_, 24, 8); }
        uint64_t digest() const { return get(header_, 32, 8); }
        void average_strategy(size_t id, int actions, double * out) const {
            if (id >= rows_.size() || actions != ACTIONS)
                throw std::invalid_argument("Top-four lookup dimensions");
            const auto p = decode(rows_[id], canonical(uint32_t(id)));
            std::copy(p.begin(), p.end(), out);
        }
    };

} // namespace TAIWANESE::joker::top4
#endif
