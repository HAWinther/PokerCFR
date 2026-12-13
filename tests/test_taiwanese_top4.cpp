#include "TaiwaneseTop4.h"
#include <fstream>
#include <iostream>
namespace {
    void check(bool value, const char * message) {
        if (!value)
            throw std::runtime_error(message);
    }
    template <class Range>
    void array(std::ostream & out, const Range & range) {
        out << "[";
        bool comma = false;
        for (auto value : range) {
            if (comma)
                out << ",";
            comma = true;
            out << +value;
        }
        out << "]";
    }
    std::array<int, 7> ids(const TAIWANESE::Hand & hand) {
        std::array<int, 7> out{};
        for (int i = 0; i < 7; i++)
            out[i] = TAIWANESE::card_id(hand[i]);
        return out;
    }
} // namespace
int main(int argc, char ** argv) {
    try {
        using namespace TAIWANESE;
        if (argc == 3 && std::string(argv[1]) == "--export-fixture") {
            struct Synthetic {
                disk::State metadata;
                Synthetic() {
                    metadata.game = SharedCanonicalGame().name();
                    metadata.rows = HandIndexer::HANDS;
                    metadata.actions = ACTIONS;
                    metadata.digest = 17;
                }
                const disk::State & state() const { return metadata; }
                disk::Row raw_row(size_t) const {
                    disk::Row row;
                    row.updates = row.averaged = 1;
                    row.sum[0] = .7f;
                    row.sum[1] = .2f;
                    row.sum[2] = .08f;
                    row.sum[3] = .02f;
                    return row;
                }
            } source;
            top4::export_policy(source, argv[2]);
            top4::Policy compact(std::filesystem::path(argv[2]) / "strategy.bin");
            check(compact.iterations() == 0 && compact.digest() == 17, "Full export header round trip");
            std::cout << "Full synthetic export/read validation passed; not a trained strategy.\n";
            return 0;
        }

        const char * word = "123456789";
        check((top4::crc32(0xffffffffu, reinterpret_cast<const uint8_t *>(word), 9) ^ 0xffffffffu) == 0xcbf43926u,
              "CRC32 reference");
        auto header = top4::make_header(123, 1000000000, 9876543210123456ULL);
        top4::validate_header(header);
        check(top4::get(header, 32, 8) == 9876543210123456ULL, "Header little endian");
        header[52] = 3;
        bool rejected = false;
        try {
            top4::validate_header(header);
        } catch (const std::runtime_error &) {
            rejected = true;
        }
        check(rejected, "Unsupported version accepted");
        std::ofstream fixture;
        if (argc == 2) {
            fixture.open(argv[1]);
            fixture << std::setprecision(17) << "{\"fixtures\":[";
        }
        std::mt19937_64 rng(741);
        double checksum = 0;
        for (int n = 0; n < 128; n++) {
            auto deal = random_deal(rng);
            if (n == 0)
                deal.hands[0] = {Card("As"), Card("Ah"), Card("Ac"), Card("2s"), Card("2h"), Card("2c"), Card("Kd")};
            // Named symmetry case only participates in indexing/policy fixtures; preserve the valid
            // random deal for payoff oracles, avoiding collisions introduced by replacing hero cards.
            const auto original = random_deal(rng);
            const auto canonical = canonicalise(deal.hands[0]);
            std::array<double, ACTIONS> source{};
            for (auto & value : source)
                value = double(1 + rng() % 1000);
            const double total = std::accumulate(source.begin(), source.end(), 0.0);
            for (auto & value : source)
                value /= total;
            const auto packed = top4::encode(source, canonical);
            const auto decoded = top4::decode(packed.bytes, canonical);
            check(std::abs(std::accumulate(decoded.begin(), decoded.end(), 0.0) - 1) < 1e-12, "Top-four normalization");
            check(packed.retained > 0 && packed.retained <= 1 + 1e-12, "Retained mass range");
            const auto projection = canonical.project_suit_invariant(decoded);
            for (int a = 0; a < ACTIONS; a++)
                check(std::abs(projection[a] - decoded[a]) < 1e-12, "Suit invariant deployed policy");
            checksum += packed.l1;
            std::array<int, ACTIONS> input{};
            for (int a = 0; a < ACTIONS; a++)
                input[a] = canonical.input_action(a);
            const int a = int(rng() % ACTIONS), b = int(rng() % ACTIONS);
            const int payoff = reference_payoff(original, a, b);
            check(payoff == TAIWANESE::payoff(evaluate(original), a, b), "Oracle score mismatch");
            if (fixture) {
                if (n)
                    fixture << ",";
                fixture << "{\"hand\":";
                array(fixture, ids(deal.hands[0]));
                fixture << ",\"index\":" << canonical.index << ",\"masks\":";
                array(fixture, canonical.masks);
                fixture << ",\"toInput\":";
                array(fixture, canonical.canonical_to_input);
                fixture << ",\"inputActions\":";
                array(fixture, input);
                fixture << ",\"record\":";
                array(fixture, packed.bytes);
                fixture << ",\"decoded\":";
                array(fixture, decoded);
                fixture << ",\"world\":{\"hero\":";
                array(fixture, ids(original.hands[0]));
                fixture << ",\"opponent\":";
                array(fixture, ids(original.hands[1]));
                fixture << ",\"boards\":[";
                for (int board = 0; board < 2; board++) {
                    if (board)
                        fixture << ",";
                    std::array<int, 5> cards{};
                    for (int i = 0; i < 5; i++)
                        cards[i] = card_id(original.board[board][i]);
                    array(fixture, cards);
                }
                fixture << "]},\"heroAction\":" << a << ",\"opponentAction\":" << b << ",\"payoff\":" << payoff << "}";
            }
        }
        if (fixture) {
            fixture << "]}\n";
            fixture.close();
            check(bool(fixture), "Fixture write failed");
        }
        check(checksum > 0, "Compression test coverage");
        std::cout << "Top-four CRC, symmetry, normalization and payoff fixtures passed.\n";
        return 0;
    } catch (const std::exception & e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
