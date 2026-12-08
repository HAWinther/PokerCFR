#ifndef RAZZRESOLVE_HEADER
#define RAZZRESOLVE_HEADER

//=====================================================================================
// Playing heads-up razz with the later streets solved on the fly (as the browser pages do, plus fifth street):
// third and fourth street from the blueprint; at the start of fifth street both players' ranges come from the
// blueprint (Bayes on their actions) and fifth street is solved with FifthStreetSubgame (RazzSubgame5.h); at the
// start of sixth street the ranges are updated with the fifth-street play and sixth plus seventh street are
// solved with SixthStreetSubgame (RazzSubgame6.h).
//
//   Resolver r(game, blueprint);            // r.from_street = 5 (default), 6, or 8 (the blueprint only)
//   per hand: r.reset(); then before every decision r.strategy(s) (starts the solves when a street begins),
//   and after every action r.record(state before, action)
//=====================================================================================

#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "MCCFR.h"
#include "RazzFullMCCFR.h"
#include "RazzSubgame5.h"
#include "RazzSubgame6.h"

namespace RAZZ {

  class Resolver {
    public:
      using Game = RazzFullGame;
      int from_street = 5;          // 5: solve from fifth street; 6: from sixth street; 8: never
      int iterations5 = 100, iterations6 = 120;
      int threads = int(std::max(1u, std::thread::hardware_concurrency()));
      double floor = 1e-6;          // smallest action probability when updating a range (as the pages)
      double last_solve_seconds = 0;
      std::string last_solve;       // "" or a short description of the last solve

      Resolver(const Game & g, const MCCFR::Solver<Game> & blueprint) : G(g), B(blueprint), later(StreetGraph::Build(false, g.params().cap)) {}

      void reset() { decisions.clear(); fifth.reset(); sixth.reset(); started = 0; last_solve.clear(); }

      void record(const Game::State & before, int action) { decisions.push_back({before, action}); }

      // The action probabilities for the player to act at s
      std::vector<double> strategy(const Game::State & s) {
        const int na = G.num_actions(s), pl = G.current_player(s);
        if(s.street >= 5 and s.street > started) start(s);
        std::vector<double> out(size_t(na), 0.0);
        if(s.street == 5 and fifth) {
          fifth->strategy5(fifth->node5(line(s, 5)), pair_of(s, pl), out.data());
          return out;
        }
        if(s.street >= 6 and sixth) {
          const int t = node6(s);
          const int h = s.street == 6 ? index6(s, pl) : index7(s, pl);
          if(t >= 0 and h >= 0) { sixth->average()(pl, t, h, out.data()); return out; }
        }
        return B.average_strategy(G.infoset(s), na);
      }

    private:
      struct Decision { Game::State before; int action; };
      const Game & G;
      const MCCFR::Solver<Game> & B;
      StreetGraph later;
      std::vector<Decision> decisions;
      std::unique_ptr<FifthStreetSubgame> fifth;
      std::unique_ptr<SixthStreetSubgame> sixth;
      int started = 0;   // the last street whose solve was started

      static int pair_index(int a, int b) { if(a > b) std::swap(a, b); return 13 * a - a * (a - 1) / 2 + (b - a); }
      int pair_of(const Game::State & s, int pl) const { return pair_index(Game::rank(s.card[size_t(7 * pl)]), Game::rank(s.card[size_t(7 * pl + 1)])); }
      // The action characters of street `street` so far
      std::string line(const Game::State & s, int street) const {
        std::string out;
        for(const auto & d : decisions) if(d.before.street == street) out += G.action_char(d.before, d.action);
        (void)s;
        return out;
      }
      // Likelihood of each down pair of player p, from p's actions before street `before`
      std::vector<double> likelihoods(int p, int before) const {
        std::vector<double> L(91, 1.0);
        int k = 0;
        for(int a = 0; a < NRANKS; a++) for(int b = a; b < NRANKS; b++, k++) {
          double l = 1;
          std::string seq5;
          for(const auto & d : decisions) {
            if(d.before.street >= before) break;
            const bool mine = G.current_player(d.before) == p;
            if(mine) {
              double pr;
              if(d.before.street == 5 and fifth) {
                double st[3];
                fifth->strategy5(fifth->node5(seq5), k, st);
                pr = st[d.action];
              } else {
                Game::State x = d.before;
                x.card[size_t(7 * p)] = uint8_t(a);
                x.card[size_t(7 * p + 1)] = uint8_t(b + 13);
                G.update_card_keys(x);
                pr = B.average_strategy(G.infoset(x), G.num_actions(x))[size_t(d.action)];
              }
              l *= std::max(pr, floor);
            }
            if(d.before.street == 5) seq5 += G.action_char(d.before, d.action);
          }
          L[size_t(k)] = l;
        }
        return L;
      }
      void start(const Game::State & s) {
        started = s.street;
        if(s.street == 5 and from_street <= 5) {
          FifthStreetSubgame::Spot F;
          for(int p = 0; p < 2; p++) for(int k = 0; k < 3; k++) F.ups[size_t(p)][size_t(k)] = Game::rank(s.card[size_t(7 * p + 2 + k)]);
          F.contribution = s.c[0]; F.first = s.first; F.bring_in = s.bring_in;
          const auto t0 = std::chrono::steady_clock::now();
          fifth = std::make_unique<FifthStreetSubgame>(G.params(), later, F, std::array<std::vector<double>, 2>{likelihoods(0, 5), likelihoods(1, 5)});
          fifth->threads = threads;
          fifth->solve(iterations5);
          last_solve_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
          last_solve = "fifth street solved (" + std::to_string(iterations5) + " iterations)";
        }
        if(s.street == 6 and from_street <= 6) {
          SixthStreetSubgame::Spot S6;
          for(int p = 0; p < 2; p++) for(int k = 0; k < 4; k++) S6.ups[size_t(p)][size_t(k)] = Game::rank(s.card[size_t(7 * p + 2 + k)]);
          S6.contribution = s.c[0]; S6.first = s.first;
          const auto t0 = std::chrono::steady_clock::now();
          sixth = std::make_unique<SixthStreetSubgame>(G.params(), later, S6, std::array<std::vector<double>, 2>{likelihoods(0, 6), likelihoods(1, 6)}, 0.0);
          sixth->threads = threads;
          sixth->solve(iterations6);
          last_solve_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
          last_solve = "sixth and seventh street solved (" + std::to_string(iterations6) + " iterations)";
        }
      }
      // The node of the sixth-street subgame for the betting so far (-1: not found)
      int node6(const Game::State & s) const {
        const auto & tree = sixth->nodes();
        int t = 0;
        for(int st = 6; st <= s.street; st++) {
          if(st == 7) {   // the chance node after sixth street
            if(tree[size_t(t)].actor >= 0 or tree[size_t(t)].child.empty()) return -1;
            t = tree[size_t(t)].child[0];
          }
          for(char c : line(s, st)) {
            const auto & nd = tree[size_t(t)];
            const auto k = nd.actions.find(c);
            if(k == std::string::npos) return -1;
            t = nd.child[k];
          }
        }
        return tree[size_t(t)].actor == G.current_player(s) ? t : -1;
      }
      int index6(const Game::State & s, int pl) const {
        int a = Game::rank(s.card[size_t(7 * pl)]), b = Game::rank(s.card[size_t(7 * pl + 1)]);
        if(a > b) std::swap(a, b);
        const auto & r = sixth->range6(pl);
        for(size_t i = 0; i < r.size(); i++) if(r[i].a == a and r[i].b == b) return int(i);
        return -1;
      }
      int index7(const Game::State & s, int pl) const {
        const int i6 = index6(s, pl), c = Game::rank(s.card[size_t(7 * pl + 6)]);
        if(i6 < 0) return -1;
        const auto & r = sixth->range7(pl);
        for(size_t i = 0; i < r.size(); i++) if(r[i].pair == i6 and r[i].c == c) return int(i);
        return -1;
      }
  };

}

#endif
