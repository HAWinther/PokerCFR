#ifndef CFR_HEADER
#define CFR_HEADER

//=====================================================================================
// A generic CFR solver for two-player zero-sum games with private hands.
//
// The game is described by a PUBLIC tree (betting actions and public chance events, e.g. upcards) plus,
// for each player, a list of PRIVATE hands (e.g. hole cards). The solver works on vectors over the
// private hands ("range-vector CFR", as poker solvers do): one pass over the public tree updates the
// strategies of all hands at once, without sampling.
//
// A game implements CFR::Game:
//   - tree():            the public tree (decision, chance and terminal nodes); the root is node 0
//   - num_hands(p):      the number of private hands of player p
//   - terminal_values(): the counterfactual values of player p's hands at a terminal node, given the
//                        opponent's reach probabilities (the opponent's strategy only). They must include
//                        ALL chance probabilities: the deal of the hands, card removal between the two
//                        players' hands and any public chance events on the path. Chance nodes in the
//                        tree are therefore summed over without weights.
//   - num_buckets()/buckets(): optional card abstraction: hands in the same bucket at a decision node
//                        share one strategy (default: every hand is its own information set).
//
// The algorithm is CFR+ (regret matching+, alternating updates, linearly weighted average strategy),
// which converges much faster than vanilla CFR in practice. Exploitability is computed exactly with a
// best response on the same public tree.
//=====================================================================================

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace CFR {

  struct Node {
    enum Type : uint8_t { TERMINAL, CHANCE, DECISION };
    Type type = TERMINAL;
    int player = -1;                     // DECISION: the player to act (0 or 1)
    std::vector<int> children;           // DECISION: one per action; CHANCE: one per outcome
    std::vector<std::string> labels;     // action names (DECISION) or outcome names (CHANCE)
    int terminal = -1;                   // TERMINAL: the game's id for terminal_values
    std::string history;                 // human-readable path, e.g. "up 2 vs K | bring-in, complete"
  };

  class Game {
    public:
      virtual ~Game() = default;
      virtual std::string name() const = 0;
      virtual const std::vector<Node> & tree() const = 0;
      virtual int num_hands(int player) const = 0;
      virtual std::string hand_name(int player, int hand) const = 0;
      virtual void terminal_values(int terminal, int player, const double * opp_reach, double * values) const = 0;
      // Card abstraction (optional)
      virtual int num_buckets(int node) const { return num_hands(tree()[node].player); }
      virtual const int * buckets(int /*node*/) const { return nullptr; }   // nullptr = identity
  };

  class Solver {
    public:
      explicit Solver(const Game & game) : g(game) {
        const auto & t = g.tree();
        offset.assign(t.size(), 0);
        size_t total = 0;
        for(size_t n = 0; n < t.size(); n++) {
          if(t[n].type != Node::DECISION) continue;
          if(t[n].player < 0 or t[n].player > 1 or t[n].children.empty()) throw std::runtime_error("CFR: bad decision node " + std::to_string(n));
          offset[n] = total;
          total += size_t(g.num_buckets(int(n))) * t[n].children.size();
        }
        regret.assign(total, 0.0);
        strategy_sum.assign(total, 0.0);
      }

      int iterations() const { return iteration; }

      // Runs n CFR+ iterations (each updates both players). Root chance children are processed in parallel.
      void iterate(int n, int threads = 0) {
        for(int k = 0; k < n; k++) {
          iteration++;
          for(int player = 0; player < 2; player++) {
            std::vector<double> reach_p(g.num_hands(player), 1.0), reach_o(g.num_hands(1 - player), 1.0);
            run_root(threads, [&](int node, std::vector<double> & out) {
              cfr(node, player, reach_p, reach_o, out);
            }, g.num_hands(player));
          }
        }
      }

      // The current strategy (from the regrets) or the average strategy (the solution) at a decision node
      std::vector<double> current_strategy(int node, int bucket) const {
        const int na = int(g.tree()[node].children.size());
        std::vector<double> s(na);
        regret_matching(&regret[offset[node] + size_t(bucket) * na], na, s.data());
        return s;
      }
      std::vector<double> average_strategy(int node, int bucket) const {
        const int na = int(g.tree()[node].children.size());
        const double * sum = &strategy_sum[offset[node] + size_t(bucket) * na];
        double total = 0;
        for(int a = 0; a < na; a++) total += sum[a];
        std::vector<double> s(na, 1.0 / na);
        if(total > 0) for(int a = 0; a < na; a++) s[a] = sum[a] / total;
        return s;
      }
      int bucket_of(int node, int hand) const {
        const int * b = g.buckets(node);
        return b ? b[hand] : hand;
      }

      // Exploitability of the average strategy
      struct Exploitability {
        double best_response[2] = {0, 0};   // value of a best response for each player against the other's average strategy
        double value = 0;                   // value of the average strategies for player 0
        double exploitability = 0;          // (best_response[0] + best_response[1]) / 2, >= 0, 0 at a Nash equilibrium
      };
      Exploitability exploitability(int threads = 0) const {
        Exploitability e;
        for(int player = 0; player < 2; player++) {
          std::vector<double> reach_o(g.num_hands(1 - player), 1.0);
          std::vector<double> v = run_root_const(threads, [&](int node, std::vector<double> & out) {
            best_response(node, player, reach_o, out);
          }, g.num_hands(player));
          for(double x : v) e.best_response[player] += x;
        }
        std::vector<double> r0(g.num_hands(0), 1.0), r1(g.num_hands(1), 1.0);
        std::vector<double> v = run_root_const(threads, [&](int node, std::vector<double> & out) {
          evaluate(node, r0, r1, out);
        }, g.num_hands(0));
        for(double x : v) e.value += x;
        e.exploitability = (e.best_response[0] + e.best_response[1]) / 2;
        return e;
      }

      //=====================================================================================
      // Save / load the average strategy (and the regrets, so that solving can continue)
      //=====================================================================================
      void save(const std::string & path) const {
        std::ofstream out(path, std::ios::binary);
        if(not out) throw std::runtime_error("Cannot write " + path);
        const std::string header = "PokerLibrary CFR v1\n" + g.name() + "\n";
        const uint64_t hsize = header.size(), n = regret.size();
        out.write(reinterpret_cast<const char *>(&hsize), sizeof hsize);
        out.write(header.data(), std::streamsize(hsize));
        out.write(reinterpret_cast<const char *>(&iteration), sizeof iteration);
        out.write(reinterpret_cast<const char *>(&n), sizeof n);
        out.write(reinterpret_cast<const char *>(regret.data()), std::streamsize(n * sizeof(double)));
        out.write(reinterpret_cast<const char *>(strategy_sum.data()), std::streamsize(n * sizeof(double)));
      }
      void load(const std::string & path) {
        std::ifstream in(path, std::ios::binary);
        if(not in) throw std::runtime_error("Cannot read " + path);
        uint64_t hsize = 0, n = 0;
        in.read(reinterpret_cast<char *>(&hsize), sizeof hsize);
        if(hsize > 100000) throw std::runtime_error(path + " is not a CFR strategy file");
        std::string header(hsize, ' ');
        in.read(header.data(), std::streamsize(hsize));
        const std::string expected = "PokerLibrary CFR v1\n" + g.name() + "\n";
        if(header != expected)
          throw std::runtime_error(path + " was saved for another game:\n  " + header + "expected:\n  " + expected);
        in.read(reinterpret_cast<char *>(&iteration), sizeof iteration);
        in.read(reinterpret_cast<char *>(&n), sizeof n);
        if(n != regret.size()) throw std::runtime_error(path + ": the strategy does not match the game tree");
        in.read(reinterpret_cast<char *>(regret.data()), std::streamsize(n * sizeof(double)));
        in.read(reinterpret_cast<char *>(strategy_sum.data()), std::streamsize(n * sizeof(double)));
        if(not in) throw std::runtime_error(path + ": file is truncated");
      }

    private:
      const Game & g;
      std::vector<size_t> offset;
      std::vector<double> regret, strategy_sum;
      int iteration = 0;

      static void regret_matching(const double * r, int na, double * s) {
        double total = 0;
        for(int a = 0; a < na; a++) total += std::max(r[a], 0.0);
        for(int a = 0; a < na; a++) s[a] = total > 0 ? std::max(r[a], 0.0) / total : 1.0 / na;
      }

      // The strategies of all buckets at a node: s[bucket * na + a]
      void node_strategy(int node, bool average, std::vector<double> & s) const {
        const int na = int(g.tree()[node].children.size()), nb = g.num_buckets(node);
        s.resize(size_t(nb) * na);
        for(int b = 0; b < nb; b++) {
          if(average) {
            auto avg = average_strategy(node, b);
            std::copy(avg.begin(), avg.end(), s.begin() + size_t(b) * na);
          } else {
            regret_matching(&regret[offset[node] + size_t(b) * na], na, &s[size_t(b) * na]);
          }
        }
      }

      // Runs f on the root (or, if the root is a chance node, on its children in parallel) and sums the values
      template<class F>
      void run_root(int threads, F && f, int nvalues) {
        std::vector<double> dummy;
        run_root_impl(threads, f, nvalues, dummy);
      }
      template<class F>
      std::vector<double> run_root_const(int threads, F && f, int nvalues) const {
        std::vector<double> result;
        const_cast<Solver *>(this)->run_root_impl(threads, f, nvalues, result);
        return result;
      }
      template<class F>
      void run_root_impl(int threads, F & f, int nvalues, std::vector<double> & result) {
        const auto & t = g.tree();
        result.assign(nvalues, 0.0);
        if(t[0].type != Node::CHANCE) { f(0, result); return; }
        const auto & children = t[0].children;
        int nthreads = threads > 0 ? threads : int(std::max(1u, std::thread::hardware_concurrency()));
        nthreads = std::min<int>(nthreads, int(children.size()));
        std::vector<std::vector<double>> partial(nthreads, std::vector<double>(nvalues, 0.0));
        std::vector<std::exception_ptr> errors(nthreads);
        auto work = [&](int th) {
          try {
            std::vector<double> v;
            for(size_t c = th; c < children.size(); c += nthreads) {
              f(children[c], v);
              for(int h = 0; h < nvalues; h++) partial[th][h] += v[h];
            }
          } catch(...) { errors[th] = std::current_exception(); }
        };
        std::vector<std::thread> pool;
        for(int th = 1; th < nthreads; th++) pool.emplace_back(work, th);
        work(0);
        for(auto & th : pool) th.join();
        for(auto & e : errors) if(e) std::rethrow_exception(e);
        for(auto & p : partial) for(int h = 0; h < nvalues; h++) result[h] += p[h];
      }

      // CFR+ traversal updating `player`; returns the counterfactual values of player's hands
      void cfr(int node, int player, const std::vector<double> & reach_p, const std::vector<double> & reach_o, std::vector<double> & values) {
        const Node & n = g.tree()[node];
        const int nh = g.num_hands(player);
        values.assign(nh, 0.0);
        if(n.type == Node::TERMINAL) { g.terminal_values(n.terminal, player, reach_o.data(), values.data()); return; }
        std::vector<double> v;
        if(n.type == Node::CHANCE) {
          for(int c : n.children) { cfr(c, player, reach_p, reach_o, v); for(int h = 0; h < nh; h++) values[h] += v[h]; }
          return;
        }
        const int na = int(n.children.size());
        std::vector<double> s;
        node_strategy(node, false, s);
        const int * bucket = g.buckets(node);
        if(n.player == player) {
          std::vector<std::vector<double>> va(na);
          std::vector<double> child_reach(nh);
          for(int a = 0; a < na; a++) {
            for(int h = 0; h < nh; h++) child_reach[h] = reach_p[h] * s[size_t(bucket ? bucket[h] : h) * na + a];
            cfr(n.children[a], player, child_reach, reach_o, va[a]);
            for(int h = 0; h < nh; h++) values[h] += s[size_t(bucket ? bucket[h] : h) * na + a] * va[a][h];
          }
          // Regret and average-strategy updates (CFR+: regrets floored at 0, average weighted by the iteration)
          double * R = &regret[offset[node]];
          double * S = &strategy_sum[offset[node]];
          for(int h = 0; h < nh; h++) {
            const size_t b = size_t(bucket ? bucket[h] : h) * na;
            for(int a = 0; a < na; a++) {
              R[b + a] += va[a][h] - values[h];
              S[b + a] += double(iteration) * reach_p[h] * s[b + a];
            }
          }
          for(size_t i = 0; i < size_t(g.num_buckets(node)) * na; i++) R[i] = std::max(R[i], 0.0);
        } else {
          const int no = g.num_hands(1 - player);
          std::vector<double> child_reach(no);
          for(int a = 0; a < na; a++) {
            for(int h = 0; h < no; h++) child_reach[h] = reach_o[h] * s[size_t(bucket ? bucket[h] : h) * na + a];
            cfr(n.children[a], player, reach_p, child_reach, v);
            for(int h = 0; h < nh; h++) values[h] += v[h];
          }
        }
      }

      // Best response of `player` against the opponent's average strategy
      void best_response(int node, int player, const std::vector<double> & reach_o, std::vector<double> & values) const {
        const Node & n = g.tree()[node];
        const int nh = g.num_hands(player);
        values.assign(nh, 0.0);
        if(n.type == Node::TERMINAL) { g.terminal_values(n.terminal, player, reach_o.data(), values.data()); return; }
        std::vector<double> v;
        if(n.type == Node::CHANCE) {
          for(int c : n.children) { best_response(c, player, reach_o, v); for(int h = 0; h < nh; h++) values[h] += v[h]; }
          return;
        }
        const int na = int(n.children.size());
        const int * bucket = g.buckets(node);
        if(n.player == player) {
          std::vector<std::vector<double>> va(na);
          for(int a = 0; a < na; a++) best_response(n.children[a], player, reach_o, va[a]);
          // The best action per bucket (information set)
          const int nb = g.num_buckets(node);
          std::vector<double> total(size_t(nb) * na, 0.0);
          for(int h = 0; h < nh; h++) for(int a = 0; a < na; a++) total[size_t(bucket ? bucket[h] : h) * na + a] += va[a][h];
          std::vector<int> best(nb, 0);
          for(int b = 0; b < nb; b++)
            for(int a = 1; a < na; a++) if(total[size_t(b) * na + a] > total[size_t(b) * na + best[b]]) best[b] = a;
          for(int h = 0; h < nh; h++) values[h] = va[best[bucket ? bucket[h] : h]][h];
        } else {
          std::vector<double> s;
          node_strategy(node, true, s);
          const int no = g.num_hands(1 - player);
          std::vector<double> child_reach(no);
          for(int a = 0; a < na; a++) {
            for(int h = 0; h < no; h++) child_reach[h] = reach_o[h] * s[size_t(bucket ? bucket[h] : h) * na + a];
            best_response(n.children[a], player, child_reach, v);
            for(int h = 0; h < nh; h++) values[h] += v[h];
          }
        }
      }

      // Value for player 0's hands when both play their average strategies
      void evaluate(int node, const std::vector<double> & reach0, const std::vector<double> & reach1, std::vector<double> & values) const {
        const Node & n = g.tree()[node];
        const int nh = g.num_hands(0);
        values.assign(nh, 0.0);
        if(n.type == Node::TERMINAL) {
          g.terminal_values(n.terminal, 0, reach1.data(), values.data());
          for(int h = 0; h < nh; h++) values[h] *= reach0[h];
          return;
        }
        std::vector<double> v;
        if(n.type == Node::CHANCE) {
          for(int c : n.children) { evaluate(c, reach0, reach1, v); for(int h = 0; h < nh; h++) values[h] += v[h]; }
          return;
        }
        const int na = int(n.children.size());
        const int * bucket = g.buckets(node);
        std::vector<double> s;
        node_strategy(node, true, s);
        for(int a = 0; a < na; a++) {
          std::vector<double> r0 = reach0, r1 = reach1;
          auto & r = n.player == 0 ? r0 : r1;
          for(size_t h = 0; h < r.size(); h++) r[h] *= s[size_t(bucket ? bucket[h] : int(h)) * na + a];
          evaluate(n.children[a], r0, r1, v);
          for(int h = 0; h < nh; h++) values[h] += v[h];
        }
      }
  };
}

#endif
