#ifndef BESTRESPONSE_HEADER
#define BESTRESPONSE_HEADER

//=====================================================================================
// Measuring how exploitable a strategy is, for games too big for an exact best response.
//
// MonteCarloBR finds a best response by Monte Carlo POLICY ITERATION against a fixed strategy sigma:
//   1. Start from pi = sigma for the best-responding player.
//   2. Sample deals and play them out with pi (the responder) and sigma (the opponent). At each of the
//      responder's decisions, estimate the value of EVERY action by a rollout (that action, then pi and sigma
//      to the end; all rollouts of a decision share the same cards and random numbers, so their differences
//      are precise). Average, per information set of the responder's abstraction, each action's advantage over
//      what pi does there.
//   3. Change pi only where an action is better by more than `z` standard errors (and seen at least
//      `min_visits` times). Elsewhere pi keeps doing what it did, so noise does not make it worse.
//   4. Measure pi's gain against sigma on fresh deals, with common random numbers (pi and sigma play the same
//      deal with the same random numbers, so the difference has a small error). Repeat from 2.
//
// Every round's gain is a valid LOWER BOUND on what a best response wins: pi is an actual strategy and its
// result is measured on independent deals. The responder can use any information-set function, e.g. a finer
// card abstraction than sigma's own, so that strategies with different abstractions can be compared
// against the same yardstick.
//
// Also here: evaluate_state_policies, which plays two policies defined on states (so they may come from
// different abstractions) against each other.
//=====================================================================================

#include "ActionBuffer.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

namespace MCCFR {

  template<class GAME>
  struct StatePolicies {
    using State = typename GAME::State;
    // fills out[0..na-1] with the probabilities of the current player's actions in state s
    using Policy = std::function<void(const State & s, int na, double * out)>;

    template<class F> static void run_threads(int threads, F && f) {
      const int n = threads > 0 ? threads : int(std::max(1u, std::thread::hardware_concurrency()));
      std::vector<std::thread> pool;
      std::vector<std::exception_ptr> errors(n);
      auto guarded = [&](int t) { try { f(t, n); } catch(...) { errors[t] = std::current_exception(); } };
      for(int t = 1; t < n; t++) pool.emplace_back(guarded, t);
      guarded(0);
      for(auto & th : pool) th.join();
      for(auto & e : errors) if(e) std::rethrow_exception(e);
    }
    static int sample(const double * p, int na, double u) {
      double acc = 0;
      for(int a = 0; a < na; a++) { acc += p[a]; if(u < acc) return a; }
      return na - 1;
    }
    static double uniform(std::mt19937_64 & rng) { return double(rng() >> 11) * 0x1.0p-53; }

    // Plays out s with p0 for player 0 and p1 for player 1, sampling actions; returns player 0's utility
    static double playout(const GAME & g, State s, const Policy & p0, const Policy & p1, std::mt19937_64 & rng) {
      detail::ActionBuffer<double> st_buffer(g.max_actions());
      double * st = st_buffer.data();
      while(not g.is_terminal(s)) {
        const int pl = g.current_player(s), na = g.num_actions(s);
        (pl == 0 ? p0 : p1)(s, na, st);
        g.apply(s, sample(st, na, uniform(rng)));
      }
      return g.utility(s, 0);
    }

    // Value for player 0 of p0 against p1, averaged over sampled deals and actions: {mean, standard error}
    static std::pair<double, double> evaluate(const GAME & g, const Policy & p0, const Policy & p1, int64_t deals, int threads = 0, uint64_t seed = 1) {
      std::mutex m;
      double s = 0, s2 = 0;
      run_threads(threads, [&](int t, int nt) {
        std::mt19937_64 rng(seed * 0x9E3779B97F4A7C15ull + uint64_t(t) * 7919 + 1);
        double a = 0, a2 = 0;
        for(int64_t k = t; k < deals; k += nt) { const double v = playout(g, g.deal(rng), p0, p1, rng); a += v; a2 += v * v; }
        std::lock_guard<std::mutex> lock(m);
        s += a; s2 += a2;
      });
      const double mean = s / double(deals);
      return {mean, std::sqrt(std::max(0.0, s2 / double(deals) - mean * mean) / double(deals))};
    }
  };

  template<class GAME>
  class MonteCarloBR {
    public:
      using State = typename GAME::State;
      using Policy = typename StatePolicies<GAME>::Policy;
      using Infoset = std::function<size_t(const State &)>;
      using SP = StatePolicies<GAME>;

      double z = 2.0;                 // deviate only where an action is better by more than z standard errors
      int64_t min_visits = 30;        // ... and the information set was seen at least this often

      // Optional breakdown of the gain: category(state, action pi takes there) -> 0 .. num_categories-1
      std::function<int(const State &, int)> category;
      int num_categories = 0;

      struct Round {
        int64_t samples = 0; size_t deviations = 0, changed = 0; double gain = 0, gain_error = 0;
        std::vector<double> by_category;   // the gain split by category (sums to `gain`), with `category` set
      };

      // player: the best-responding player; sigma: the fixed strategy (both players' decisions);
      // infoset / num_infosets: the responder's information sets
      MonteCarloBR(const GAME & game, int player, Policy sigma, Infoset infoset, size_t num_infosets, int max_actions)
        : g(game), br(player), sig(std::move(sigma)), info(std::move(infoset)), N(num_infosets), A(max_actions),
          dev(num_infosets, int8_t(-1)), sum(num_infosets * size_t(max_actions)), sum2(num_infosets * size_t(max_actions)), count(num_infosets) {}

      // The responder's current strategy: sigma, except at the information sets where it deviates
      Policy policy() const {
        return [this](const State & s, int na, double * out) {
          const int d = dev[info(s)];
          if(d < 0) { sig(s, na, out); return; }
          std::fill(out, out + na, 0.0);
          out[d] = 1.0;
        };
      }

      // One round of policy iteration: `samples` deals to estimate action values, `eval_deals` to measure the gain
      Round round(int64_t samples, int64_t eval_deals, int threads = 0, uint64_t seed = 1) {
        for(size_t k = 0; k < N * size_t(A); k++) { sum[k].store(0, std::memory_order_relaxed); sum2[k].store(0, std::memory_order_relaxed); }
        for(auto & c : count) c.store(0, std::memory_order_relaxed);
        const Policy pi = policy();
        SP::run_threads(threads, [&](int t, int nt) {
          std::mt19937_64 rng(seed * 0xD1B54A32D192ED03ull + uint64_t(t) * 104729 + 3);
          for(int64_t k = t; k < samples; k += nt) sample_deal(g.deal(rng), pi, rng);
        });
        // Policy improvement
        Round r;
        r.samples = samples;
        for(size_t I = 0; I < N; I++) {
          const int64_t n = count[I].load(std::memory_order_relaxed);
          if(n < min_visits) continue;
          int best = -1;
          double best_lcb = 0;
          for(int a = 0; a < A; a++) {
            const double m = sum[I * A + a].load(std::memory_order_relaxed) / double(n);
            const double var = std::max(0.0, sum2[I * A + a].load(std::memory_order_relaxed) / double(n) - m * m);
            const double lcb = m - z * std::sqrt(var / double(n));
            if(lcb > best_lcb) { best_lcb = lcb; best = a; }
          }
          if(best >= 0 and best != dev[I]) { dev[I] = int8_t(best); r.changed++; }
        }
        for(auto d : dev) r.deviations += d >= 0;
        // Measure the gain on fresh deals with the performance-difference identity:
        //   V(pi) - V(sigma) = E over play with pi [ sum over the responder's decisions of sum_a (pi(a) - sigma(a)) Q_sigma(a) ]
        // where Q_sigma(a) = the value of action a when both then follow sigma (estimated by rollouts that share their
        // random numbers). Terms are zero where pi = sigma, so this is much more precise than comparing two playouts.
        std::mutex m;
        double s = 0, s2 = 0;
        const Policy pi2 = policy();
        r.by_category.assign(size_t(std::max(0, num_categories)), 0.0);
        SP::run_threads(threads, [&](int t, int nt) {
          std::mt19937_64 rng(seed * 0x2545F4914F6CDD1Dull + uint64_t(t) * 1299709 + 5);
          double a = 0, a2 = 0;
          std::vector<double> cat(r.by_category.size(), 0.0);
          for(int64_t k = t; k < eval_deals; k += nt) { const double x = gain_sample(g.deal(rng), pi2, rng, cat.empty() ? nullptr : cat.data()); a += x; a2 += x * x; }
          std::lock_guard<std::mutex> lock(m);
          s += a; s2 += a2;
          for(size_t c = 0; c < cat.size(); c++) r.by_category[c] += cat[c] / double(eval_deals);
        });
        r.gain = s / double(eval_deals);
        r.gain_error = std::sqrt(std::max(0.0, s2 / double(eval_deals) - r.gain * r.gain) / double(eval_deals));
        return r;
      }

    private:
      static void atomic_add(std::atomic<double> & x, double v) {
        double old = x.load(std::memory_order_relaxed);
        while(not x.compare_exchange_weak(old, old + v, std::memory_order_relaxed)) {}
      }
      // One sample of V(pi) - V(sigma) (see round)
      double gain_sample(State s, const Policy & pi, std::mt19937_64 & rng, double * cat = nullptr) const {
        detail::ActionBuffer<double> sp_buffer(A), ss_buffer(A), q_buffer(A);
        double * sp=sp_buffer.data(), * ss=ss_buffer.data(), * q=q_buffer.data();
        double total = 0;
        while(not g.is_terminal(s)) {
          const int pl = g.current_player(s), na = g.num_actions(s);
          if(pl == br) {
            pi(s, na, sp);
            sig(s, na, ss);
            bool differs = false;
            for(int a = 0; a < na; a++) differs = differs or std::fabs(sp[a] - ss[a]) > 1e-12;
            if(differs) {
              const uint64_t local = rng();
              for(int a = 0; a < na; a++) {
                if(sp[a] == ss[a]) { q[a] = 0; continue; }
                State c = s;
                g.apply(c, a);
                std::mt19937_64 r(local);
                const double u = SP::playout(g, c, sig, sig, r);
                q[a] = br == 0 ? u : -u;
              }
              double term = 0;
              for(int a = 0; a < na; a++) term += (sp[a] - ss[a]) * q[a];
              total += term;
              if(cat and category) cat[category(s, int(std::max_element(sp, sp + na) - sp))] += term;
            }
            g.apply(s, SP::sample(sp, na, SP::uniform(rng)));
          } else {
            sig(s, na, ss);
            g.apply(s, SP::sample(ss, na, SP::uniform(rng)));
          }
        }
        return total;
      }

      // Plays one deal with pi / sigma; at the responder's decisions, rolls out every action
      void sample_deal(State s, const Policy & pi, std::mt19937_64 & rng) {
        detail::ActionBuffer<double> st_buffer(A), v_buffer(A);
        double * st=st_buffer.data(), * v=v_buffer.data();
        const Policy & p0 = br == 0 ? pi : sig;
        const Policy & p1 = br == 1 ? pi : sig;
        while(not g.is_terminal(s)) {
          const int pl = g.current_player(s), na = g.num_actions(s);
          (pl == 0 ? p0 : p1)(s, na, st);
          if(pl == br) {
            const uint64_t local = rng();
            double base = 0;
            for(int a = 0; a < na; a++) {
              State c = s;
              g.apply(c, a);
              std::mt19937_64 r(local);
              const double u = SP::playout(g, c, p0, p1, r);
              v[a] = br == 0 ? u : -u;
              base += st[a] * v[a];
            }
            const size_t I = info(s);
            count[I].fetch_add(1, std::memory_order_relaxed);
            for(int a = 0; a < na; a++) { const double d = v[a] - base; atomic_add(sum[I * A + a], d); atomic_add(sum2[I * A + a], d * d); }
          }
          g.apply(s, SP::sample(st, na, SP::uniform(rng)));
        }
      }

      const GAME & g;
      int br;
      Policy sig;
      Infoset info;
      size_t N;
      int A;
      std::vector<int8_t> dev;
      std::vector<std::atomic<double>> sum, sum2;
      std::vector<std::atomic<int64_t>> count;
  };
}

#endif
