#ifndef POKERCFR_TAIWANESE_CHECKPOINT_H
#define POKERCFR_TAIWANESE_CHECKPOINT_H
#include "TaiwaneseSharedGame.h"
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <sstream>
#include <sys/file.h>
#include <type_traits>
#include <unistd.h>
namespace TAIWANESE::disk {
    enum class Mode { Create, Resume, ReadOnly };
    using LoadProgress = std::function<void(const char *, uint64_t, uint64_t)>;
    struct Row {
        std::array<float, ACTIONS> regret{}, sum{};
        uint64_t updates = 0, averaged = 0, checksum = 0;
    };
    static_assert(sizeof(float) == 4 && sizeof(Row) == 864 && offsetof(Row, checksum) == 856 &&
                  std::is_trivially_copyable_v<Row>);
    inline uint64_t row_checksum(uint64_t id, const Row & row) {
        uint64_t hash = 14695981039346656037ULL;
        MCCFR::detail::checksum_bytes(hash, reinterpret_cast<const char *>(&id), sizeof id);
        MCCFR::detail::checksum_bytes(hash, reinterpret_cast<const char *>(&row), offsetof(Row, checksum));
        return hash;
    }
    struct State {
        std::string game, rng;
        uint64_t rows = 0, seed = 42, updates = 0, averaged = 0, stored = 0, digest = 0;
        uint32_t actions = 0, batch_size = 1;
        uint64_t sampled_deals = 0;
        int64_t iterations = 0, warmup = 0;
    };
    inline std::string encode(const State & s) {
        std::string out = "TWSQL2\n";
        auto add = [&](const auto & x) { out.append(reinterpret_cast<const char *>(&x), sizeof x); };
        const uint32_t endian = 0x01020304;
        add(endian);
        add(s.rows);
        add(s.actions);
        add(s.iterations);
        add(s.warmup);
        add(s.seed);
        add(s.updates);
        add(s.averaged);
        add(s.stored);
        add(s.digest);
        add(s.batch_size);
        add(s.sampled_deals);
        for (const auto * text : {&s.game, &s.rng}) {
            if (text->size() > 32768)
                throw std::runtime_error("Oversized disk metadata");
            const uint32_t n = uint32_t(text->size());
            add(n);
            out += *text;
        }
        uint64_t hash = 14695981039346656037ULL;
        MCCFR::detail::checksum_bytes(hash, out.data(), out.size());
        add(hash);
        if (out.size() > 65536)
            throw std::runtime_error("Oversized disk metadata");
        return out;
    }
    inline State decode(const void * data, int length) {
        if (length < 16 || length > 65536 || !data)
            throw std::runtime_error("Invalid disk metadata size");
        const auto * bytes = static_cast<const char *>(data);
        const size_t end = size_t(length) - 8;
        size_t offset = 7;
        uint64_t hash = 14695981039346656037ULL, expected = 0;
        std::memcpy(&expected, bytes + end, 8);
        MCCFR::detail::checksum_bytes(hash, bytes, end);
        const bool legacy = std::memcmp(bytes, "TWSQL1\n", 7) == 0;
        if ((!legacy && std::memcmp(bytes, "TWSQL2\n", 7)) || hash != expected)
            throw std::runtime_error("Disk metadata checksum/version mismatch");
        auto get = [&](auto & value) {
            if (offset + sizeof value > end)
                throw std::runtime_error("Truncated disk metadata");
            std::memcpy(&value, bytes + offset, sizeof value);
            offset += sizeof value;
        };
        uint32_t endian = 0;
        get(endian);
        if (endian != 0x01020304)
            throw std::runtime_error("Incompatible disk byte order");
        State s;
        get(s.rows);
        get(s.actions);
        get(s.iterations);
        get(s.warmup);
        get(s.seed);
        get(s.updates);
        get(s.averaged);
        get(s.stored);
        get(s.digest);
        if (legacy) {
            s.batch_size = 1;
            s.sampled_deals = uint64_t(s.iterations) * 2;
        } else {
            get(s.batch_size);
            get(s.sampled_deals);
        }
        for (auto * text : {&s.game, &s.rng}) {
            uint32_t n = 0;
            get(n);
            if (n > 32768 || offset + n > end)
                throw std::runtime_error("Invalid disk metadata string");
            text->assign(bytes + offset, n);
            offset += n;
        }
        if (offset != end || !s.rows || s.actions < 1 || s.actions > ACTIONS || s.iterations < 0 || s.warmup < 0 ||
            !s.seed || s.averaged > s.updates || s.stored > s.rows || s.stored > s.updates ||
            s.updates > uint64_t(s.iterations) * 2 || s.batch_size < 1 || s.batch_size > 256 ||
            s.sampled_deals < uint64_t(s.iterations) * 2)
            throw std::runtime_error("Invalid disk checkpoint counters");
        return s;
    }
    struct WriterLock {
        int fd = -1;
        WriterLock(const std::filesystem::path & path, Mode mode) {
            if (mode != Mode::ReadOnly) {
                fd = ::open((path.string() + ".writer-lock").c_str(), O_CREAT | O_RDWR, 0600);
                if (fd < 0 || ::flock(fd, LOCK_EX | LOCK_NB)) {
                    if (fd >= 0)
                        ::close(fd);
                    fd = -1;
                    throw std::runtime_error("Another writer holds this database, or its writer lock cannot be opened");
                }
            }
        }
        ~WriterLock() {
            if (fd >= 0)
                ::close(fd);
        } // Keep the lock inode to avoid unlink/recreate races.
    };
    // Read-only deployment/evaluation views. Training always uses regret matching as before.
    enum class PolicyKind { Average, Current, UpdatedAverage };
    inline void policy_strategy(const Row & row, int actions, PolicyKind kind, double * out) {
        if (actions < 1 || actions > ACTIONS)
            throw std::invalid_argument("Invalid policy-view action count");
        double total = 0;
        if (kind == PolicyKind::Average) {
            for (int a = 0; a < actions; a++)
                total += (out[a] = row.sum[a]);
            for (int a = 0; a < actions; a++)
                out[a] = total > 0 ? out[a] / total : 1.0 / actions;
            return;
        }
        for (int a = 0; a < actions; a++) {
            out[a] = std::max(0.0, double(row.regret[a]));
            total += out[a];
        }
        for (int a = 0; a < actions; a++)
            out[a] = total > 0 ? out[a] / total : 1.0 / actions;
        if (kind == PolicyKind::Current)
            return;
        if (!row.averaged) {
            std::fill(out, out + actions, 1.0 / actions);
            return;
        }
        total = 0;
        for (int a = 0; a < actions; a++) {
            out[a] = std::max(0.0, double(row.sum[a]) - 1.0 / actions + out[a]);
            total += out[a];
        }
        for (int a = 0; a < actions; a++)
            out[a] = total > 0 ? out[a] / total : 1.0 / actions;
    }
    template <class Backend>
    class PolicyView {
        const Backend & backend_;
        PolicyKind kind_;

      public:
        PolicyView(const Backend & backend, PolicyKind kind) : backend_(backend), kind_(kind) {
            if (kind == PolicyKind::UpdatedAverage && backend.state().warmup != 0)
                throw std::invalid_argument(
                    "Updated-average view requires zero warm-up and the standard zero initial regrets");
        }
        void average_strategy(size_t row, int actions, double * out) const {
            if (actions < 1 || uint32_t(actions) != backend_.state().actions)
                throw std::invalid_argument("Wrong policy-view action count");
            policy_strategy(backend_.raw_row(row), actions, kind_, out);
        }
    };
} // namespace TAIWANESE::disk
#endif
