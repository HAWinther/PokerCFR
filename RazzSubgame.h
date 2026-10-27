#ifndef RAZZSUBGAME_HEADER
#define RAZZSUBGAME_HEADER

//=====================================================================================
// Solving seventh street on the fly, with exact cards (subgame solving, as in Libratus / Pluribus).
//
// When a hand reaches seventh street, everything that matters is public except each player's three hidden
// cards. Given both players' RANGES (how likely each set of hidden cards is, from the blueprint strategy's
// actions on 3rd to 6th street, see RazzFullGame) the remaining betting is a small game:
//   - the betting tree of one big-bet street (about 10 decision points),
//   - for each player, the hidden-card sets still possible (up to 455 sets of 3 ranks),
//   - exact showdowns, and exact card removal between the two players' hidden cards.
// It is solved with vector CFR+ (all hands at once). Without abstraction the solution is the equilibrium of the
// subgame for those ranges; the blueprint's seventh-street strategy can be measured in the same subgame.
//
// The ranges are taken as given ("unsafe" subgame solving): if the opponent's earlier play differs from the
// blueprint, the range is misjudged. On the last street this is the usual, practical choice.
//=====================================================================================

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <stdexcept>
#include <vector>

#include "Evaluator.h"
#include "RazzCFR.h"
#include "RazzFullMCCFR.h"

namespace RAZZ {

  class SeventhStreetSubgame {
    public:
      // The public situation at the start of seventh street
      struct Spot {
        std::array<std::array<int, 4>, 2> ups;   // each player's four upcards (ranks)
        double contribution = 0;                 // each player's contribution so far (equal: the street starts)
        int first = 0;                           // who acts first
      };
      struct Hand { std::array<int, 3> r; std::array<int, NRANKS> count{}; double weight = 0; uint32_t low = 0; };
      struct TreeNode {
        int actor = -1, graph_node = -1;        // actor -1: terminal
        int folder = -1;                         // terminal: the player who folded, or -1 for a showdown
        double c[2] = {0, 0};
        std::string actions;
        std::vector<int> child;
      };

      // pair_likelihood[p][k]: how likely player p's two down cards are the k-th pair (a <= b, the usual order),
      // given p's actions so far (e.g. the product of the blueprint probabilities of those actions)
      SeventhStreetSubgame(const RazzFullParams & params, const StreetGraph & later, const Spot & spot,
                           const std::array<std::vector<double>, 2> & pair_likelihood, double min_weight = 1e-9)
        : P(params), G(later), S(spot) {
        std::array<int, NRANKS> visible{};
        for(int p = 0; p < 2; p++) for(int r : S.ups[p]) visible[r]++;
        for(int r = 0; r < NRANKS; r++) avail[r] = 4 - visible[r];
        int k = 0;
        for(int a = 0; a < NRANKS; a++) for(int b = a; b < NRANKS; b++) pair_index[a][b] = pair_index[b][a] = k++;
        const auto & H = EVALUATORS::GetRankCountHash();
        const auto & low7 = SevenCardLowTable();
        for(int p = 0; p < 2; p++) {
          double total = 0;
          for(int a = 0; a < NRANKS; a++) for(int b = a; b < NRANKS; b++) for(int c = b; c < NRANKS; c++) {
            Hand h;
            h.r = {a, b, c};
            for(int x : h.r) h.count[x]++;
            bool possible = true;
            for(int r = 0; r < NRANKS; r++) possible = possible and h.count[r] <= avail[r];
            if(not possible) continue;
            // the three cards can be (down, down | seventh) in three ways
            const double l = (pair_likelihood[p][pair_index[a][b]] + pair_likelihood[p][pair_index[a][c]] + pair_likelihood[p][pair_index[b][c]]) / 3;
            h.weight = l * ways(avail, h.count);
            if(h.weight <= 0) continue;
            std::array<uint8_t, NRANKS> all{};
            for(int x : h.r) all[x]++;
            for(int x : S.ups[p]) all[x]++;
            h.low = low7[H.hash(all, 7)];
            hands[p].push_back(h);
            total += h.weight;
          }
          // drop hands that are practically impossible
          std::vector<Hand> kept;
          for(auto & h : hands[p]) if(h.weight >= min_weight * total) kept.push_back(h);
          hands[p] = kept;
          if(hands[p].empty()) throw std::runtime_error("SeventhStreetSubgame: empty range");
        }
        // Joint weights with card removal between the players, normalised to 1; showdown signs (for player 0)
        const size_t n0 = hands[0].size(), n1 = hands[1].size();
        J.assign(n0 * n1, 0.0);
        Sg.assign(n0 * n1, 0.0);
        double total = 0;
        for(size_t i = 0; i < n0; i++) for(size_t j = 0; j < n1; j++) {
          std::array<int, NRANKS> left = avail;
          for(int r = 0; r < NRANKS; r++) left[r] -= hands[0][i].count[r];
          bool ok = true;
          for(int r = 0; r < NRANKS; r++) ok = ok and hands[1][j].count[r] <= left[r];
          if(not ok) continue;
          // P(hands) is proportional to likelihood x number of card combinations; ways() of each player alone is
          // inside .weight, so multiply by the conditional ways of player 1 given player 0's cards
          const double w = hands[0][i].weight * hands[1][j].weight / ways(avail, hands[1][j].count) * ways(left, hands[1][j].count);
          J[i * n1 + j] = w;
          total += w;
        }
        for(auto & x : J) x /= total;
        for(size_t i = 0; i < n0; i++) for(size_t j = 0; j < n1; j++) {
          const uint32_t a = hands[0][i].low, b = hands[1][j].low;
          Sg[i * n1 + j] = J[i * n1 + j] * (a < b ? 1.0 : a > b ? -1.0 : 0.0);
        }
        build(0, S.contribution, S.contribution);
        regret.resize(tree.size());
        sum.resize(tree.size());
        for(size_t t = 0; t < tree.size(); t++) if(tree[t].actor >= 0) {
          const size_t n = hands[tree[t].actor].size() * tree[t].actions.size();
          regret[t].assign(n, 0.0);
          sum[t].assign(n, 0.0);
        }
      }

      const std::vector<Hand> & range(int p) const { return hands[p]; }
      const std::vector<TreeNode> & nodes() const { return tree; }
      int hand_index(int p, std::array<int, 3> r) const {
        std::sort(r.begin(), r.end());
        for(size_t k = 0; k < hands[p].size(); k++) if(hands[p][k].r == r) return int(k);
        return -1;
      }

      // CFR+ (alternating updates, linear averaging)
      // Discounted CFR (alpha 1.5, beta 0, gamma 2; Brown & Sandholm 2019) instead of CFR+: converges faster here
      bool dcfr = true;

      void solve(int iterations) {
        for(int it = 1; it <= iterations; it++, ++done) {
          for(int p = 0; p < 2; p++) {
            std::vector<double> mine(hands[p].size(), 1.0), theirs(hands[1 - p].size(), 1.0);
            cfr(0, p, mine, theirs, double(done + 1));
          }
          if(dcfr) discount(double(done + 1));
        }
      }
      int iterations() const { return done; }

      // A strategy: probs(player, tree node, hand index, out)
      using Strategy = std::function<void(int, int, int, double *)>;
      Strategy average() const {
        return [this](int p, int t, int h, double * out) {
          const int na = int(tree[t].actions.size());
          double tot = 0;
          for(int a = 0; a < na; a++) tot += sum[t][size_t(h) * na + a];
          for(int a = 0; a < na; a++) out[a] = tot > 0 ? sum[t][size_t(h) * na + a] / tot : 1.0 / na;
          (void)p;
        };
      }

      // Value for player 0 when both play `s`, and what a best response gains against `s` (average of the two
      // players), both in small bets per hand reaching seventh street
      struct Result { double value = 0, exploitability = 0; };
      Result evaluate(const Strategy & s) const {
        Result r;
        r.value = value0(0, s, std::vector<double>(hands[0].size(), 1.0), std::vector<double>(hands[1].size(), 1.0));
        const double br0 = best_response(0, s), br1 = best_response(1, s);   // values for the responder
        r.exploitability = 0.5 * ((br0 - r.value) + (br1 + r.value));
        return r;
      }

    private:
      static double choose(int n, int k) { if(k < 0 or k > n) return 0; double r = 1; for(int i = 0; i < k; i++) r = r * (n - i) / (i + 1); return r; }
      static double ways(const std::array<int, NRANKS> & avail, const std::array<int, NRANKS> & count) {
        double w = 1;
        for(int r = 0; r < NRANKS; r++) w *= choose(avail[r], count[r]);
        return w;
      }

      int build(int gnode, double c0, double c1) {
        const int id = int(tree.size());
        tree.push_back({});
        const auto & n = G.nodes[size_t(gnode)];
        TreeNode t;
        t.graph_node = gnode;
        t.actor = n.actor == 0 ? S.first : 1 - S.first;
        t.c[0] = c0; t.c[1] = c1;
        t.actions = n.actions;
        for(size_t a = 0; a < n.actions.size(); a++) {
          const char ch = n.actions[a];
          double c[2] = {c0, c1};
          const double top = std::max(c0, c1);
          if(ch == 'f') { t.child.push_back(terminal(t.actor, c0, c1)); continue; }
          if(ch == 'b' or ch == 'r') c[t.actor] = top + P.big_bet;
          if(ch == 'c') c[t.actor] = top;
          if(n.next[a] >= 0) t.child.push_back(build(n.next[a], c[0], c[1]));
          else t.child.push_back(terminal(-1, c[0], c[1]));
        }
        tree[size_t(id)] = t;
        return id;
      }
      int terminal(int folder, double c0, double c1) {
        TreeNode t;
        t.folder = folder; t.c[0] = c0; t.c[1] = c1;
        tree.push_back(t);
        return int(tree.size()) - 1;
      }

      // out[i] = sum_j M(i, j) * v[j] for player p's hands i (M stored as [player 0 hand][player 1 hand])
      void matvec(int p, const std::vector<double> & M, const std::vector<double> & v, std::vector<double> & out) const {
        const size_t n0 = hands[0].size(), n1 = hands[1].size();
        if(p == 0) { out.assign(n0, 0.0); for(size_t i = 0; i < n0; i++) { double s = 0; const double * row = &M[i * n1]; for(size_t j = 0; j < n1; j++) s += row[j] * v[j]; out[i] = s; } }
        else { out.assign(n1, 0.0); for(size_t i = 0; i < n0; i++) { const double x = v[i]; if(x == 0) continue; const double * row = &M[i * n1]; for(size_t j = 0; j < n1; j++) out[j] += row[j] * x; } }
      }
      // Counterfactual values of player p's hands at a terminal, given the opponent's reach
      void terminal_values(int t, int p, const std::vector<double> & theirs, std::vector<double> & out) const {
        const auto & n = tree[size_t(t)];
        if(n.folder >= 0) {
          matvec(p, J, theirs, out);
          const double u = n.folder == p ? -n.c[p] : n.c[1 - p];
          for(auto & x : out) x *= u;
        } else {
          matvec(p, Sg, theirs, out);          // +1 where player 0 wins
          const double u = (p == 0 ? 1.0 : -1.0) * n.c[0];   // contributions are equal at a showdown
          for(auto & x : out) x *= u;
        }
      }
      void discount(double t) {
        const double pos = std::pow(t, 1.5) / (std::pow(t, 1.5) + 1);
        for(auto & R : regret) for(auto & r : R) r *= r > 0 ? pos : 0.5;
      }
      void strategy_now(int t, int h, double * out) const {
        const auto & n = tree[size_t(t)];
        const int na = int(n.actions.size());
        double tot = 0;
        for(int a = 0; a < na; a++) tot += std::max(0.0, regret[size_t(t)][size_t(h) * na + a]);
        for(int a = 0; a < na; a++) out[a] = tot > 0 ? std::max(0.0, regret[size_t(t)][size_t(h) * na + a]) / tot : 1.0 / na;
      }
      std::vector<double> cfr(int t, int p, const std::vector<double> & mine, const std::vector<double> & theirs, double weight) {
        const auto & n = tree[size_t(t)];
        std::vector<double> v;
        if(n.actor < 0) { terminal_values(t, p, theirs, v); return v; }
        const int na = int(n.actions.size()), a_pl = n.actor;
        const size_t nh = hands[a_pl].size();
        std::vector<double> sigma(nh * na);
        for(size_t h = 0; h < nh; h++) strategy_now(t, int(h), &sigma[h * na]);
        if(a_pl == p) {
          std::vector<std::vector<double>> cv(na);
          v.assign(nh, 0.0);
          for(int a = 0; a < na; a++) {
            std::vector<double> m2(nh);
            for(size_t h = 0; h < nh; h++) m2[h] = mine[h] * sigma[h * na + a];
            cv[a] = cfr(n.child[a], p, m2, theirs, weight);
            for(size_t h = 0; h < nh; h++) v[h] += sigma[h * na + a] * cv[a][h];
          }
          for(size_t h = 0; h < nh; h++) for(int a = 0; a < na; a++) {
            auto & r = regret[size_t(t)][h * na + a];
            r = dcfr ? r + cv[a][h] - v[h] : std::max(0.0, r + cv[a][h] - v[h]);
            sum[size_t(t)][h * na + a] += (dcfr ? weight * weight : weight) * mine[h] * sigma[h * na + a];
          }
          return v;
        }
        v.assign(hands[p].size(), 0.0);
        for(int a = 0; a < na; a++) {
          std::vector<double> t2(nh);
          for(size_t h = 0; h < nh; h++) t2[h] = theirs[h] * sigma[h * na + a];
          const auto cv = cfr(n.child[a], p, mine, t2, weight);
          for(size_t h = 0; h < v.size(); h++) v[h] += cv[h];
        }
        return v;
      }
      // Expected value for player 0 when both follow s
      double value0(int t, const Strategy & s, const std::vector<double> & r0, const std::vector<double> & r1) const {
        const auto & n = tree[size_t(t)];
        if(n.actor < 0) {
          std::vector<double> v;
          terminal_values(t, 0, r1, v);
          double x = 0;
          for(size_t h = 0; h < v.size(); h++) x += r0[h] * v[h];
          return x;
        }
        const int na = int(n.actions.size()), a_pl = n.actor;
        double total = 0, st[8];
        for(int a = 0; a < na; a++) {
          auto q0 = r0, q1 = r1;
          auto & q = a_pl == 0 ? q0 : q1;
          for(size_t h = 0; h < q.size(); h++) { s(a_pl, t, int(h), st); q[h] *= st[a]; }
          total += value0(n.child[a], s, q0, q1);
        }
        return total;
      }
      // Best-response value for player p (from p's point of view) against s
      double best_response(int p, const Strategy & s) const {
        const auto v = br(0, p, s, std::vector<double>(hands[1 - p].size(), 1.0));
        double x = 0;
        for(double y : v) x += y;
        return x;
      }
      std::vector<double> br(int t, int p, const Strategy & s, const std::vector<double> & theirs) const {
        const auto & n = tree[size_t(t)];
        std::vector<double> v;
        if(n.actor < 0) { terminal_values(t, p, theirs, v); return v; }
        const int na = int(n.actions.size()), a_pl = n.actor;
        if(a_pl == p) {
          v.assign(hands[p].size(), -1e300);
          for(int a = 0; a < na; a++) {
            const auto cv = br(n.child[a], p, s, theirs);
            for(size_t h = 0; h < v.size(); h++) v[h] = std::max(v[h], cv[h]);
          }
          return v;
        }
        v.assign(hands[p].size(), 0.0);
        double st[8];
        for(int a = 0; a < na; a++) {
          auto t2 = theirs;
          for(size_t h = 0; h < t2.size(); h++) { s(a_pl, t, int(h), st); t2[h] *= st[a]; }
          const auto cv = br(n.child[a], p, s, t2);
          for(size_t h = 0; h < v.size(); h++) v[h] += cv[h];
        }
        return v;
      }

      RazzFullParams P;
      const StreetGraph & G;
      Spot S;
      std::array<int, NRANKS> avail{};
      int pair_index[NRANKS][NRANKS];
      std::array<std::vector<Hand>, 2> hands;
      std::vector<double> J, Sg;
      std::vector<TreeNode> tree;
      std::vector<std::vector<double>> regret, sum;
      int done = 0;
  };
}

#endif
