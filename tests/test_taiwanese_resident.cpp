#include "TaiwaneseResidentSolver.h"
#include <chrono>
#include <iostream>
namespace {
    void check(bool value, const char * message) {
        if (!value)
            throw std::runtime_error(message);
    }
    struct Game {
        static constexpr bool shared_simultaneous_policy = true;
        struct State {
            std::array<size_t, 2> type;
        };
        size_t rows = 7;
        int actions = 3;
        std::string name() const {
            return "resident-reference " + std::to_string(rows) + " " + std::to_string(actions);
        }
        size_t num_infosets() const { return rows; }
        int max_actions() const { return actions; }
        State deal(std::mt19937_64 & rng) const { return {{rng() % rows, rng() % rows}}; }
        size_t simultaneous_infoset(const State & s, int p) const { return s.type[p]; }
        void simultaneous_project(const State &, int, double *) const {}
        void simultaneous_values(const State & s, int p, const double * q, double * out) const {
            double total = 0;
            for (int a = 0; a < actions; a++)
                total += q[a];
            check(std::abs(total - 1) < 1e-12, "Torn/non-normalised concurrent policy snapshot");
            constexpr double matrix[3][3] = {{0, 2, -1}, {-2, 0, 3}, {1, -3, 0}};
            for (int a = 0; a < actions; a++) {
                out[a] = 0;
                for (int b = 0; b < actions; b++)
                    out[a] += q[b] * (matrix[a % 3][b % 3] + .1 * (int(s.type[p]) - int(s.type[1 - p])));
            }
        }
    };
    template <class G>
    void
    equal(const G & game, const TAIWANESE::resident::Solver<G> & resident, const TAIWANESE::disk::Solver<G> & disk) {
        check(TAIWANESE::disk::encode(resident.state()) == TAIWANESE::disk::encode(disk.state()),
              "Resident/disk metadata or RNG differs");
        for (size_t id = 0; id < game.num_infosets(); id++) {
            const auto a = resident.raw_row(id), b = disk.raw_row(id);
            check(!std::memcmp(&a, &b, sizeof a), "Resident/disk row bytes differ");
        }
    }
    template <class G>
    void reference(const G & game, const std::filesystem::path & root, const std::string & suffix) {
        const auto source = root / (suffix + ".sqlite3"), native = root / (suffix + ".twres");
        {
            TAIWANESE::disk::Solver<G> disk(game, source, TAIWANESE::disk::Mode::Create, 8 * 1024 * 1024, 77, 5);
            disk.iterate(120);
            disk.checkpoint();
        }
        TAIWANESE::resident::Solver<G> resident(game, source, 64 * 1024 * 1024, true);
        {
            TAIWANESE::resident::LoadOptions options;
            options.sqlite_snapshot = false;
            TAIWANESE::resident::Solver<G> streamed(game, source, 64 * 1024 * 1024, true, options);
            check(TAIWANESE::disk::encode(streamed.state()) == TAIWANESE::disk::encode(resident.state()),
                  "RAM/stream import metadata");
            for (size_t id = 0; id < game.num_infosets(); id++) {
                const auto a = streamed.raw_row(id), b = resident.raw_row(id);
                check(!std::memcmp(&a, &b, sizeof a), "RAM/stream import row bytes");
            }
        }
        {
            sqlite3 * writer = nullptr;
            check(sqlite3_open(source.c_str(), &writer) == SQLITE_OK, "WAL source open");
            check(sqlite3_exec(writer,
                               "PRAGMA journal_mode=WAL; CREATE TABLE load_wal_fixture(value INTEGER); INSERT INTO "
                               "load_wal_fixture VALUES(17);",
                               nullptr,
                               nullptr,
                               nullptr) == SQLITE_OK,
                  "WAL source commit");
            check(std::filesystem::file_size(source.string() + "-wal") > 32, "WAL source fixture did not retain pages");
            try {
                TAIWANESE::resident::Solver<G> wal(game, source, 64 * 1024 * 1024, true);
                check(TAIWANESE::disk::encode(wal.state()) == TAIWANESE::disk::encode(resident.state()),
                      "Memory snapshot lost WAL metadata");
            } catch (...) {
                sqlite3_close(writer);
                throw;
            }
            sqlite3_close(writer);
        }

        {
            TAIWANESE::disk::Solver<G> disk(game, source, TAIWANESE::disk::Mode::Resume, 8 * 1024 * 1024);
            equal(game, resident, disk);
            resident.iterate(73, 1, false);
            resident.save(native);
            disk.iterate(73);
            disk.checkpoint();
            equal(game, resident, disk);
        }
        TAIWANESE::resident::Solver<G> resumed(game, native, 64 * 1024 * 1024, false);
        resumed.iterate(59, 1, false);
        resumed.verify();
        {
            TAIWANESE::disk::Solver<G> disk(game, source, TAIWANESE::disk::Mode::Resume, 8 * 1024 * 1024);
            disk.iterate(59);
            disk.checkpoint();
            equal(game, resumed, disk);
        }
        // A one-worker parallel run is repeatable across checkpoint boundaries; the native
        // parallel sampler is deliberately different from serial MT continuation.
        TAIWANESE::resident::Solver<G> a(game, native, 64 * 1024 * 1024, false),
            b(game, native, 64 * 1024 * 1024, false);
        a.iterate(150, 1, true);
        b.iterate(70, 1, true);
        b.save(root / (suffix + "-parallel.twres"));
        TAIWANESE::resident::Solver<G> c(game, root / (suffix + "-parallel.twres"), 64 * 1024 * 1024, false);
        c.iterate(80, 1, true);
        check(TAIWANESE::disk::encode(a.state()) == TAIWANESE::disk::encode(c.state()),
              "Parallel single-worker restart metadata");
        for (size_t id = 0; id < game.num_infosets(); id++) {
            const auto x = a.raw_row(id), y = c.raw_row(id);
            check(!std::memcmp(&x, &y, sizeof x), "Parallel single-worker restart row");
        }
    }
} // namespace
int main() {
    const auto root =
        std::filesystem::temp_directory_path() /
        ("taiwanese-resident-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(root);
    try {
        {
            Game game{};
            TAIWANESE::resident::Solver<Game> fresh(game, 8 * 1024 * 1024, 77);
            check(fresh.iterations() == 0 && fresh.state().stored == 0, "Fresh resident state");
            TAIWANESE::disk::Solver<Game> disk(
                game, root / "fresh.sqlite3", TAIWANESE::disk::Mode::Create, 8 * 1024 * 1024, 77);
            fresh.iterate(250, 1, false);
            disk.iterate(250);
            disk.checkpoint();
            equal(game, fresh, disk);
        }
        {
            Game large{20000, 3};
            TAIWANESE::resident::Solver<Game> original(large, 32 * 1024 * 1024, 77);
            original.iterate(60000, 1, false);
            const auto file = root / "multi-block.twres";
            original.save(file);
            check(original.state().stored > 16384, "Multi-block fixture coverage");
            for (unsigned threads : {1u, 8u}) {
                TAIWANESE::resident::LoadOptions options;
                options.threads = threads;
                TAIWANESE::resident::Solver<Game> loaded(large, file, 32 * 1024 * 1024, false, options);
                check(TAIWANESE::disk::encode(loaded.state()) == TAIWANESE::disk::encode(original.state()),
                      "Parallel loader metadata/RNG mismatch");
                for (size_t id = 0; id < large.rows; id++) {
                    const auto a = loaded.raw_row(id), b = original.raw_row(id);
                    check(!std::memcmp(&a, &b, sizeof a), "Parallel block loader row mismatch");
                }
            }
            auto must_reject = [&](const char * message) {
                bool rejected = false;
                try {
                    TAIWANESE::resident::Solver<Game> bad(large, file, 32 * 1024 * 1024, false);
                } catch (const std::runtime_error &) {
                    rejected = true;
                }
                check(rejected, message);
            };
            {
                std::ifstream in(file, std::ios::binary);
                in.seekg(8);
                uint32_t length = 0;
                in.read(reinterpret_cast<char *>(&length), 4);
                const auto payload = 21 + uint64_t(length);
                in.seekg(std::streamoff(payload + 16383 * 872));
                uint64_t id = 0;
                in.read(reinterpret_cast<char *>(&id), 8);
                in.close();
                std::fstream out(file, std::ios::binary | std::ios::in | std::ios::out);
                out.seekp(std::streamoff(payload + 16384 * 872));
                out.write(reinterpret_cast<const char *>(&id), 8);
            }
            must_reject("Duplicate ID across native block boundary accepted");
            original.save(file);
            std::filesystem::resize_file(file, std::filesystem::file_size(file) - 1);
            must_reject("Truncated native block accepted");
            original.save(file);
            {
                std::ofstream out(file, std::ios::binary | std::ios::app);
                out.put(0);
            }
            must_reject("Native trailing data accepted");
        }
        reference(Game{}, root, "small");
        reference(Game{1, 105}, root, "collision105");
        // Real cards, all 105 actions and suit stabilisers; restricted allocation keeps
        // this a local correctness fixture, never a throughput/convergence claim.
        reference(TAIWANESE::SharedCanonicalGame(4096, 2000000), root, "cards");
        Game game{1, 3};
        const auto source = root / "concurrent.sqlite3";
        {
            TAIWANESE::disk::Solver<Game> disk(game, source, TAIWANESE::disk::Mode::Create, 8 * 1024 * 1024);
            disk.iterate(10);
            disk.checkpoint();
        }
        TAIWANESE::resident::Solver<Game> solver(game, source, 8 * 1024 * 1024, true);
        solver.iterate(20000, 8, true);
        solver.verify();
        check(solver.state().updates == 40020 && solver.state().sampled_deals == 40020 && solver.iterations() == 20010,
              "Concurrent lost updates/counters");
        const auto row = solver.raw_row(0);
        check(row.updates == 40020 && row.averaged == 40020, "Same-row update loss");
        std::array<double, 3> policy{};
        solver.average_strategy(0, 3, policy.data());
        check(std::abs(policy[0] + policy[1] + policy[2] - 1) < 1e-12, "Normalised concurrent policy");
        constexpr double payoff[3][3] = {{0, 2, -1}, {-2, 0, 3}, {1, -3, 0}};
        double gain = 0;
        for (int a = 0; a < 3; a++) {
            double value = 0;
            for (int b = 0; b < 3; b++)
                value += payoff[a][b] * policy[b];
            gain = std::max(gain, value);
        }
        check(gain < .1, "Concurrent asymmetric RPS exact response gap");
        std::cout << "Concurrent exact response gain " << gain << "\n";
        bool rejected = false;
        try {
            solver.iterate(1, 1, false);
        } catch (const std::invalid_argument &) {
            rejected = true;
        }
        check(rejected, "Parallel to serial silent sampler switch");
        const auto native = root / "concurrent.twres";
        solver.save(native);
        TAIWANESE::resident::Solver<Game> loaded(game, native, 8 * 1024 * 1024, false);
        loaded.verify();
        check(loaded.parallel_mode(), "Parallel provenance lost");
        {
            std::fstream out(native, std::ios::in | std::ios::out | std::ios::binary);
            out.seekp(-1, std::ios::end);
            char byte = 7;
            out.write(&byte, 1);
        }
        rejected = false;
        try {
            TAIWANESE::resident::Solver<Game> bad(game, native, 8 * 1024 * 1024, false);
        } catch (const std::runtime_error &) {
            rejected = true;
        }
        check(rejected, "Resident corruption accepted");
        rejected = false;
        try {
            TAIWANESE::resident::Solver<Game> bad(Game{20000, 3}, root / "small.sqlite3", 1, true);
        } catch (const std::exception &) {
            rejected = true;
        }
        check(rejected, "Memory/identity guard");
        if (std::getenv("POKERCFR_KEEP_TEST_FIXTURES"))
            std::cout << "fixture_directory " << root.string() << "\n";
        else
            std::filesystem::remove_all(root);
        std::cout
            << "Resident import, exact continuation, restart, concurrent collisions and corruption tests passed.\n";
        return 0;
    } catch (const std::exception & e) {
        std::cerr << e.what() << " fixtures: " << root << "\n";
        return 1;
    }
}
