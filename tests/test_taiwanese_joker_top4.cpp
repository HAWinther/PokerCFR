#include "TaiwaneseJokerTop4.h"
#include "TaiwaneseTop4.h"
#include <iostream>
namespace J = TAIWANESE::joker;
using namespace TAIWANESE;
static void check(bool b, const char *message) {
    if (!b) throw std::runtime_error(message);
}
template <class F> static void rejects(F f) {
    bool failed = false;
    try { f(); } catch (const std::exception &) { failed = true; }
    check(failed, "Invalid input accepted");
}
struct Synthetic {
    disk::State metadata;
    Synthetic() {
        metadata.game = J::Game().name();
        metadata.rows = J::Indexer::HANDS;
        metadata.actions = ACTIONS;
        metadata.iterations = 16000000000LL;
        metadata.digest = 9876543210123456ULL;
    }
    const disk::State &state() const { return metadata; }
    disk::Row raw_row(size_t) const {
        disk::Row row{};
        row.updates = row.averaged = 1;
        row.sum[0] = .7f; row.sum[1] = .2f; row.sum[2] = .08f; row.sum[3] = .02f;
        return row;
    }
};
int main(int argc, char **argv) {
    try {
        auto header = J::top4::make_header(123, 16000000000ULL, 9876543210123456ULL);
        J::top4::validate_header(header);
        check(J::top4::get(header, 24, 8) == 16000000000ULL, "64-bit iteration round trip");
        rejects([&] { top4::validate_header(header); });
        const auto natural = top4::make_header(0, 0, 0);
        rejects([&] { J::top4::validate_header(natural); });
        for (size_t i : {size_t(54), size_t(55), size_t(56), size_t(57)}) {
            auto wrong = header; wrong[i] ^= 1;
            J::top4::put(wrong, 60, J::top4::crc32(0xffffffffu, wrong.data(), 60) ^ 0xffffffffu, 4);
            rejects([&] { J::top4::validate_header(wrong); });
        }
        std::mt19937_64 rng(741);
        for (int jokers = 0; jokers < 3; jokers++) {
            const uint32_t start = J::Indexer::offsets[jokers];
            const uint32_t end = jokers == 2 ? J::Indexer::HANDS : J::Indexer::offsets[jokers + 1];
            for (int n = 0; n < 128; n++) {
                const auto c = J::top4::canonical(start + uint32_t(rng() % (end - start)));
                std::array<double, ACTIONS> source{};
                for (auto &v : source) v = 1 + double(rng() % 1000);
                const auto packed = J::top4::encode(source, c);
                const auto decoded = J::top4::decode(packed.bytes, c);
                check(std::abs(std::accumulate(decoded.begin(), decoded.end(), 0.0) - 1) < 1e-12, "Normalization");
                const auto projected = c.project(decoded);
                for (int a = 0; a < ACTIONS; a++)
                    check(std::abs(projected[a] - decoded[a]) < 1e-12, "Suit/joker invariance");
                if (jokers == 2) {
                    const std::array<uint8_t, 7> swap{0, 1, 2, 3, 4, 6, 5};
                    for (int a = 0; a < ACTIONS; a++)
                        check(decoded[a] == decoded[mapped_action(a, swap)], "Joker swap invariance");
                }
                auto bad = packed.bytes;
                bad.fill(0);
                rejects([&] { J::top4::decode(bad, c); });
            }
        }
        // Explicit nonzero repeated suits plus interchangeable jokers.
        const auto symmetric = J::canonicalise(J::Hand{0, 1, 13, 14, 26, 52, 53});
        std::array<double, ACTIONS> asymmetric{};
        asymmetric[104] = 1;
        const auto record = J::top4::encode(asymmetric, symmetric);
        const auto decoded = J::top4::decode(record.bytes, symmetric);
        const auto projected = symmetric.project(decoded);
        for (int a = 0; a < ACTIONS; a++) check(decoded[a] == projected[a], "Combined stabiliser symmetry");
        if (argc == 3 && std::string(argv[1]) == "--export-fixture") {
            Synthetic source;
            J::top4::export_policy(source, argv[2]);
            J::top4::Policy policy(std::filesystem::path(argv[2]) / "strategy.bin");
            check(policy.iterations() == 16000000000ULL && policy.digest() == source.metadata.digest, "Full export identity");
            for (auto id : {0u, 6009158u, 6009159u, 6972146u, 6972147u, J::Indexer::HANDS - 1}) {
                std::array<double, ACTIONS> raw{}, actual{};
                disk::policy_strategy(source.raw_row(id), ACTIONS, disk::PolicyKind::Average, raw.data());
                const auto c = J::top4::canonical(id);
                const auto expected = J::top4::decode(J::top4::encode(raw, c).bytes, c);
                policy.average_strategy(id, ACTIONS, actual.data());
                check(actual == expected, "Full export boundary row round trip");
            }
            rejects([&] { top4::Policy wrong(std::filesystem::path(argv[2]) / "strategy.bin"); });
            rejects([&] { J::top4::export_policy(source, argv[2]); });
            source.metadata.rows--;
            rejects([&] { J::top4::export_policy(source, std::string(argv[2]) + "-invalid"); });
            std::cout << "Full synthetic export validated; not a trained strategy.\n";
        }
        std::cout << "Joker top-four format, probability and symmetry tests passed.\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n'; return 1;
    }
}
