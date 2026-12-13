#include "TaiwaneseJokerTop4.h"
#include <fstream>
#include <iostream>
namespace J = TAIWANESE::joker;
using namespace TAIWANESE;
template <class R> static void array(std::ostream &out, const R &v) {
    out << '['; bool comma = false;
    for (const auto &x : v) { if (comma) out << ','; comma = true; out << +x; }
    out << ']';
}
int main(int argc, char **argv) {
    try {
        if (argc != 2) throw std::invalid_argument("Expected fixture output filename");
        std::ofstream out(argv[1]);
        out << std::setprecision(17) << "{\"fixtures\":[";
        std::mt19937_64 rng(751);
        for (int i = 0; i < 48; i++) {
            auto d = J::random_deal(rng);
            if (i % 4 < 3) {
                const auto native = random_deal(rng);
                for (int p = 0; p < 2; p++) for (int c = 0; c < 7; c++) d.hands[p][c] = uint8_t(card_id(native.hands[p][c]));
                for (int b = 0; b < 2; b++) for (int c = 0; c < 5; c++) d.board[b][c] = uint8_t(card_id(native.board[b][c]));
                if (i % 4 > 0) d.hands[0][0] = 53;
                if (i % 4 > 1) d.hands[0][1] = 52;
            }
            J::validate(d);
            const auto canonical = J::canonicalise(d.hands[0]);
            std::array<double, ACTIONS> raw{};
            for (auto &v : raw) v = double(1 + rng() % 1000);
            const auto packed = J::top4::encode(raw, canonical);
            const auto decoded = J::top4::decode(packed.bytes, canonical);
            const auto matrix = payoff_matrix(J::evaluate(d));
            if (i) out << ',';
            out << "{\"hand\":"; array(out, d.hands[0]);
            out << ",\"index\":" << canonical.index << ",\"jokers\":" << canonical.jokers << ",\"masks\":"; array(out, canonical.masks);
            out << ",\"toInput\":"; array(out, canonical.canonical_to_input);
            out << ",\"record\":"; array(out, packed.bytes);
            out << ",\"decoded\":"; array(out, decoded);
            out << ",\"world\":{\"hero\":"; array(out, d.hands[0]);
            out << ",\"opponent\":"; array(out, d.hands[1]);
            out << ",\"boards\":["; array(out, d.board[0]); out << ','; array(out, d.board[1]);
            out << "]},\"matrix\":"; array(out, matrix); out << '}';
        }
        out << "],\"fives\":[";
        for (int i = 0; i < 900; i++) {
            const auto d = J::random_deal(rng);
            auto f = d.board[0];
            if (i % 3 > 0) f[0] = 52;
            if (i % 3 > 1) f[1] = 53;
            if (i) out << ',';
            out << "{\"cards\":"; array(out, f);
            out << ",\"rank\":\"" << J::five(f) << "\"}";
        }
        out << "]}\n";
        out.close(); if (!out) throw std::runtime_error("Fixture write failed");
        std::cout << "Native joker browser fixtures written; no training performed.\n";
        return 0;
    } catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
}
