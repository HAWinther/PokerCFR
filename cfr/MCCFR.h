#ifndef MCCFR_HEADER
#define MCCFR_HEADER

//=====================================================================================
// Monte Carlo CFR (external sampling) for two-player zero-sum games that are too big for the exact
// solver in CFR.h. Each iteration samples a deal, explores all actions of one player (the "traverser")
// and samples the opponent's actions from its current strategy.
//
// A game is a class with (State must be copyable):
//   using State = ...;
//   std::string name() const;
//   size_t num_infosets() const;                 // information sets are numbered 0 .. num_infosets()-1
//   int max_actions() const;
//   State deal(std::mt19937_64 & rng) const;     // samples ALL chance events (e.g. every card) up front
//   bool is_terminal(const State &) const;
//   int current_player(const State &) const;     // 0 or 1
//   int num_actions(const State &) const;
//   void apply(State &, int action) const;
//   double utility(const State &, int player) const;   // at a terminal state
//   size_t infoset(const State &) const;         // the current player's information set; card abstraction goes here
//
// Regrets use regret matching (negative regrets kept); the average strategy accumulates the opponent's
// strategy at its nodes ("stochastically weighted averaging"), optionally only after a warm-up.
// Tables are shared between threads (lock-free updates with compare-and-swap).
//=====================================================================================

#include "ActionBuffer.h"
#include "SimultaneousUpdate.h"
#include <array>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <functional>
#include <memory>
#include <limits>
#include <mutex>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace MCCFR {

  namespace detail {
    inline void checksum_bytes(uint64_t & hash, const char * bytes, size_t n) {
      for(size_t i = 0; i < n; i++) { hash ^= static_cast<unsigned char>(bytes[i]); hash *= 1099511628211ULL; }
    }
    inline void atomic_add(std::atomic<float> & x, float d) {
      float old = x.load(std::memory_order_relaxed);
      while(not x.compare_exchange_weak(old, old + d, std::memory_order_relaxed)) {}
    }
  }

  template<class GAME>
  class Solver {
    public:
      using State = typename GAME::State;

      explicit Solver(const GAME & game, size_t max_table_bytes = std::numeric_limits<size_t>::max())
        : g(game), na_max(game.max_actions()), n_infosets(game.num_infosets()),
          n_entries(checked_entries(n_infosets, na_max, max_table_bytes)),
          regret(new std::atomic<float>[n_entries]()), strategy_sum(new std::atomic<float>[n_entries]()) {}

      size_t table_bytes() const { return 2 * n_entries * sizeof(std::atomic<float>); }
      static constexpr size_t inactive_infoset = std::numeric_limits<size_t>::max();

      int64_t iterations() const { return iteration.load(); }
      // Two players unless the game says otherwise (GAME::num_players()); each iteration traverses for every player
      int num_players() const { if constexpr(requires(const GAME & x) { x.num_players(); }) return g.num_players(); else return 2; }
      int64_t averaging_starts_at = 0;     // iterations before this are not averaged (warm-up)

      // Regret-based pruning (as in Pluribus): after `prune_after` iterations, in a fraction `prune_probability`
      // of the traversals, actions whose cumulative regret is below `prune_threshold` are not explored. They have
      // zero probability in the current strategy, so this only saves time; the other traversals still explore
      // them so that they can recover. Disabled while prune_after < 0.
      int64_t prune_after = -1;
      float prune_threshold = -300.0f;
      double prune_probability = 0.95;
      // Optional: where pruning may happen (e.g. not on the last street, where close decisions need every sample)
      std::function<bool(const State &)> prune_allowed;

      // Linear-CFR-style discounting (as in Pluribus): while iterations() <= discount_until, every
      // discount_interval iterations all regrets and strategy sums are multiplied by k/(k+1), k = the number of
      // intervals so far. Early, poor iterations then count less. Disabled while discount_interval <= 0;
      // discount_until < 0: for the whole run.
      int64_t discount_interval = 0;
      int64_t discount_until = 0;

      // Runs n iterations (each: a fresh deal per traversing player) on `threads` threads
      void iterate(int64_t n, int threads = 0, uint64_t seed = 0) {
        if constexpr(shared_policy) throw std::invalid_argument("Shared simultaneous tables require iterate_full_mixture");
        else iterate_impl<false>(n, threads, seed);
      }

      // Chance-sampled CFR for a one-shot simultaneous game encoded as two hidden sequential
      // decisions (player 0 then player 1), each with max_actions() actions and one infoset per seat.
      // Optional game hooks return that seat's private infoset and all its action EVs against
      // the supplied opponent mixture, in the solver's action order. They must not expose chance
      // outcomes or the other player's action through the infoset. Each iteration still samples
      // two independent deals and alternates the regret updates, as in iterate(). Only opponent
      // action sampling is integrated out; this is not a full-chance or full-resolution solve.
      // A symmetric game may opt into shared rows with shared_simultaneous_policy=true. It must
      // additionally project policy snapshots via simultaneous_project() and return orbit-averaged
      // action values. In this mode inactive_infoset means fixed uniform play outside a test window;
      // each traverser averages its own pre-update policy once. See TaiwaneseSharedGame.h.
      void iterate_full_mixture(int64_t n, int threads = 0, uint64_t seed = 0)
        requires requires(const GAME & game, const State & s, double * out) {
          game.simultaneous_infoset(s, 0);
          game.simultaneous_values(s, 0, out, out);
        } {
        if(num_players() != 2) throw std::invalid_argument("Full-mixture updates require two players");
        if(prune_after >= 0) throw std::invalid_argument("Pruning is not supported by full-mixture updates");
        iterate_impl<true>(n, threads, seed);
      }

      // Independent dense-storage reference for fixed conditional chance batches.
      void iterate_conditional_mixture(int64_t n,unsigned batch,uint64_t seed=42)
        requires requires(const GAME & game,const State & state,std::mt19937_64 & rng) {
          game.conditional_deal(state,0,rng);
        } {
        if(!seed||!shared_policy||num_players()!=2||prune_after>=0||batch<1||batch>256)
          throw std::invalid_argument("Conditional updates require a shared two-seat game, no pruning and batch 1..256");
        iterate_impl<true>(n,1,seed,batch);
      }

      // Trains this solver as a best response for `player` against `opponent`'s (fixed) average strategy
      void iterate_best_response(const Solver & opponent, int player, int64_t n, int threads = 0, uint64_t seed = 0) {
        if constexpr(shared_policy) throw std::invalid_argument("Use a separate response learner for shared tables");
        else run_threads(threads, [&](int t, int nthreads) {
          std::mt19937_64 rng(seed_for(seed, t) ^ 0xB5);
          for(int64_t k = t; k < n; k += nthreads) {
            const int64_t it = ++iteration;
            State s = g.deal(rng);
            traverse(s, player, rng, it, &opponent, false);
          }
        });
      }

      std::vector<double> current_strategy(size_t infoset, int na) const {
        std::vector<double> s(na);
        regret_matching(infoset, na, s.data());
        return s;
      }
      std::vector<double> average_strategy(size_t infoset, int na) const {
        std::vector<double> s(na, 1.0 / na);
        double total = 0;
        for(int a = 0; a < na; a++) total += strategy_sum[infoset * na_max + a].load(std::memory_order_relaxed);
        if(total > 0) for(int a = 0; a < na; a++) s[a] = strategy_sum[infoset * na_max + a].load(std::memory_order_relaxed) / total;
        return s;
      }
      void average_strategy(size_t infoset, int na, double * out) const {
        double total = 0;
        for(int a = 0; a < na; a++) total += (out[a] = strategy_sum[infoset * na_max + a].load(std::memory_order_relaxed));
        for(int a = 0; a < na; a++) out[a] = total > 0 ? out[a] / total : 1.0 / na;
      }
      // How often an information set has been averaged (0 = never reached by the opponent sampling)
      double visits(size_t infoset) const {
        double total = 0;
        for(int a = 0; a < na_max; a++) total += strategy_sum[infoset * na_max + a].load(std::memory_order_relaxed);
        return total;
      }

      // A policy: fills the action probabilities at an information set with `na` actions
      using Policy = std::function<void(size_t, int, double *)>;

      // The average strategy (the solution)
      Policy average_policy() const {
        return [this](size_t I, int na, double * out) { auto st = average_strategy(I, na); std::copy(st.begin(), st.end(), out); };
      }
      // The greedy policy of a best-response learner: the action with the highest accumulated regret (= the best
      // estimated value against the fixed opponent). Where nothing was learned, `fallback`'s average strategy is used.
      Policy greedy_policy(const Solver & fallback) const {
        return [this, &fallback](size_t I, int na, double * out) {
          int best = 0;
          bool learned = false;
          for(int a = 0; a < na; a++) {
            const float r = regret[I * na_max + a].load(std::memory_order_relaxed);
            if(r != 0) learned = true;
            if(r > regret[I * na_max + best].load(std::memory_order_relaxed)) best = a;
          }
          if(not learned) { auto st = fallback.average_strategy(I, na); std::copy(st.begin(), st.end(), out); return; }
          for(int a = 0; a < na; a++) out[a] = a == best ? 1.0 : 0.0;
        };
      }

      // Approximate exploitability of this solver's average strategy: trains a best response for each player
      // (`br_iterations` each), plays their greedy policies against the strategy on `deals` sampled deals and
      // returns {gain against player 1, gain against player 0, value of the strategy in self-play}. The gains are
      // lower bounds on what a perfect opponent could win (the best responses use the same abstraction).
      struct Exploitability { double gain_vs_p1 = 0, gain_vs_p0 = 0, value = 0, value_error = 0, gain_error = 0;   // gain_error: standard error of each gain (an upper estimate)
        double lower_bound() const { return (gain_vs_p1 + gain_vs_p0) / 2; } };
      // sample_actions: see evaluate_policies.
      Exploitability approximate_exploitability(int64_t br_iterations, int64_t deals, int threads = 0, uint64_t seed = 1, bool sample_actions = false) const {
        Solver b0(g), b1(g);
        b0.iterate_best_response(*this, 0, br_iterations, threads, seed + 101);
        b1.iterate_best_response(*this, 1, br_iterations, threads, seed + 202);
        auto self = evaluate_policies(g, average_policy(), average_policy(), deals, threads, seed, sample_actions);
        auto v0 = evaluate_policies(g, b0.greedy_policy(*this), average_policy(), deals, threads, seed, sample_actions);
        auto v1 = evaluate_policies(g, average_policy(), b1.greedy_policy(*this), deals, threads, seed, sample_actions);
        Exploitability e;
        e.value = self.first;
        e.value_error = self.second;
        e.gain_vs_p1 = v0.first - self.first;
        e.gain_vs_p0 = self.first - v1.first;
        e.gain_error = std::sqrt(self.second * self.second + std::max(v0.second * v0.second, v1.second * v1.second));
        return e;
      }

      // Expected value for player 0 when player 0 plays `p0`'s and player 1 plays `p1`'s average strategy,
      // averaged over `deals` sampled deals. Returns {mean, standard error}. By default every action is followed
      // (exact over the actions); with sample_actions = true one action is sampled at each decision, which is
      // far cheaper per deal in big games (more deals are needed for the same precision). The deals depend only
      // on the seed, so evaluations with the same seed and number of threads use the same deals.
      static std::pair<double,double> evaluate(const GAME & game, const Solver & p0, const Solver & p1, int64_t deals, int threads = 0, uint64_t seed = 1, bool sample_actions = false) {
        return evaluate_policies(game, p0.average_policy(), p1.average_policy(), deals, threads, seed, sample_actions);
      }

      static std::pair<double,double> evaluate_policies(const GAME & game, const Policy & p0, const Policy & p1, int64_t deals, int threads = 0, uint64_t seed = 1, bool sample_actions = false) {
        std::vector<double> sum, sum2;
        std::mutex m;
        run_threads_static(threads, [&](int t, int nthreads) {
          std::mt19937_64 rng(seed_for(seed, t) ^ 0xE7), action_rng(seed_for(seed, t) ^ 0x5A17);
          double s = 0, s2 = 0;
          for(int64_t k = t; k < deals; k += nthreads) {
            State st = game.deal(rng);
            const double v = sample_actions ? sampled_policy(game, st, p0, p1, action_rng) : expected_policy(game, st, p0, p1);
            s += v; s2 += v * v;
          }
          std::lock_guard<std::mutex> lock(m);
          sum.push_back(s); sum2.push_back(s2);
        });
        double s = 0, s2 = 0;
        for(double x : sum) s += x;
        for(double x : sum2) s2 += x;
        const double mean = s / double(deals);
        const double var = std::max(0.0, s2 / double(deals) - mean * mean);
        return {mean, std::sqrt(var / double(deals))};
      }

      // Call only with training stopped. The legacy layout is preserved by default; checked=true
      // writes v2 with an FNV-1a checksum for accidental corruption detection (not authentication).
      // Both variants use a fixed 64 KiB scratch buffer rather than a table-sized temporary.
      void save(const std::string & path, bool checked = false) const {
        std::ofstream out(path, std::ios::binary);
        if(not out) throw std::runtime_error("Cannot write " + path);
        const std::string header = std::string(checked ? "PokerLibrary MCCFR v2\n" : "PokerLibrary MCCFR v1\n") + g.name() + "\n";
        const uint64_t hsize = header.size(), n = n_entries;
        const int64_t it = iteration.load();uint64_t hash = 14695981039346656037ULL;
        auto write = [&](const void * data, size_t bytes) {
          out.write(static_cast<const char *>(data), std::streamsize(bytes));
          if(checked) detail::checksum_bytes(hash, static_cast<const char *>(data), bytes);
          if(not out) throw std::runtime_error("Cannot write " + path);
        };
        write(&hsize, sizeof hsize);write(header.data(), header.size());
        write(&it, sizeof it);write(&averaging_starts_at, sizeof averaging_starts_at);write(&n, sizeof n);
        std::array<float,16384> buf;
        for(const auto * table : {regret.get(), strategy_sum.get()})
          for(size_t offset = 0; offset < n_entries; offset += buf.size()) {
            const size_t count = std::min(buf.size(), n_entries - offset);
            for(size_t i = 0; i < count; i++) buf[i] = table[offset+i].load();
            write(buf.data(), count * sizeof(float));
          }
        if(checked) out.write(reinterpret_cast<const char *>(&hash), sizeof hash);
        out.close();if(not out) throw std::runtime_error("Cannot finish writing " + path);
      }
      // Validate the complete file before touching tables/counters, then stream it into place.
      // No concurrent training or modification of the input file is supported during loading.
      void load(const std::string & path) {
        std::ifstream in(path, std::ios::binary);
        if(not in) throw std::runtime_error("Cannot read " + path);
        auto read = [&](void * data, size_t bytes) {
          in.read(static_cast<char *>(data), std::streamsize(bytes));
          if(not in) throw std::runtime_error(path + ": truncated or unreadable checkpoint");
        };
        uint64_t hsize = 0, n = 0;read(&hsize, sizeof hsize);
        if(hsize > 100000) throw std::runtime_error(path + " is not an MCCFR strategy file");
        std::string header(hsize, ' ');read(header.data(), header.size());
        const bool checked = header == "PokerLibrary MCCFR v2\n" + g.name() + "\n";
        if(not checked and header != "PokerLibrary MCCFR v1\n" + g.name() + "\n")
          throw std::runtime_error(path + ": checkpoint version or game identity mismatch");
        uint64_t hash = 14695981039346656037ULL;
        if(checked) { detail::checksum_bytes(hash, reinterpret_cast<const char *>(&hsize), sizeof hsize);detail::checksum_bytes(hash, header.data(), header.size()); }
        auto read_hashed = [&](void * data, size_t bytes) { read(data, bytes);if(checked) detail::checksum_bytes(hash, static_cast<const char *>(data), bytes); };
        int64_t it = 0, warmup = 0;
        read_hashed(&it, sizeof it);read_hashed(&warmup, sizeof warmup);read_hashed(&n, sizeof n);
        if(n != n_entries or it < 0) throw std::runtime_error(path + ": invalid checkpoint dimensions/counters");
        const auto payload = in.tellg();
        in.seekg(0, std::ios::end);const auto length = in.tellg();
        if(length < payload or uint64_t(length - payload) != 2*n*sizeof(float) + (checked ? sizeof(hash) : 0))
          throw std::runtime_error(path + ": truncated checkpoint or trailing data");
        in.seekg(payload);std::array<float,16384> buf;
        for(int table = 0; table < 2; table++)
          for(size_t offset = 0; offset < n_entries; offset += buf.size()) {
            const size_t count = std::min(buf.size(), n_entries - offset);read_hashed(buf.data(), count * sizeof(float));
            for(size_t i = 0; i < count; i++) if(not std::isfinite(buf[i]) or (table == 1 and buf[i] < 0))
              throw std::runtime_error(path + ": invalid checkpoint table value");
          }
        if(checked) { uint64_t expected = 0;read(&expected, sizeof expected);if(hash != expected) throw std::runtime_error(path + ": checkpoint checksum mismatch"); }
        in.clear();in.seekg(payload);
        for(auto * table : {regret.get(), strategy_sum.get()})
          for(size_t offset = 0; offset < n_entries; offset += buf.size()) {
            const size_t count = std::min(buf.size(), n_entries - offset);read(buf.data(), count * sizeof(float));
            for(size_t i = 0; i < count; i++) table[offset+i].store(buf[i]);
          }
        averaging_starts_at = warmup;iteration = it;
      }

    private:
      static constexpr bool shared_policy = [] {
        if constexpr(requires { GAME::shared_simultaneous_policy; }) return GAME::shared_simultaneous_policy;
        else return false;
      }();
      template<bool FullMixture> void iterate_impl(int64_t n, int threads, uint64_t seed,unsigned batch=1) {
        while(n > 0) {
          int64_t chunk = n;
          const int64_t now = iteration.load();
          const bool discounting = discount_interval > 0 and (discount_until < 0 or now < discount_until);
          if(discounting) chunk = std::min(chunk, (now / discount_interval + 1) * discount_interval - now);
          run_threads(threads, [&](int t, int nthreads) {
            std::mt19937_64 rng(seed_for(seed + uint64_t(now), t));
            for(int64_t k = t; k < chunk; k += nthreads) {
              const int64_t it = ++iteration;
              for(int player = 0; player < num_players(); player++) {
                State s = g.deal(rng);
                const bool prune = prune_after >= 0 and it > prune_after and double(rng() >> 11) * 0x1.0p-53 < prune_probability;
                if constexpr(FullMixture) simultaneous_update(s, player, it,rng,batch,seed);
                else traverse(s, player, rng, it, nullptr, prune);
              }
            }
          });
          n -= chunk;
          const int64_t after = iteration.load();
          if(discounting and after % discount_interval == 0 and (discount_until < 0 or after <= discount_until)) {
            const int64_t k = after / discount_interval;
            const float f = float(double(k) / double(k + 1));
            run_threads(threads, [&](int t, int nthreads) {
              const size_t total = n_infosets * na_max;
              for(size_t i = size_t(t); i < total; i += size_t(nthreads)) {
                regret[i].store(regret[i].load(std::memory_order_relaxed) * f, std::memory_order_relaxed);
                strategy_sum[i].store(strategy_sum[i].load(std::memory_order_relaxed) * f, std::memory_order_relaxed);
              }
            });
          }
        }
      }

      // Match the generic traversal's averaging weights: player 1 is encountered once per
      // player-0 action, while player 0 is encountered once in a player-1 traversal. The constant
      // factor cancels when normalising a seat's policy, and keeps checkpoints interchangeable.
      void simultaneous_update(const State & s,int player,int64_t it,std::mt19937_64 &,unsigned batch,uint64_t seed) {
        if constexpr(shared_policy) {
          auto snapshot=[&](size_t row,double * out){regret_matching(row,na_max,out);};
          auto update=[&](size_t row,const double * sigma,const double * values,double value,bool average){
            for(int a=0;a<na_max;a++)detail::atomic_add(regret[row*na_max+a],float(values[a]-value));
            if(average)for(int a=0;a<na_max;a++)detail::atomic_add(strategy_sum[row*na_max+a],float(sigma[a]));
          };
          if(batch==1)detail::shared_simultaneous_update(g,s,player,it,averaging_starts_at,snapshot,update);
          else if constexpr(requires(std::mt19937_64 & rng) { g.conditional_deal(s,player,rng); }) {
            std::mt19937_64 conditional_rng(detail::conditional_seed(seed,it,player));
            detail::shared_conditional_update(g,s,player,it,averaging_starts_at,batch,[&]{return g.conditional_deal(s,player,conditional_rng);},snapshot,update);
          }
          else throw std::invalid_argument("Game does not support conditional batches");
        } else {
          const size_t own=g.simultaneous_infoset(s,player), other=g.simultaneous_infoset(s,1-player);
          if(own>=n_infosets||other>=n_infosets||own==other) throw std::invalid_argument("Simultaneous updates require distinct valid seat infosets");
          detail::ActionBuffer<double> sigma(na_max),opponent(na_max),values(na_max);
          regret_matching(own,na_max,sigma.data());regret_matching(other,na_max,opponent.data());
          g.simultaneous_values(s,player,opponent.data(),values.data());
          double value=0;for(int a=0;a<na_max;a++) value+=sigma.data()[a]*values.data()[a];
          for(int a=0;a<na_max;a++) detail::atomic_add(regret[own*na_max+a],float(values.data()[a]-value));
          if(it>averaging_starts_at) {
            const int weight=player==0?na_max:1;
            for(int a=0;a<na_max;a++) detail::atomic_add(strategy_sum[other*na_max+a],float(weight*opponent.data()[a]));
          }
        }
      }

      const GAME & g;
      const int na_max;
      const size_t n_infosets, n_entries;
      static size_t checked_entries(size_t rows, int actions, size_t budget) {
        constexpr size_t bytes_per_entry = 2 * sizeof(std::atomic<float>);
        if(actions < 1 || !rows || rows > std::numeric_limits<size_t>::max()/size_t(actions)/bytes_per_entry)
          throw std::invalid_argument("Invalid or overflowing solver table dimensions");
        const size_t entries = rows * size_t(actions);
        if(entries * bytes_per_entry > budget) throw std::invalid_argument("Solver tables require "+std::to_string(entries * bytes_per_entry)+" bytes, exceeding memory budget "+std::to_string(budget));
        return entries;
      }
      std::unique_ptr<std::atomic<float>[]> regret, strategy_sum;
      std::atomic<int64_t> iteration{0};

      static uint64_t seed_for(uint64_t seed, int t) { return detail::sampler_seed(seed,t); }

      template<class F> void run_threads(int threads, F && f) { run_threads_static(threads, f); }
      template<class F> static void run_threads_static(int threads, F && f) {
        const int n = threads > 0 ? threads : int(std::max(1u, std::thread::hardware_concurrency()));
        std::vector<std::thread> pool;
        std::vector<std::exception_ptr> errors(n);
        auto guarded = [&](int t) { try { f(t, n); } catch(...) { errors[t] = std::current_exception(); } };
        for(int t = 1; t < n; t++) pool.emplace_back(guarded, t);
        guarded(0);
        for(auto & th : pool) th.join();
        for(auto & e : errors) if(e) std::rethrow_exception(e);
      }

      void regret_matching(size_t I, int na, double * s) const {
        double total = 0;
        for(int a = 0; a < na; a++) { s[a] = std::max(0.0, double(regret[I * na_max + a].load(std::memory_order_relaxed))); total += s[a]; }
        for(int a = 0; a < na; a++) s[a] = total > 0 ? s[a] / total : 1.0 / na;
      }

      static int sample(const double * p, int na, std::mt19937_64 & rng) {
        const double x = double(rng() >> 11) * 0x1.0p-53;
        double acc = 0;
        for(int a = 0; a < na; a++) { acc += p[a]; if(x < acc) return a; }
        return na - 1;
      }

      // External-sampling traversal for `player`; `fixed` = opponent's fixed strategy (best-response training)
      double traverse(const State & s, int player, std::mt19937_64 & rng, int64_t it, const Solver * fixed, bool prune) {
        if(g.is_terminal(s)) return g.utility(s, player);
        const int p = g.current_player(s), na = g.num_actions(s);
        const size_t I = g.infoset(s);
        detail::ActionBuffer<double> sigma_buffer(na);
        double * sigma = sigma_buffer.data();
        if(p == player) {
          regret_matching(I, na, sigma);
          detail::ActionBuffer<double> va_buffer(na);
          double * va = va_buffer.data();
          double v = 0;
          detail::ActionBuffer<bool> explore_buffer(na);
          bool * explore = explore_buffer.data();
          int nexplore = 0;
          for(int a = 0; a < na; a++) {
            // only actions the current strategy never plays (sigma = 0) are skipped, so the value stays exact
            explore[a] = not prune or sigma[a] > 0 or regret[I * na_max + a].load(std::memory_order_relaxed) >= prune_threshold
                         or (prune_allowed and not prune_allowed(s));
            nexplore += explore[a];
          }
          if(nexplore == 0) for(int a = 0; a < na; a++) explore[a] = true;
          for(int a = 0; a < na; a++) {
            State c = s;
            g.apply(c, a);
            // Pruning saves nothing on actions that end the hand (e.g. folds), so those are always evaluated
            if(not explore[a]) { if(not g.is_terminal(c)) continue; explore[a] = true; }
            va[a] = traverse(c, player, rng, it, fixed, prune);
            v += sigma[a] * va[a];
          }
          for(int a = 0; a < na; a++) if(explore[a]) detail::atomic_add(regret[I * na_max + a], float(va[a] - v));
          if(fixed) for(int a = 0; a < na; a++) detail::atomic_add(strategy_sum[I * na_max + a], float(sigma[a]));
          return v;
        }
        if(fixed) {
          auto st = fixed->average_strategy(I, na);
          std::copy(st.begin(), st.end(), sigma);
        } else {
          regret_matching(I, na, sigma);
          if(it > averaging_starts_at)
            for(int a = 0; a < na; a++) detail::atomic_add(strategy_sum[I * na_max + a], float(sigma[a]));
        }
        State c = s;
        g.apply(c, sample(sigma, na, rng));
        return traverse(c, player, rng, it, fixed, prune);
      }

      // Value for player 0 of one playout of a deal, sampling the actions from the policies
      static double sampled_policy(const GAME & game, State s, const Policy & p0, const Policy & p1, std::mt19937_64 & rng) {
        detail::ActionBuffer<double> st_buffer(game.max_actions());
        double * st = st_buffer.data();
        while(not game.is_terminal(s)) {
          const int p = game.current_player(s), na = game.num_actions(s);
          (p == 0 ? p0 : p1)(game.infoset(s), na, st);
          game.apply(s, sample(st, na, rng));
        }
        return game.utility(s, 0);
      }

      // Expected value for player 0 of a deal, both players following their policies
      static double expected_policy(const GAME & game, const State & s, const Policy & p0, const Policy & p1) {
        if(game.is_terminal(s)) return game.utility(s, 0);
        const int p = game.current_player(s), na = game.num_actions(s);
        detail::ActionBuffer<double> st_buffer(game.max_actions());
        double * st = st_buffer.data();
        (p == 0 ? p0 : p1)(game.infoset(s), na, st);
        double v = 0;
        for(int a = 0; a < na; a++) {
          if(st[a] <= 0) continue;
          State c = s;
          game.apply(c, a);
          v += st[a] * expected_policy(game, c, p0, p1);
        }
        return v;
      }
  };
}

#endif
