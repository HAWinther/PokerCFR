#include "TaiwaneseResidentSolver.h"
#include <chrono>
#include <iostream>
namespace {
    void check(bool condition, const char * message) {
        if (!condition)
            throw std::runtime_error(message);
    }
    struct Game {
        static constexpr bool shared_simultaneous_policy = true;
        struct State {
            std::array<size_t, 2> type;
        };
        std::string name() const { return "native-no-sqlite-reference"; }
        size_t num_infosets() const { return 20000; }
        int max_actions() const { return 3; }
        State deal(std::mt19937_64 & rng) const { return {{rng() % num_infosets(), rng() % num_infosets()}}; }
        size_t simultaneous_infoset(const State & s, int p) const { return s.type[p]; }
        void simultaneous_project(const State &, int, double *) const {}
        void simultaneous_values(const State &, int, const double * q, double * v) const {
            constexpr double matrix[3][3] = {{0, 2, -1}, {-2, 0, 3}, {1, -3, 0}};
            for (int a = 0; a < 3; a++) {
                v[a] = 0;
                for (int b = 0; b < 3; b++)
                    v[a] += matrix[a][b] * q[b];
            }
        }
    };
} // namespace
int main() {
    const auto root =
        std::filesystem::temp_directory_path() /
        ("pokercfr-native-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(root);
    try {
        Game game;
        TAIWANESE::resident::Solver<Game> original(game, 32 * 1024 * 1024, 77);
        original.iterate(60000, 1, false);
        const auto file = root / "native.twres";
        original.save(file);
        check(original.state().stored > 16384, "Native multi-block coverage");
        for (unsigned n : {1u, 8u}) {
            TAIWANESE::resident::LoadOptions options;
            options.threads = n;
            TAIWANESE::resident::Solver<Game> loaded(game, file, 32 * 1024 * 1024, false, options);
            check(TAIWANESE::disk::encode(loaded.state()) == TAIWANESE::disk::encode(original.state()),
                  "Native metadata/RNG changed");
            for (size_t id = 0; id < game.num_infosets(); id++) {
                const auto a = loaded.raw_row(id), b = original.raw_row(id);
                check(!std::memcmp(&a, &b, sizeof a), "Native row changed");
            }
            loaded.iterate(17, 1, false);
            TAIWANESE::resident::Solver<Game> reference(game, file, 32 * 1024 * 1024, false);
            reference.iterate(17, 1, false);
            check(TAIWANESE::disk::encode(loaded.state()) == TAIWANESE::disk::encode(reference.state()),
                  "Native restart counters/RNG");
            for (size_t id = 0; id < game.num_infosets(); id++) {
                const auto a = loaded.raw_row(id), b = reference.raw_row(id);
                check(!std::memcmp(&a, &b, sizeof a), "Native restart bytes");
            }
        }
        bool rejected = false;
        try {
            TAIWANESE::resident::Solver<Game> source(game, file, 32 * 1024 * 1024, true);
        } catch (const std::runtime_error & e) {
            rejected = std::string(e.what()).find("disabled") != std::string::npos;
        }
        check(rejected, "SQLite-free import gate");
        std::filesystem::resize_file(file, std::filesystem::file_size(file) - 1);
        rejected = false;
        try {
            TAIWANESE::resident::Solver<Game> bad(game, file, 32 * 1024 * 1024, false);
        } catch (const std::runtime_error &) {
            rejected = true;
        }
        check(rejected, "Native truncated block accepted");
        std::filesystem::remove_all(root);
        std::cout << "SQLite-free native multi-block load, exact restart and truncation tests passed.\n";
        return 0;
    } catch (const std::exception & e) {
        std::cerr << e.what() << " fixture " << root << "\n";
        return 1;
    }
}
