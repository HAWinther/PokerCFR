#include "TaiwaneseResidentSolver.h"
#include "TaiwaneseTop4.h"
#include <chrono>
#include <csignal>
#include <iomanip>
#include <iostream>
namespace {
    namespace disk = TAIWANESE::disk;
    std::atomic<bool> stopped{false};
    static_assert(std::atomic<bool>::is_always_lock_free);
    void stop_handler(int) { stopped.store(true, std::memory_order_relaxed); }
    int64_t number(const char * arg, int64_t minimum) {
        size_t used = 0;
        const std::string s = arg;
        const auto value = std::stoll(s, &used);
        if (used != s.size() || value < minimum)
            throw std::invalid_argument("Invalid integer: " + s);
        return value;
    }
} // namespace
int main(int argc, char ** argv) {
    try {
        const std::string command = argc > 1 ? argv[1] : "help";
        if (command == "response-top4") {
            if (argc < 6)
                throw std::invalid_argument(
                    "response-top4 strategy.bin hands selection holdout [--eval-seed 123] [--csv NEW-file]");
            const auto hands = uint64_t(number(argv[3], 2)), selection = uint64_t(number(argv[4], 2)),
                       holdout = uint64_t(number(argv[5], 2));
            uint64_t seed = 123;
            std::string csv;
            for (int i = 6; i < argc; i++) {
                const std::string flag = argv[i];
                if (i + 1 >= argc)
                    throw std::invalid_argument("Missing top-four response option");
                const auto * value = argv[++i];
                if (flag == "--eval-seed")
                    seed = uint64_t(number(value, 1));
                else if (flag == "--csv")
                    csv = value;
                else
                    throw std::invalid_argument("Unknown top-four response option");
            }
            if (!csv.empty() && std::filesystem::exists(csv))
                throw std::invalid_argument("Response CSV already exists");
            TAIWANESE::top4::Policy policy(argv[2]);
            TAIWANESE::SharedCanonicalGame game;
            std::cout << "Compressed top-four policy; source_iterations " << policy.iterations() << " source_digest "
                      << policy.digest() << std::endl;
            std::ofstream out;
            if (!csv.empty()) {
                out.open(csv);
                if (!out)
                    throw std::runtime_error("Cannot create compact response CSV");
                out << std::setprecision(17)
                    << "index,canonical_id,selected_action,response_ev,policy_ev,gain,policy_view,iterations,"
                       "evaluation_seed,table_digest\n";
            }
            const auto result = TAIWANESE::evaluate_response(
                game, policy, hands, selection, holdout, seed, [&](const TAIWANESE::ResponseObservation & o) {
                    if (out.is_open()) {
                        out << o.index << "," << o.canonical_id << "," << o.action << "," << o.response_ev << ","
                            << o.policy_ev << "," << o.gain << ",top4," << policy.iterations() << "," << seed << ","
                            << policy.digest() << "\n";
                        if (!out)
                            throw std::runtime_error("Compact response CSV write failed");
                    }
                });
            std::cout << std::setprecision(10) << "gain " << result.gain << " SE " << result.standard_error
                      << " approximate_95_margin " << 1.96 * result.standard_error
                      << "\nMeasured response gain is a lower bound, not a convergence certificate.\n";
            return 0;
        }
        if (command == "version") {
            std::cout << "cfr_taiwanese_resident fast-load-v2 "
#ifdef CFR_RESIDENT_SQLITE_IMPORT
                      << "optional-sqlite-import"
#else
                      << "native-only"
#endif
                      << std::endl;
            return 0;
        }
        if (command == "help") {
#ifdef CFR_RESIDENT_SQLITE_IMPORT
            std::cout << "Optional legacy import: cfr_taiwanese_resident import source.sqlite3 destination.twres "
                         "[--memory-mib 8192] [--sqlite-stream]\n";
#else
            std::cout << "Native-only build: SQLite is not required.\n";
#endif
            std::cout
                << "cfr_taiwanese_resident response-top4 strategy.bin hands selection holdout [--eval-seed 123] [--csv "
                   "NEW-file]\n"
                << "cfr_taiwanese_resident export-top4 checkpoint.twres NEW-directory [--memory-mib 8192]\n"
                << "cfr_taiwanese_resident train-new iterations NEW-checkpoint.twres [--seed 42] [--parallel] "
                   "[--threads 128] [--memory-mib 8192] [--checkpoint-every 100000] [--seconds N]\n"
                << "cfr_taiwanese_resident train additional_iterations checkpoint.twres [--threads 1] "
                   "[--parallel] [--memory-mib 8192] [--checkpoint-every 100000] [--seconds N]\n"
                << "cfr_taiwanese_resident verify checkpoint.twres [--memory-mib 8192]\n"
                << "cfr_taiwanese_resident response checkpoint.twres hands selection holdout [--policy "
                   "average|current|updated-average] [--eval-seed 123] [--csv observations.csv] [--memory-mib 8192]\n"
                << "Fast startup: --load-threads 1..128 (default: up to 32); legacy import, if enabled, uses a RAM "
                   "snapshot; "
                   "--sqlite-stream opts into the smaller-memory disk scan.\n"
                << "Defaults to all canonical hands. Validation-only windows: --rows N --first-id ID (must match "
                   "source).\n"
                << "Parallel is experimental, with coherent row snapshots and stale policies; it is not "
                   "serial-equivalent.\n";
            return 0;
        }
        const bool exporting = command == "export-top4", fresh = command == "train-new",
                   importing = command == "import", training = command == "train" || fresh,
                   response = command == "response";
        if (!exporting && !importing && !training && !response && command != "verify")
            throw std::invalid_argument("Unknown resident command");
        const int options = importing || training || exporting ? 4 : response ? 6 : 3;
        if (argc < options)
            throw std::invalid_argument("Missing arguments; use help");
        const std::filesystem::path path = argv[training ? 3 : 2];
        size_t mib = 8192;
        unsigned threads = 1;
        int64_t every = 100000, seconds = 0;
        bool parallel = false;
        unsigned load_threads = 0;
        bool sqlite_snapshot = true;
        uint64_t seed = response ? 123 : 42;
        size_t rows = TAIWANESE::HandIndexer::HANDS;
        uint32_t first = 0;
        auto policy = disk::PolicyKind::Average;
        std::string csv, policy_name = "average";
        for (int i = options; i < argc; i++) {
            const std::string flag = argv[i];
            if (flag == "--sqlite-stream" && importing) {
                sqlite_snapshot = false;
                continue;
            }
            if (flag == "--parallel" && training) {
                parallel = true;
                continue;
            }
            if (i + 1 >= argc)
                throw std::invalid_argument("Missing option value");
            const auto * value = argv[++i];
            if (flag == "--memory-mib") {
                const auto n = number(value, 1);
                if (uint64_t(n) > SIZE_MAX / (1024 * 1024))
                    throw std::invalid_argument("Memory overflow");
                mib = size_t(n);
            } else if (flag == "--load-threads") {
                const auto n = number(value, 1);
                if (n > 128)
                    throw std::invalid_argument("Use 1..128 load threads");
                load_threads = unsigned(n);
            } else if (flag == "--rows") {
                const auto n = number(value, 1);
                if (n > TAIWANESE::HandIndexer::HANDS)
                    throw std::invalid_argument("Too many rows");
                rows = size_t(n);
            } else if (flag == "--first-id") {
                const auto n = number(value, 0);
                if (n >= TAIWANESE::HandIndexer::HANDS)
                    throw std::invalid_argument("Invalid first ID");
                first = uint32_t(n);
            } else if (flag == "--threads" && training) {
                const auto n = number(value, 1);
                if (n > 128)
                    throw std::invalid_argument("Use 1..128 threads");
                threads = unsigned(n);
            } else if (flag == "--checkpoint-every" && training)
                every = number(value, 1);
            else if (flag == "--seconds" && training)
                seconds = number(value, 1);
            else if (flag == "--seed" && fresh)
                seed = uint64_t(number(value, 1));
            else if (flag == "--eval-seed" && response)
                seed = uint64_t(number(value, 1));
            else if (flag == "--csv" && response)
                csv = value;
            else if (flag == "--policy" && response) {
                const std::string p = value;
                policy_name = p;
                if (p == "average")
                    policy = disk::PolicyKind::Average;
                else if (p == "current")
                    policy = disk::PolicyKind::Current;
                else if (p == "updated-average")
                    policy = disk::PolicyKind::UpdatedAverage;
                else
                    throw std::invalid_argument("Unknown policy");
            } else
                throw std::invalid_argument("Unknown option: " + flag);
        }
        if (!csv.empty() && std::filesystem::exists(csv))
            throw std::invalid_argument("Response CSV already exists");
        if (threads > 1 && !parallel)
            throw std::invalid_argument("Multiple threads require explicit --parallel");
        const auto iterations = training ? number(argv[2], 1) : 0;
        const auto hands = response ? uint64_t(number(argv[3], 2)) : 0,
                   selection = response ? uint64_t(number(argv[4], 2)) : 0,
                   holdout = response ? uint64_t(number(argv[5], 2)) : 0;
        std::unique_ptr<TAIWANESE::disk::WriterLock> operation_lock;
        if (importing || training)
            operation_lock = std::make_unique<TAIWANESE::disk::WriterLock>(
                (importing ? std::filesystem::path(argv[3]) : path).string() + ".operation", disk::Mode::Resume);
        if ((importing || fresh) && std::filesystem::exists(argv[3]))
            throw std::invalid_argument("New checkpoint destination already exists");
        TAIWANESE::SharedCanonicalGame game(rows, first);
        if (fresh)
            std::cout << "Starting fresh in RAM; no checkpoint file will be read." << std::endl;
        else
            std::cout << "Opening " << path << "; validating/loading complete checkpoint before work." << std::endl;
        const auto start = std::chrono::steady_clock::now();
        TAIWANESE::resident::LoadOptions load_options;
        load_options.threads = load_threads;
        load_options.sqlite_snapshot = sqlite_snapshot;
        std::string loading_phase;
        auto phase_start = start, last_print = start;
        load_options.progress = [&](const char * stage, uint64_t completed, uint64_t total) {
            const auto now = std::chrono::steady_clock::now();
            const bool changed = loading_phase != stage;
            if (changed) {
                loading_phase = stage;
                phase_start = now;
            }
            if (changed || completed == total || now - last_print >= std::chrono::seconds(1)) {
                std::cout << "loading_stage " << stage << " completed " << completed << " total " << total
                          << " stage_seconds " << std::chrono::duration<double>(now - phase_start).count()
                          << " startup_seconds " << std::chrono::duration<double>(now - start).count() << std::endl;
                last_print = now;
            }
        };
        auto solver = fresh ?
                          TAIWANESE::resident::CanonicalSolver(game, mib * 1024 * 1024, seed) :
                          TAIWANESE::resident::CanonicalSolver(game, path, mib * 1024 * 1024, importing, load_options);
        std::cout << (game.full_resolution() ? "Full-resolution model" : "VALIDATION WINDOW; uniform outside")
                  << std::endl;
        std::cout << std::setprecision(10) << "loaded_iterations " << solver.iterations() << " table_bytes "
                  << solver.table_bytes() << " initialization_seconds "
                  << std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() << std::endl;
        if (exporting) {
            TAIWANESE::top4::export_policy(solver, argv[3], [](uint32_t done, uint32_t total) {
                std::cout << "exported_rows " << done << " total " << total << std::endl;
            });
            std::cout << "Exported top-four strategy and compression diagnostics.\n";
            return 0;
        }
        if (importing) {
            solver.save(argv[3]);
            std::cout << "Imported and validated; source unchanged.\n";
            return 0;
        }
        if (training) {
            std::signal(SIGINT, stop_handler);
            std::signal(SIGTERM, stop_handler);
            const auto begin = std::chrono::steady_clock::now();
            int64_t remaining = iterations;
            auto stop = [&] {
                return stopped.load(std::memory_order_relaxed) ||
                       (seconds &&
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count() >= seconds);
            };
            std::cout << "Starting " << (parallel ? "experimental parallel" : "serial") << " training with " << threads
                      << " worker(s)." << std::endl;
            while (remaining && !stop()) {
                const auto computing = std::chrono::steady_clock::now();
                const auto n = solver.iterate(std::min(remaining, every), threads, parallel, stop);
                remaining -= n;
                const auto saving = std::chrono::steady_clock::now();
                solver.save(path);
                const auto now = std::chrono::steady_clock::now();
                const double compute_seconds = std::chrono::duration<double>(saving - computing).count();
                std::cout << "iterations " << solver.iterations() << " hand_updates " << solver.state().updates
                          << " threads " << threads << " mode "
                          << (solver.parallel_mode() ? "experimental-parallel" : "serial")
                          << " training_and_save_seconds " << std::chrono::duration<double>(now - begin).count()
                          << " compute_seconds " << compute_seconds << " iterations_per_second "
                          << (compute_seconds > 0 ? n / compute_seconds : 0) << " checkpoint_seconds "
                          << std::chrono::duration<double>(now - saving).count() << std::endl;
                if (!n)
                    break;
            }
            std::cout << "Checkpoint saved; additional_iterations_completed " << iterations - remaining << std::endl;
            return 0;
        }
        if (response) {
            TAIWANESE::disk::PolicyView view(solver, policy);
            std::ofstream observations;
            if (!csv.empty()) {
                observations.open(csv);
                if (!observations)
                    throw std::runtime_error("Cannot create response CSV");
                observations << std::setprecision(17)
                             << "index,canonical_id,selected_action,response_ev,policy_ev,gain,policy_view,iterations,"
                                "evaluation_seed,table_digest\n";
            }
            const auto result = TAIWANESE::evaluate_response(
                game, view, hands, selection, holdout, seed, [&](const TAIWANESE::ResponseObservation & o) {
                    if (observations.is_open()) {
                        observations << o.index << "," << o.canonical_id << "," << o.action << "," << o.response_ev
                                     << "," << o.policy_ev << "," << o.gain << "," << policy_name << ","
                                     << solver.iterations() << "," << seed << "," << solver.state().digest << "\n";
                        if (!observations)
                            throw std::runtime_error("Response CSV write failed");
                    }
                });
            std::cout << "gain " << result.gain << " SE " << result.standard_error << " approximate_95_margin "
                      << 1.96 * result.standard_error
                      << "\nMeasured response gain is a lower bound, not a convergence certificate.\n";
            return 0;
        }
        // Construction already performs complete validation; do not scan a second time.
        std::cout << "Complete resident verification passed.\n";
        return 0;
    } catch (const std::exception & e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }
}
