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

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace MCCFR {

  namespace detail {
    inline void atomic_add(std::atomic<float> & x, float d) {
      float old = x.load(std::memory_order_relaxed);
      while(not x.compare_exchange_weak(old, old + d, std::memory_order_relaxed)) {}
    }
  }

  template<class GAME>
  class Solver {
    public:
      using State = typename GAME::State;

      explicit Solver(const GAME & game) : g(game), na_max(game.max_actions()), n_infosets(game.num_infosets()),
        regret(new std::atomic<float>[n_infosets * na_max]()), strategy_sum(new std::atomic<float>[n_infosets * na_max]()) {}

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

      // Runs n iterations (each: one deal, both players traverse) on `threads` threads
      void iterate(int64_t n, int threads = 0, uint64_t seed = 0) {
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
                traverse(s, player, rng, it, nullptr, prune);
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

      // Trains this solver as a best response for `player` against `opponent`'s (fixed) average strategy
      void iterate_best_response(const Solver & opponent, int player, int64_t n, int threads = 0, uint64_t seed = 0) {
        run_threads(threads, [&](int t, int nthreads) {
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

      void save(const std::string & path) const {
        std::ofstream out(path, std::ios::binary);
        if(not out) throw std::runtime_error("Cannot write " + path);
        const std::string header = "PokerLibrary MCCFR v1\n" + g.name() + "\n";
        const uint64_t hsize = header.size(), n = n_infosets * na_max;
        const int64_t it = iteration.load();
        out.write(reinterpret_cast<const char *>(&hsize), sizeof hsize);
        out.write(header.data(), std::streamsize(hsize));
        out.write(reinterpret_cast<const char *>(&it), sizeof it);
        out.write(reinterpret_cast<const char *>(&averaging_starts_at), sizeof averaging_starts_at);
        out.write(reinterpret_cast<const char *>(&n), sizeof n);
        std::vector<float> buf(n);
        for(uint64_t i = 0; i < n; i++) buf[i] = regret[i].load();
        out.write(reinterpret_cast<const char *>(buf.data()), std::streamsize(n * sizeof(float)));
        for(uint64_t i = 0; i < n; i++) buf[i] = strategy_sum[i].load();
        out.write(reinterpret_cast<const char *>(buf.data()), std::streamsize(n * sizeof(float)));
      }
      void load(const std::string & path) {
        std::ifstream in(path, std::ios::binary);
        if(not in) throw std::runtime_error("Cannot read " + path);
        uint64_t hsize = 0, n = 0;
        in.read(reinterpret_cast<char *>(&hsize), sizeof hsize);
        if(hsize > 100000) throw std::runtime_error(path + " is not an MCCFR strategy file");
        std::string header(hsize, ' ');
        in.read(header.data(), std::streamsize(hsize));
        const std::string expected_header = "PokerLibrary MCCFR v1\n" + g.name() + "\n";
        if(header != expected_header) throw std::runtime_error(path + " was saved for another game:\n  " + header + "expected:\n  " + expected_header);
        int64_t it = 0;
        in.read(reinterpret_cast<char *>(&it), sizeof it);
        in.read(reinterpret_cast<char *>(&averaging_starts_at), sizeof averaging_starts_at);
        in.read(reinterpret_cast<char *>(&n), sizeof n);
        if(n != n_infosets * na_max) throw std::runtime_error(path + ": the strategy does not match the game");
        std::vector<float> buf(n);
        in.read(reinterpret_cast<char *>(buf.data()), std::streamsize(n * sizeof(float)));
        for(uint64_t i = 0; i < n; i++) regret[i].store(buf[i]);
        in.read(reinterpret_cast<char *>(buf.data()), std::streamsize(n * sizeof(float)));
        for(uint64_t i = 0; i < n; i++) strategy_sum[i].store(buf[i]);
        if(not in) throw std::runtime_error(path + ": file is truncated");
        iteration = it;
      }

    private:
      const GAME & g;
      const int na_max;
      const size_t n_infosets;
      std::unique_ptr<std::atomic<float>[]> regret, strategy_sum;
      std::atomic<int64_t> iteration{0};

      static uint64_t seed_for(uint64_t seed, int t) {
        if(seed == 0) seed = (uint64_t(std::random_device{}()) << 32) ^ std::random_device{}();
        return seed * 0x9E3779B97F4A7C15ull + uint64_t(t) * 0xD1B54A32D192ED03ull + 1;
      }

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
        double sigma[8];
        if(p == player) {
          regret_matching(I, na, sigma);
          double va[8], v = 0;
          bool explore[8];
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
        double st[8];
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
        double st[8];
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
