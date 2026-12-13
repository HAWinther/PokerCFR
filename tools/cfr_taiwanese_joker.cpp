#include "TaiwaneseJokerResponse.h"
#include "TaiwaneseJokerTop4.h"
#include "TaiwaneseResidentSolver.h"
#include <csignal>
#include <iomanip>
#include <iostream>
using namespace TAIWANESE;
namespace J = TAIWANESE::joker;
using Clock = std::chrono::steady_clock;
static volatile std::sig_atomic_t interrupted = 0;
static double seconds(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }
static uint64_t number(const char *text) {
    std::string s(text);
    size_t n = 0;
    if (s.empty() || s[0] == '-')
        throw std::invalid_argument("Expected unsigned integer");
    const auto v = std::stoull(s, &n);
    if (n != s.size())
        throw std::invalid_argument("Invalid number");
    return v;
}
static uint64_t digest(const Parts &p) {
    uint64_t h = 0;
    for (auto x : p.top)
        h = h * 33 + x;
    for (auto x : p.middle)
        h = h * 33 + x;
    for (auto x : p.bottom)
        h = h * 33 + x;
    return h;
}
template <class F> static double median_time(F work, uint64_t &checksum, unsigned threads) {
    std::array<double, 3> times{};
    for (auto &t : times) {
        const auto start = Clock::now();
        std::vector<uint64_t> sums(threads);
        resident::parallel_workers(threads, [&](unsigned p) { sums[p] = work(p); });
        t = seconds(start);
        for (auto s : sums)
            checksum += s;
    }
    std::sort(times.begin(), times.end());
    return times[1];
}
static void benchmark(size_t samples, unsigned threads, uint64_t seed) {
    if (samples < 10 || samples > 1000000 || threads < 1 || threads > 128)
        throw std::invalid_argument("Use 10..1000000 samples and 1..128 threads");
    const auto init = Clock::now();
    const auto &tables = J::wild_tables();
    const double init_seconds = seconds(init);
    std::mt19937_64 rng(seed);
    std::vector<Deal> natural(samples);
    std::array<std::vector<J::Deal>, 4> deals;
    for (auto &v : deals)
        v.resize(samples);
    for (size_t i = 0; i < samples; i++) {
        natural[i] = TAIWANESE::random_deal(rng);
        auto &d = deals[0][i];
        for (int p = 0; p < 2; p++)
            for (int c = 0; c < 7; c++)
                d.hands[p][c] = uint8_t(card_id(natural[i].hands[p][c]));
        for (int b = 0; b < 2; b++)
            for (int c = 0; c < 5; c++)
                d.board[b][c] = uint8_t(card_id(natural[i].board[b][c]));
        deals[1][i] = d;
        deals[1][i].hands[0][0] = 52;
        deals[2][i] = deals[1][i];
        deals[2][i].hands[0][1] = 53;
        deals[3][i] = J::random_deal(rng);
    }
    uint64_t checksum = 0;
    const auto native_parts = median_time(
        [&](unsigned p) {
            uint64_t h = 0;
            for (size_t i = p; i < samples; i += threads)
                h += digest(TAIWANESE::evaluate_parts(natural[i].hands[0], natural[i].board[0]));
            return h;
        },
        checksum, threads);
    const auto native_full = median_time(
        [&](unsigned p) {
            uint64_t h = 0;
            for (size_t i = p; i < samples; i += threads) {
                const auto parts = TAIWANESE::evaluate(natural[i]);
                const auto matrix = payoff_matrix(parts);
                h += digest(parts[0][0]) + uint64_t(matrix[i % matrix.size()] + 20);
            }
            return h;
        },
        checksum, threads);
    std::cout << std::setprecision(10) << "{\n  \"samples\": " << samples << ", \"threads\": " << threads
              << ", \"seed\": " << seed << ",\n  \"table_initialization_seconds\": " << init_seconds
              << ", \"table_bytes\": " << tables.bytes()
              << ",\n  \"timing\": \"median of 3 warmed passes; generated deals excluded; no CFR "
                 "training\",\n  \"native_parts_per_second\": "
              << samples / native_parts << ", \"native_full_deals_per_second\": " << samples / native_full
              << ",\n  \"cases\": [\n";
    const std::array<const char *, 4> labels{"zero_jokers", "one_joker_in_hero", "two_jokers_in_hero",
                                             "physical_54_card_mix"};
    for (int c = 0; c < 4; c++) {
        const auto part = median_time(
            [&](unsigned p) {
                uint64_t h = 0;
                for (size_t i = p; i < samples; i += threads)
                    h += digest(J::evaluate_parts(deals[c][i].hands[0], deals[c][i].board[0]));
                return h;
            },
            checksum, threads);
        const auto full = median_time(
            [&](unsigned p) {
                uint64_t h = 0;
                for (size_t i = p; i < samples; i += threads) {
                    const auto parts = J::evaluate(deals[c][i]);
                    const auto matrix = payoff_matrix(parts);
                    h += digest(parts[0][0]) + uint64_t(matrix[i % matrix.size()] + 20);
                }
                return h;
            },
            checksum, threads);
        std::cout << "    {\"name\": \"" << labels[c] << "\", \"parts_per_second\": " << samples / part
                  << ", \"parts_slowdown_vs_native\": " << part / native_parts
                  << ", \"full_deals_per_second\": " << samples / full
                  << ", \"full_slowdown_vs_native\": " << full / native_full << "}"
                  << (c == 3 ? "\n" : ",\n");
    }
    std::cout << "  ],\n  \"checksum\": \"" << checksum << "\"\n}\n";
}
int main(int argc, char **argv) {
    try {
        const std::string command = argc > 1 ? argv[1] : "help";
        if (command == "help" || command == "--help") {
            std::cout << "cfr_taiwanese_joker benchmark [--samples 10000] [--threads 1] [--seed 42]\n"
                      << "cfr_taiwanese_joker info\n"
                      << "cfr_taiwanese_joker export-top4 checkpoint.twres NEW-directory [--memory-mib 8192]\n"
                      << "cfr_taiwanese_joker response-top4 strategy.bin hands selection holdout [--eval-seed 123] [--csv NEW.csv]\n"
                      << "cfr_taiwanese_joker train-new iterations NEW.twres [--memory-mib 8192] [--parallel "
                         "--threads 128] [--checkpoint-every 10000000] [--progress-every 100000] [--seconds "
                         "N] [--seed 42]\n"
                      << "cfr_taiwanese_joker train additional_iterations checkpoint.twres [same training "
                         "options]\n"
                      << "cfr_taiwanese_joker verify checkpoint.twres [--memory-mib 8192]\n"
                      << "cfr_taiwanese_joker response checkpoint.twres hands selection holdout [--eval-seed "
                         "123] [--csv NEW.csv] [--memory-mib 8192]\n"
                      << "Validation windows: --rows N --first-id ID (must match on resume). Natural-card "
                         "checkpoints are rejected.\n"
                      << "Parallel mode is experimental and not serial-equivalent. No command trains unless "
                         "explicitly requested.\n";
            return 0;
        }
        if (command == "info") {
            if (argc != 2)
                throw std::invalid_argument("Unexpected info option");
            (void)J::Indexer::instance();
            std::cout << "joker_hands " << J::Indexer::HANDS << " table_bytes "
                      << uint64_t(J::Indexer::HANDS) * sizeof(disk::Row)
                      << " actions 105 private_deck 54 boards_natural_only 1\n";
            return 0;
        }
        if (command == "benchmark") {
            uint64_t samples = 10000, threads = 1, seed = 42;
            for (int i = 2; i < argc; i++) {
                const std::string flag = argv[i];
                if (++i >= argc)
                    throw std::invalid_argument("Missing benchmark option");
                const auto n = number(argv[i]);
                if (flag == "--samples")
                    samples = n;
                else if (flag == "--threads")
                    threads = n;
                else if (flag == "--seed")
                    seed = n;
                else
                    throw std::invalid_argument("Unknown benchmark option");
            }
            if (threads > 128 || samples > 1000000)
                throw std::invalid_argument("Benchmark limits exceeded");
            benchmark(size_t(samples), unsigned(threads), seed);
            return 0;
        }
        if (command == "response-top4") {
            if (argc < 6)
                throw std::invalid_argument("response-top4 strategy.bin hands selection holdout [--eval-seed 123] [--csv NEW.csv]");
            const auto hands = number(argv[3]), selection = number(argv[4]), holdout = number(argv[5]);
            if (hands < 2 || selection < 2 || holdout < 2)
                throw std::invalid_argument("Response counts must be at least two");
            uint64_t seed = 123;
            std::string csv;
            for (int i = 6; i < argc; i++) {
                const std::string flag = argv[i];
                if (++i >= argc)
                    throw std::invalid_argument("Missing compact response option");
                if (flag == "--eval-seed")
                    seed = number(argv[i]);
                else if (flag == "--csv")
                    csv = argv[i];
                else
                    throw std::invalid_argument("Unknown compact response option");
            }
            if (!seed || (!csv.empty() && std::filesystem::exists(csv)))
                throw std::invalid_argument("Use a positive seed and a new response CSV");
            const J::top4::Policy policy(argv[2]);
            (void)J::wild_tables();
            std::cout << "Compressed joker top-four policy; source_iterations " << policy.iterations()
                      << " source_digest " << policy.digest() << std::endl;
            std::ofstream out;
            if (!csv.empty()) {
                out.open(csv);
                if (!out)
                    throw std::runtime_error("Cannot create compact response CSV");
                out << "index,canonical_id,selected_action,response_ev,policy_ev,gain,iterations,evaluation_seed,table_digest\n"
                    << std::setprecision(17);
            }
            const auto result = J::evaluate_response(J::Game(), policy, hands, selection, holdout, seed,
                [&](const ResponseObservation &o) {
                    if (out.is_open()) {
                        out << o.index << ',' << o.canonical_id << ',' << o.action << ',' << o.response_ev
                            << ',' << o.policy_ev << ',' << o.gain << ',' << policy.iterations() << ','
                            << seed << ',' << policy.digest() << '\n';
                        if (!out)
                            throw std::runtime_error("Compact response CSV write failed");
                    }
                    if (o.index % 25 == 0)
                        std::cout << "evaluated_hands " << o.index + 1 << " / " << hands << std::endl;
                });
            std::cout << std::setprecision(10) << "gain " << result.gain << " SE " << result.standard_error
                      << " approximate_95_margin " << 1.96 * result.standard_error
                      << "\nMeasured response gain is a lower bound, not a convergence certificate.\n";
            return 0;
        }
        const bool fresh = command == "train-new", training = fresh || command == "train";
        const bool response = command == "response", exporting = command == "export-top4";
        if (!training && !response && !exporting && command != "verify")
            throw std::invalid_argument("Unknown joker command");
        const int first_option = training || exporting ? 4 : response ? 6 : 3;
        if (argc < first_option)
            throw std::invalid_argument("Missing command arguments");
        const std::filesystem::path path = argv[training ? 3 : 2];
        uint64_t mib = 8192, threads = 1, seed = response ? 123 : 42, every = 10000000, progress = 100000,
                 limit = 0, rows = J::Indexer::HANDS, first = 0;
        bool parallel = false;
        std::string csv;
        for (int i = first_option; i < argc; i++) {
            const std::string flag = argv[i];
            if (flag == "--parallel" && training) {
                parallel = true;
                continue;
            }
            if (++i >= argc)
                throw std::invalid_argument("Missing option");
            if (flag == "--csv" && response) {
                csv = argv[i];
                continue;
            }
            const auto n = number(argv[i]);
            if (flag == "--eval-seed" && response)
                seed = n;
            else if (flag == "--memory-mib")
                mib = n;
            else if (flag == "--rows")
                rows = n;
            else if (flag == "--first-id")
                first = n;
            else if (flag == "--threads" && training)
                threads = n;
            else if (flag == "--checkpoint-every" && training)
                every = n;
            else if (flag == "--progress-every" && training)
                progress = n;
            else if (flag == "--seconds" && training)
                limit = n;
            else if (flag == "--seed" && fresh)
                seed = n;
            else
                throw std::invalid_argument("Unknown joker option");
        }
        if (!mib || mib > SIZE_MAX / (1024 * 1024) || threads < 1 || threads > 128 ||
            (!parallel && threads != 1) || !every || !progress || !seed || !rows ||
            first >= J::Indexer::HANDS || rows > J::Indexer::HANDS - first)
            throw std::invalid_argument("Invalid joker configuration");
        const uint64_t n = training ? number(argv[2]) : 0;
        if (training && (!n || n > INT64_MAX))
            throw std::invalid_argument("Invalid iteration count");
        std::unique_ptr<disk::WriterLock> operation_lock;
        if (training)
            operation_lock =
                std::make_unique<disk::WriterLock>(path.string() + ".operation", disk::Mode::Resume);
        if (fresh && std::filesystem::exists(path))
            throw std::invalid_argument("New checkpoint already exists");
        // Build read-only completion tables before threads start. Natural checkpoints have distinct identity.
        if (!csv.empty() && std::filesystem::exists(csv))
            throw std::invalid_argument("Response CSV already exists");
        const auto init = Clock::now();
        if (training || response)
            (void)J::wild_tables();
        const J::Game game{size_t(rows), uint32_t(first)};
        using Solver = resident::Solver<J::Game>;
        resident::LoadOptions load;
        load.progress = [](const char *stage, uint64_t done, uint64_t total) {
            if (!done || done == total)
                std::cout << "loading_stage " << stage << " completed " << done << " total " << total
                          << std::endl;
        };
        auto solver = fresh ? std::make_unique<Solver>(game, size_t(mib) * 1024 * 1024, seed)
                            : std::make_unique<Solver>(game, path, size_t(mib) * 1024 * 1024, false, load);
        std::cout << "loaded_iterations " << solver->iterations() << " table_bytes " << solver->table_bytes()
                  << " initialization_seconds " << seconds(init) << std::endl;
        if (exporting) {
            J::top4::export_policy(*solver, argv[3], [](uint32_t done, uint32_t total) {
                std::cout << "exported_rows " << done << " total " << total << std::endl;
            });
            std::cout << "Joker top-four export completed.\n";
            return 0;
        }
        if (!game.full_resolution())
            std::cout << "VALIDATION WINDOW: uniform policy outside selected rows." << std::endl;
        if (response) {
            const auto hands = number(argv[3]), selection = number(argv[4]), holdout = number(argv[5]);
            if (hands < 2 || selection < 2 || holdout < 2)
                throw std::invalid_argument("Response counts must be at least two");
            std::ofstream out;
            if (!csv.empty()) {
                out.open(csv);
                if (!out)
                    throw std::runtime_error("Cannot create response CSV");
                out << "index,canonical_id,selected_action,response_ev,policy_ev,gain,iterations,evaluation_"
                       "seed,table_digest\n"
                    << std::setprecision(17);
            }
            const auto result = J::evaluate_response(
                game, *solver, hands, selection, holdout, seed, [&](const ResponseObservation &o) {
                    if (out.is_open()) {
                        out << o.index << ',' << o.canonical_id << ',' << o.action << ',' << o.response_ev
                            << ',' << o.policy_ev << ',' << o.gain << ',' << solver->iterations() << ','
                            << seed << ',' << solver->state().digest << '\n';
                        if (!out)
                            throw std::runtime_error("Response CSV write failed");
                    }
                    if (o.index % 25 == 0)
                        std::cout << "evaluated_hands " << o.index + 1 << " / " << hands << std::endl;
                });
            std::cout << std::setprecision(10) << "gain " << result.gain << " SE " << result.standard_error
                      << " approximate_95_margin " << 1.96 * result.standard_error
                      << "\nMeasured response gain is a lower bound, not a convergence certificate.\n";
            return 0;
        }
        if (!training) {
            solver->verify();
            std::cout << "Checkpoint verified.\n";
            return 0;
        }
        std::signal(SIGINT, [](int) { interrupted = 1; });
        std::signal(SIGTERM, [](int) { interrupted = 1; });
        const auto start = Clock::now();
        uint64_t done = 0;
        std::cout << "Starting " << (parallel ? "experimental-parallel" : "serial") << " joker training with "
                  << threads << " workers." << std::endl;
        double compute_seconds = 0, checkpoint_seconds = 0;
        uint64_t since_checkpoint = 0;
        while (done < n && !interrupted && (!limit || seconds(start) < limit)) {
            const auto compute_start = Clock::now();
            const auto count = solver->iterate(
                int64_t(std::min({progress, every - since_checkpoint, n - done})), unsigned(threads),
                parallel, [&] { return interrupted || (limit && seconds(start) >= limit); });
            compute_seconds += seconds(compute_start);
            done += uint64_t(count);
            since_checkpoint += uint64_t(count);
            std::cout << "iterations " << solver->iterations() << " additional_completed " << done
                      << " compute_seconds " << compute_seconds << " iterations_per_second "
                      << (compute_seconds > 0 ? done / compute_seconds : 0) << std::endl;
            if (since_checkpoint >= every || done == n || interrupted || !count ||
                (limit && seconds(start) >= limit)) {
                const auto save_start = Clock::now();
                solver->save(path);
                checkpoint_seconds += seconds(save_start);
                since_checkpoint = 0;
                std::cout << "Checkpoint saved; checkpoint_seconds " << checkpoint_seconds
                          << " elapsed_seconds " << seconds(start) << std::endl;
            }
            if (!count)
                break;
        }
        // A stop signal may arrive between the last progress print and the loop condition.
        if (since_checkpoint || (fresh && done == 0)) {
            const auto save_start = Clock::now();
            solver->save(path);
            checkpoint_seconds += seconds(save_start);
        }
        std::cout << "additional_iterations_completed " << done << " compute_seconds " << compute_seconds
                  << " checkpoint_seconds " << checkpoint_seconds << " elapsed_seconds " << seconds(start)
                  << std::endl;
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }
}
