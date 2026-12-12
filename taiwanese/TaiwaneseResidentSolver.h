#ifndef POKERCFR_TAIWANESE_RESIDENT_SOLVER_H
#define POKERCFR_TAIWANESE_RESIDENT_SOLVER_H
#include "TaiwaneseCheckpoint.h"
#ifdef CFR_RESIDENT_SQLITE_IMPORT
#include "TaiwaneseDiskSolver.h"
#endif
#include <fstream>
#include <mutex>
#include <thread>

namespace TAIWANESE::resident {
    struct LoadOptions {
        unsigned threads = 0;
        bool sqlite_snapshot = true;
        disk::LoadProgress progress;
    };
    inline unsigned load_workers(unsigned requested, size_t rows) {
        if (requested > 128)
            throw std::invalid_argument("Use 1..128 load threads");
        const unsigned n = requested ? requested : std::min(32u, std::max(1u, std::thread::hardware_concurrency()));
        return unsigned(std::min<size_t>(n, std::max<size_t>(1, rows)));
    }
    template <class Function>
    void parallel_workers(unsigned n, Function work) {
        std::vector<std::thread> pool;
        std::vector<std::exception_ptr> errors(n);
        auto guarded = [&](unsigned t) {
            try {
                work(t);
            } catch (...) {
                errors[t] = std::current_exception();
            }
        };
        try {
            for (unsigned t = 1; t < n; t++)
                pool.emplace_back(guarded, t);
        } catch (...) {
            for (auto & thread : pool)
                thread.join();
            throw;
        }
        guarded(0);
        for (auto & thread : pool)
            thread.join();
        for (auto & error : errors)
            if (error)
                std::rethrow_exception(error);
    }

    // Training/checkpoint/query calls require exclusive ownership of this object. Only the
    // internal worker pool accesses rows concurrently; striped locks protect complete rows.
    template <class Game>
    class Solver {
        static_assert(Game::shared_simultaneous_policy);
        const Game & game_;
        disk::State state_;
        std::vector<disk::Row> rows_;
        mutable std::array<std::mutex, 4096> locks_;
        std::mt19937_64 rng_;
        bool parallel_ = false, failed_ = false;
        struct alignas(64) Delta {
            uint64_t updates = 0, averaged = 0, stored = 0, digest = 0;
        };
        void restore_rng() {
            std::istringstream in(state_.rng);
            in >> rng_;
            if (!in)
                throw std::runtime_error("Invalid resident RNG");
            in >> std::ws;
            if (!in.eof())
                throw std::runtime_error("Trailing resident RNG");
        }
        void check_identity() const {
            if (state_.game != game_.name() || state_.rows != game_.num_infosets() ||
                state_.actions != uint32_t(game_.max_actions()))
                throw std::runtime_error("Resident game/index mismatch");
            if (state_.batch_size != 1)
                throw std::invalid_argument("Resident pilot requires batch size 1");
        }
        void allocate(size_t bytes) {
            if (state_.rows > bytes / sizeof(disk::Row) || state_.rows > rows_.max_size())
                throw std::invalid_argument("Resident row tables exceed memory budget");
            rows_.resize(size_t(state_.rows));
        }
        static void validate(uint64_t id, const disk::Row & r) {
            if (!r.updates || r.averaged > r.updates || r.checksum != disk::row_checksum(id, r))
                throw std::runtime_error("Resident row checksum/counters");
            for (int a = 0; a < ACTIONS; a++)
                if (!std::isfinite(r.regret[a]) || !std::isfinite(r.sum[a]) || r.sum[a] < 0)
                    throw std::runtime_error("Invalid resident row float");
        }
        void apply(size_t id, const double * sigma, const double * values, double value, bool average, Delta & d) {
            std::lock_guard guard(locks_[id % locks_.size()]);
            auto & r = rows_[id];
            if (r.updates == UINT64_MAX || r.averaged == UINT64_MAX)
                throw std::overflow_error("Resident row counters");
            d.digest ^= r.checksum;
            d.stored += r.updates == 0;
            for (int a = 0; a < game_.max_actions(); a++) {
                r.regret[a] += float(values[a] - value);
                if (average)
                    r.sum[a] += float(sigma[a]);
            }
            ++r.updates;
            r.averaged += average;
            r.checksum = disk::row_checksum(id, r);
            validate(id, r);
            ++d.updates;
            d.averaged += average;
            d.digest ^= r.checksum;
        }
        void step(const typename Game::State & sample, int player, int64_t it, Delta & delta) {
            // Cache a same-ID snapshot: both seats must see the same pre-update row.
            const auto own = game_.simultaneous_infoset(sample, player);
            disk::Row first{};
            bool cached = false;
            auto snapshot = [&](size_t id, double * out) {
                disk::Row r;
                if (cached && id == own)
                    r = first;
                else {
                    r = raw_row(id);
                    if (id == own) {
                        first = r;
                        cached = true;
                    }
                }
                double total = 0;
                for (int a = 0; a < game_.max_actions(); a++) {
                    out[a] = std::max(0.0, double(r.regret[a]));
                    total += out[a];
                }
                for (int a = 0; a < game_.max_actions(); a++)
                    out[a] = total > 0 ? out[a] / total : 1.0 / game_.max_actions();
            };
            MCCFR::detail::shared_simultaneous_update(
                game_,
                sample,
                player,
                it,
                state_.warmup,
                snapshot,
                [&](size_t id, const double * sigma, const double * values, double value, bool avg) {
                    apply(id, sigma, values, value, avg, delta);
                });
        }
        void merge(const Delta & d) {
            state_.updates += d.updates;
            state_.averaged += d.averaged;
            state_.stored += d.stored;
            state_.digest ^= d.digest;
        }

      public:
        // Fresh resident training needs no SQLite input or checkpoint scan.
        Solver(const Game & game, size_t bytes, uint64_t seed = 42) : game_(game) {
            if (!seed || !game.num_infosets() || game.max_actions() < 1 || game.max_actions() > ACTIONS)
                throw std::invalid_argument("Invalid fresh resident configuration");
            state_.game = game.name();
            state_.rows = game.num_infosets();
            state_.actions = uint32_t(game.max_actions());
            state_.seed = seed;
            rng_.seed(MCCFR::detail::sampler_seed(seed, 0));
            std::ostringstream text;
            text << rng_;
            state_.rng = text.str();
            check_identity();
            allocate(bytes);
        }
        // Import into an unpublished temporary object. The read transaction fixes a consistent
        // SQLite snapshot, even if a separate trainer advances the source. No source writes.
        Solver(const Game & game,
               const std::filesystem::path & path,
               size_t bytes,
               bool sqlite_source,
               LoadOptions options = {})
            : game_(game) {
            const auto progress = options.progress;
            auto allocate_rows = [&] {
                if (progress)
                    progress("allocate_row_bytes", 0, state_.rows * sizeof(disk::Row));
                allocate(bytes);
                if (progress)
                    progress("allocate_row_bytes", state_.rows * sizeof(disk::Row), state_.rows * sizeof(disk::Row));
            };
            if (sqlite_source) {
#ifdef CFR_RESIDENT_SQLITE_IMPORT
                disk::State expected;
                expected.game = game.name();
                expected.rows = game.num_infosets();
                expected.actions = game.max_actions();
                disk::Store source(
                    path,
                    disk::Mode::ReadOnly,
                    64 * 1024 * 1024,
                    expected,
                    options.sqlite_snapshot ?
                        std::max<size_t>(8 * 1024 * 1024, std::min<size_t>(bytes, size_t(65536) * 1024 * 1024)) :
                        0,
                    progress);
                state_ = source.state;
                check_identity();
                allocate_rows();
                source.verify([&](uint64_t id, const disk::Row & row) { rows_[id] = row; }, progress);
#else
                throw std::runtime_error("SQLite import is disabled; use a native .twres checkpoint or enable "
                                         "CFR_RESIDENT_SQLITE_IMPORT at build time");
#endif
            } else {
                std::ifstream in(path, std::ios::binary);
                if (!in)
                    throw std::runtime_error("Cannot open resident checkpoint");
                char magic[8];
                in.read(magic, 8);
                if (!in || std::memcmp(magic, "TWRES1\n\0", 8))
                    throw std::runtime_error("Invalid resident format");
                uint32_t length = 0;
                uint8_t mode = 0;
                in.read(reinterpret_cast<char *>(&length), sizeof length);
                if (length > 65536)
                    throw std::runtime_error("Invalid resident metadata size");
                std::string metadata(length, '\0');
                in.read(metadata.data(), length);
                state_ = disk::decode(metadata.data(), int(length));
                in.read(reinterpret_cast<char *>(&mode), 1);
                if (!in || mode > 1)
                    throw std::runtime_error("Invalid resident sampler");
                parallel_ = mode;
                uint64_t header_hash = 14695981039346656037ULL, expected_hash = 0;
                MCCFR::detail::checksum_bytes(header_hash, metadata.data(), metadata.size());
                MCCFR::detail::checksum_bytes(header_hash, reinterpret_cast<const char *>(&mode), 1);
                in.read(reinterpret_cast<char *>(&expected_hash), 8);
                if (!in || header_hash != expected_hash)
                    throw std::runtime_error("Resident header checksum");
                check_identity();
                struct Record {
                    uint64_t id;
                    disk::Row row;
                };
                static_assert(sizeof(Record) == 872 && offsetof(Record, row) == 8);
                const auto payload = in.tellg();
                in.seekg(0, std::ios::end);
                const auto end = in.tellg();
                if (payload < 0 || end < payload || uint64_t(end - payload) != state_.stored * sizeof(Record))
                    throw std::runtime_error("Resident payload size/trailing bytes");
                in.seekg(payload);
                allocate_rows();
                const uint64_t total_bytes = state_.stored * sizeof(Record);
                if (progress)
                    progress("native_read_bytes", 0, total_bytes);
                std::vector<Record> buffer(size_t(std::min<uint64_t>(16384, state_.stored)));
                uint64_t read = 0, previous = 0;
                while (read < state_.stored) {
                    const auto count = size_t(std::min<uint64_t>(buffer.size(), state_.stored - read));
                    in.read(reinterpret_cast<char *>(buffer.data()), std::streamsize(count * sizeof(Record)));
                    if (!in)
                        throw std::runtime_error("Truncated resident payload");
                    for (size_t i = 0; i < count; i++) {
                        const auto & record = buffer[i];
                        if (record.id >= state_.rows || ((read || i) && record.id <= previous))
                            throw std::runtime_error("Invalid resident row order/size");
                        rows_[record.id] = record.row;
                        previous = record.id;
                    }
                    read += count;
                    if (progress)
                        progress("native_read_bytes", read * sizeof(Record), total_bytes);
                }
                if (progress)
                    progress("native_verify_rows", 0, state_.rows);
                verify(options.threads);
                if (progress)
                    progress("native_verify_rows", state_.rows, state_.rows);
            }
            restore_rng();
        }
        const disk::State & state() const { return state_; }
        int64_t iterations() const { return state_.iterations; }
        bool parallel_mode() const { return parallel_; }
        size_t table_bytes() const { return rows_.size() * sizeof(disk::Row); }
        disk::Row raw_row(size_t id) const {
            if (id >= rows_.size())
                throw std::out_of_range("Resident row");
            std::lock_guard guard(locks_[id % locks_.size()]);
            return rows_[id];
        }
        void average_strategy(size_t id, int actions, double * out) const {
            if (actions != int(state_.actions))
                throw std::invalid_argument("Resident action count");
            disk::policy_strategy(raw_row(id), actions, disk::PolicyKind::Average, out);
        }
        void verify(unsigned requested_threads = 0) const {
            const unsigned n = load_workers(requested_threads, rows_.size());
            std::vector<Delta> partial(n);
            parallel_workers(n, [&](unsigned t) {
                auto & d = partial[t];
                const size_t begin = rows_.size() * t / n, end = rows_.size() * (t + 1) / n;
                for (size_t id = begin; id < end; id++)
                    if (rows_[id].updates) {
                        const auto & r = rows_[id];
                        validate(id, r);
                        if (d.updates > UINT64_MAX - r.updates || d.averaged > UINT64_MAX - r.averaged)
                            throw std::runtime_error("Resident aggregate count overflow");
                        ++d.stored;
                        d.updates += r.updates;
                        d.averaged += r.averaged;
                        d.digest ^= r.checksum;
                    }
            });
            Delta total;
            for (const auto & d : partial) {
                if (total.updates > UINT64_MAX - d.updates || total.averaged > UINT64_MAX - d.averaged)
                    throw std::runtime_error("Resident aggregate count overflow");
                total.stored += d.stored;
                total.updates += d.updates;
                total.averaged += d.averaged;
                total.digest ^= d.digest;
            }
            if (total.stored != state_.stored || total.updates != state_.updates || total.averaged != state_.averaged ||
                total.digest != state_.digest)
                throw std::runtime_error("Resident aggregate counters/checksum");
        }
        // mode=serial retains the imported MT stream exactly. Parallel mode uses one
        // deterministic independent stream per global iteration/seat; scheduling changes updates.
        int64_t iterate(int64_t n, unsigned threads, bool use_parallel, const std::function<bool()> & stop = {}) {
            if (failed_ || n < 0 || n > INT64_MAX - state_.iterations ||
                uint64_t(n) > (UINT64_MAX - state_.sampled_deals) / 2 ||
                uint64_t(n) > (UINT64_MAX - state_.updates) / 2 || threads < 1 || threads > 128 ||
                (!use_parallel && threads != 1) || (!use_parallel && parallel_))
                throw std::invalid_argument("Invalid resident training mode/count");
            parallel_ |= use_parallel;
            const auto start = state_.iterations;
            try {
                if (!use_parallel) {
                    Delta d;
                    for (int64_t k = 0; k < n; k++) {
                        if (stop && stop())
                            break;
                        const auto it = ++state_.iterations;
                        for (int player = 0; player < 2; player++) {
                            const auto sample = game_.deal(rng_);
                            step(sample, player, it, d);
                            ++state_.sampled_deals;
                        }
                    }
                    merge(d);
                    std::ostringstream out;
                    out << rng_;
                    state_.rng = out.str();
                } else {
                    std::atomic<int64_t> next{0}, completed{0};
                    std::atomic<bool> abort{false};
                    std::vector<Delta> deltas(threads);
                    std::vector<std::exception_ptr> errors(threads);
                    auto worker = [&](unsigned t) {
                        try {
                            while (!abort.load()) {
                                if (stop && stop())
                                    break;
                                const auto k = next.fetch_add(1);
                                if (k >= n)
                                    break;
                                const auto it = start + k + 1;
                                for (int player = 0; player < 2; player++) {
                                    std::mt19937_64 rng(MCCFR::detail::conditional_seed(state_.seed, it, player));
                                    const auto sample = game_.deal(rng);
                                    step(sample, player, it, deltas[t]);
                                }
                                ++completed;
                            }
                        } catch (...) {
                            errors[t] = std::current_exception();
                            abort = true;
                        }
                    };
                    std::vector<std::thread> pool;
                    try {
                        for (unsigned t = 1; t < threads; t++)
                            pool.emplace_back(worker, t);
                    } catch (...) {
                        abort = true;
                        for (auto & thread : pool)
                            thread.join();
                        throw;
                    }
                    worker(0);
                    for (auto & thread : pool)
                        thread.join();
                    for (auto & error : errors)
                        if (error)
                            std::rethrow_exception(error);
                    for (const auto & d : deltas)
                        merge(d);
                    state_.iterations += completed.load();
                    state_.sampled_deals += uint64_t(completed.load()) * 2;
                }
            } catch (...) {
                failed_ = true;
                throw;
            }
            return state_.iterations - start;
        }
        // Training must be quiescent. File content and parent-directory rename are fsynced.
        void save(const std::filesystem::path & destination) const {
            if (failed_)
                throw std::runtime_error("Cannot save failed resident training");
            disk::WriterLock lock(destination, disk::Mode::Resume);
            const auto temporary = destination.string() + ".tmp.XXXXXX";
            std::vector<char> name(temporary.begin(), temporary.end());
            name.push_back(0);
            const int fd = ::mkstemp(name.data());
            if (fd < 0)
                throw std::runtime_error("Cannot create resident temporary checkpoint");
            bool open = true;
            try {
                std::vector<char> buffer;
                buffer.reserve(1024 * 1024);
                auto flush = [&] {
                    const char * p = buffer.data();
                    size_t count = buffer.size();
                    while (count) {
                        const auto n = ::write(fd, p, count);
                        if (n < 0 && errno == EINTR)
                            continue;
                        if (n <= 0)
                            throw std::runtime_error("Resident checkpoint write failed");
                        p += n;
                        count -= size_t(n);
                    }
                    buffer.clear();
                };
                auto write = [&](const void * data, size_t count) {
                    const auto * p = static_cast<const char *>(data);
                    while (count) {
                        const auto n = std::min(count, 1024 * 1024 - buffer.size());
                        buffer.insert(buffer.end(), p, p + n);
                        p += n;
                        count -= n;
                        if (buffer.size() == 1024 * 1024)
                            flush();
                    }
                };
                const auto metadata = disk::encode(state_);
                const uint32_t length = uint32_t(metadata.size());
                const uint8_t mode = parallel_;
                write("TWRES1\n\0", 8);
                write(&length, sizeof length);
                write(metadata.data(), length);
                write(&mode, 1);
                uint64_t header_hash = 14695981039346656037ULL;
                MCCFR::detail::checksum_bytes(header_hash, metadata.data(), metadata.size());
                MCCFR::detail::checksum_bytes(header_hash, reinterpret_cast<const char *>(&mode), 1);
                write(&header_hash, 8);
                for (uint64_t id = 0; id < rows_.size(); id++)
                    if (rows_[id].updates) {
                        write(&id, 8);
                        write(&rows_[id], sizeof(disk::Row));
                    }
                flush();
                if (::fsync(fd))
                    throw std::runtime_error("Resident checkpoint fsync failed");
                if (::close(fd)) {
                    open = false;
                    throw std::runtime_error("Resident checkpoint close failed");
                }
                open = false;
                std::filesystem::rename(name.data(), destination);
                const auto parent =
                    destination.has_parent_path() ? destination.parent_path() : std::filesystem::path(".");
                const int dir = ::open(parent.c_str(), O_RDONLY);
                if (dir < 0)
                    throw std::runtime_error("Cannot open resident checkpoint directory");
                const int result = ::fsync(dir);
                ::close(dir);
                if (result)
                    throw std::runtime_error("Resident checkpoint directory fsync failed");
            } catch (...) {
                if (open)
                    ::close(fd);
                std::filesystem::remove(name.data());
                throw;
            }
        }
    };
    using CanonicalSolver = Solver<SharedCanonicalGame>;
} // namespace TAIWANESE::resident
#endif
