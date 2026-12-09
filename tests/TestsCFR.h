#ifndef TESTS_CFR_HEADER
#define TESTS_CFR_HEADER

// Tests of the CFR solver: games with known solutions, and sanity checks of third-street razz

#include <cmath>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <map>
#include <random>
#include <set>
#include <string>

#include "CFR.h"
#include "CFRToyGames.h"
#include "RazzCFR.h"
#include "MCCFR.h"
#include "MCCFRToyGames.h"
#include "RazzMCCFR.h"
#include "RazzFullMCCFR.h"
#include "BestResponse.h"
#include "RazzSubgame.h"
#include "RazzSubgame6.h"
#include "RazzSubgame5.h"
#include "RazzResolve.h"

namespace TESTS {
  namespace CFRTests {

    inline void Check(bool ok, const std::string & what) {
      if(not ok) throw std::runtime_error("Test Failed: CFR: " + what);
    }

    // Structural/rules tests use coarse, in-memory fixtures. They must not depend on
    // the working directory, read production caches, or generate cache files.
    inline const RAZZ::EquityTable4v2 & FourthStreetEquityForTests() {
      static const auto table = [] {
        RAZZ::EquityTable4v2 value;
        value.compute(50, 0, false);
        return value;
      }();
      return table;
    }

    inline const RAZZ::LateEquityTable & LateStreetEquityForTests() {
      static const auto table = [] {
        RAZZ::LateEquityTable value;
        value.compute(200000, 0, 200, false);
        return value;
      }();
      return table;
    }

    inline void TestKuhn() {
      CFR::KuhnGame g;
      CFR::Solver s(g);
      s.iterate(2000, 1);
      auto e = s.exploitability(1);
      Check(std::fabs(e.value + 1.0 / 18) < 1e-3, "Kuhn value " + std::to_string(e.value) + " (expected -1/18)");
      Check(e.exploitability < 1e-3, "Kuhn exploitability " + std::to_string(e.exploitability));
      // Equilibrium family: with Q never bet first; K bets 3 times as often as J bluffs
      auto j = s.average_strategy(0, 0), q = s.average_strategy(0, 1), k = s.average_strategy(0, 2);
      Check(q[1] < 0.01 and std::fabs(k[1] - 3 * j[1]) < 0.02, "Kuhn equilibrium strategy");
    }

    inline void TestLeduc() {
      CFR::LeducGame g;
      CFR::Solver s(g);
      s.iterate(500, 1);
      auto e = s.exploitability(1);
      Check(std::fabs(e.value + 0.0856) < 2e-3, "Leduc value " + std::to_string(e.value) + " (expected about -0.0856)");
      Check(e.exploitability < 5e-3, "Leduc exploitability " + std::to_string(e.exploitability));
    }

    inline void TestRazzThirdStreet() {
      RAZZ::EquityTable3 eq;
      eq.compute(200, 0, false);   // coarse, enough for the checks below
      RAZZ::RazzParams p;
      RAZZ::ThirdStreetGame g(p, eq);
      double total = 0;
      for(int u0 = 0; u0 < 13; u0++) for(int u1 = 0; u1 < 13; u1++)
        for(int a = 0; a < g.num_hands(0); a++) for(int b = 0; b < g.num_hands(1); b++) total += g.deal_probability(u0, u1, a, b);
      Check(std::fabs(total - 1) < 1e-9, "razz deal probabilities sum to " + std::to_string(total));
      Check(std::fabs(eq(100, 100) - 0.5) < 1e-6, "identical razz hands have 50% equity");

      CFR::Solver s(g);
      s.iterate(5);
      const double early = s.exploitability().exploitability;
      s.iterate(45);
      auto e = s.exploitability();
      Check(e.exploitability < early / 5, "razz exploitability does not decrease");
      Check(e.exploitability < 0.01, "razz exploitability after 50 iterations: " + std::to_string(e.exploitability));
      Check(std::fabs(e.value) < 2 * e.exploitability + 1e-4, "razz value is not ~0 (the game is symmetric): " + std::to_string(e.value));

      // Save and load
      const std::string path = "cfr_test_strategy.cfr";
      s.save(path);
      CFR::Solver t(g);
      t.load(path);
      std::remove(path.c_str());
      Check(t.iterations() == s.iterations() and std::fabs(t.exploitability().exploitability - e.exploitability) < 1e-12, "razz save/load");
      // A file for other stakes is refused
      RAZZ::RazzParams q = p;
      q.cap = 3;
      RAZZ::ThirdStreetGame g3(q, eq);
      CFR::Solver u(g3);
      s.save(path);
      bool refused = false;
      try { u.load(path); } catch(std::runtime_error &) { refused = true; }
      std::remove(path.c_str());
      Check(refused, "a strategy for other game options was accepted");
    }

    // Exact value of two MCCFR strategies in a small game, by enumerating the deals
    template<class G>
    double ExactValue(const G & g, const typename G::State & s, const MCCFR::Solver<G> & a, const MCCFR::Solver<G> & b) {
      if(g.is_terminal(s)) return g.utility(s, 0);
      const int na = g.num_actions(s);
      const auto st = (g.current_player(s) == 0 ? a : b).average_strategy(g.infoset(s), na);
      double v = 0;
      for(int k = 0; k < na; k++) { auto c = s; g.apply(c, k); v += st[k] * ExactValue(g, c, a, b); }
      return v;
    }

    inline void TestMCCFRToyGames() {
      {
        MCCFR::KuhnStateGame g;
        MCCFR::Solver<MCCFR::KuhnStateGame> s(g);
        s.iterate(300000, 0, 1);
        double v = 0;
        for(int a = 0; a < 3; a++) for(int b = 0; b < 3; b++) if(a != b) v += ExactValue(g, MCCFR::KuhnStateGame::State{{a, b}, ""}, s, s) / 6;
        Check(std::fabs(v + 1.0 / 18) < 0.003, "MCCFR Kuhn value " + std::to_string(v));
        auto j = s.average_strategy(g.infoset_of(0, ""), 2), q = s.average_strategy(g.infoset_of(1, ""), 2), k = s.average_strategy(g.infoset_of(2, ""), 2);
        Check(q[1] < 0.05 and std::fabs(k[1] - 3 * j[1]) < 0.1, "MCCFR Kuhn equilibrium strategy");
      }
      {
        MCCFR::LeducStateGame g;
        MCCFR::Solver<MCCFR::LeducStateGame> s(g);
        s.iterate(1000000, 0, 2);
        double v = 0;
        for(int a = 0; a < 6; a++) for(int b = 0; b < 6; b++) for(int c = 0; c < 6; c++)
          if(a != b and a != c and b != c) v += ExactValue(g, MCCFR::LeducStateGame::State{{a, b, c}, "", ""}, s, s) / 120;
        Check(std::fabs(v + 0.0856) < 0.006, "MCCFR Leduc value " + std::to_string(v) + " (expected about -0.0856)");
        // The approximate exploitability is small after 1M iterations and large for an untrained strategy
        auto e = s.approximate_exploitability(300000, 200000, 0, 3);
        MCCFR::Solver<MCCFR::LeducStateGame> untrained(g);
        auto u = untrained.approximate_exploitability(300000, 200000, 0, 3);
        Check(e.lower_bound() < 0.03 and u.lower_bound() > 0.5, "MCCFR Leduc approximate exploitability " + std::to_string(e.lower_bound()) + " / untrained " + std::to_string(u.lower_bound()));
      }
    }

    inline void TestRazzThirdFourth() {
      const auto & eq = FourthStreetEquityForTests();
      RAZZ::RazzParams p;
      RAZZ::RazzThirdFourthGame g(p, eq);
      std::mt19937_64 rng(3);
      double max_pot = 0;
      for(int i = 0; i < 20000; i++) {
        auto s = g.deal(rng);
        while(not g.is_terminal(s)) {
          Check(g.infoset(s) < g.num_infosets(), "razz 3rd+4th infoset index out of range");
          g.apply(s, int(rng() % uint64_t(g.num_actions(s))));
        }
        Check(std::fabs(g.utility(s, 0) + g.utility(s, 1)) < 1e-9, "razz 3rd+4th is not zero-sum");
        max_pot = std::max(max_pot, double(s.c[0] + s.c[1]));
      }
      Check(max_pot <= 2 * (p.ante + 2 * p.cap * p.small_bet) + 1e-6, "razz 3rd+4th pot too large");
      // Bring-in and first to act
      RAZZ::RazzThirdFourthGame::State s{};
      const int Ks = 12, Kh = 13 + 12, A = 0, Two = 1;
      s.card = {uint8_t(A), uint8_t(Two + 13), uint8_t(Kh), uint8_t(Two + 26), uint8_t(3 + 26), uint8_t(Ks), 4, 5, 6, 7, 8, 9, 10, 11};
      g.start(s);
      Check(s.bring_in == 1, "razz bring-in: equal kings, the king of spades brings in");
      MCCFR::Solver<RAZZ::RazzThirdFourthGame> solver(g);
      solver.iterate(100000, 0, 4);
      const std::string path = "mccfr_test_strategy.mccfr";
      solver.save(path);
      MCCFR::Solver<RAZZ::RazzThirdFourthGame> loaded(g);
      loaded.load(path);
      std::remove(path.c_str());
      Check(loaded.iterations() == solver.iterations() and loaded.average_strategy(123, 2) == solver.average_strategy(123, 2), "MCCFR save/load");
    }

    // Regret-based pruning: the strategy still has about the right value
    inline void TestMCCFRPruning() {
      MCCFR::LeducStateGame g;
      MCCFR::Solver<MCCFR::LeducStateGame> s(g);
      s.prune_after = 100000;
      s.prune_threshold = -10000.0f;
      s.iterate(1000000, 1, 5);
      double v = 0;
      for(int a = 0; a < 6; a++) for(int b = 0; b < 6; b++) for(int c = 0; c < 6; c++)
        if(a != b and a != c and b != c) v += ExactValue(g, MCCFR::LeducStateGame::State{{a, b, c}, "", ""}, s, s) / 120;
      Check(std::fabs(v + 0.0856) < 0.01, "MCCFR Leduc value with pruning " + std::to_string(v) + " (expected about -0.0856)");
      // (No exploitability bound here: in a game as small as Leduc, pruning slows convergence noticeably. It pays
      // off in big games: see CFR.md.)
    }

    inline void TestRazzFull() {
      const auto & eq4 = FourthStreetEquityForTests();
      const auto & late = LateStreetEquityForTests();
      RAZZ::RazzFullParams p;
      using G = RAZZ::RazzFullGame;
      G g(p, eq4, late);
      // Random play: valid information sets, zero-sum, pot limits, every street reached
      std::mt19937_64 rng(5);
      double max_pot = 0;
      int reached[9] = {};
      for(int i = 0; i < 50000; i++) {
        auto s = g.deal(rng);
        while(not g.is_terminal(s)) {
          Check(g.infoset(s) < g.num_infosets(), "full razz infoset index out of range");
          reached[s.street]++;
          g.apply(s, int(rng() % uint64_t(g.num_actions(s))));
        }
        Check(std::fabs(g.utility(s, 0) + g.utility(s, 1)) < 1e-9, "full razz is not zero-sum");
        Check(s.c[0] == s.c[1] or s.folder >= 0, "full razz: unequal contributions at a showdown");
        max_pot = std::max(max_pot, double(s.c[0] + s.c[1]));
      }
      for(int st = 3; st <= 7; st++) Check(reached[st] > 0, "full razz: street " + std::to_string(st) + " never reached");
      Check(max_pot <= 2 * (p.ante + p.cap * (2 * p.small_bet + 3 * p.big_bet)) + 1e-4 and max_pot > 2 * (p.ante + 2 * p.small_bet + 3 * p.big_bet), "full razz maximal pot " + std::to_string(max_pot));
      // The rules: bring-in by suit, big bets from fifth street, the lowest board acts first
      const auto C = [](int rank, int suit) { return uint8_t(suit * 13 + rank); };   // suits s=0 h=1 c=2 d=3
      G::State s{};
      // P0: (A 2) K-hearts, 7, 3, K-clubs (8); P1: (4 5) K-spades, 7, 4, Q (6)
      s.card = {C(0, 0), C(1, 0), C(12, 1), C(6, 0), C(2, 0), C(12, 2), C(7, 0),
                C(3, 1), C(4, 1), C(12, 0), C(6, 1), C(3, 2), C(11, 1), C(5, 1)};
      g.start(s);
      Check(s.bring_in == 1, "full razz bring-in: equal kings, the king of spades brings in");
      for(char a : std::string("ic")) for(int k = 0; k < g.num_actions(s); k++) if(g.action_char(s, k) == a) { g.apply(s, k); break; }
      Check(s.street == 4 and s.first == 0, "full razz: on fourth street K7 vs K7, the player who did not bring in acts first");
      for(char a : std::string("kk")) for(int k = 0; k < g.num_actions(s); k++) if(g.action_char(s, k) == a) { g.apply(s, k); break; }
      Check(s.street == 5 and s.first == 0, "full razz: on fifth street K73 acts before K74");
      const float before = s.c[0];
      for(int k = 0; k < g.num_actions(s); k++) if(g.action_char(s, k) == 'b') { g.apply(s, k); break; }
      Check(std::fabs(s.c[0] - before - p.big_bet) < 1e-6, "full razz: a bet on fifth street is a big bet");
      for(char a : std::string("c")) for(int k = 0; k < g.num_actions(s); k++) if(g.action_char(s, k) == a) { g.apply(s, k); break; }
      Check(s.street == 6 and s.first == 1, "full razz: on sixth street KQ74 acts before the paired K73K (street " + std::to_string(s.street) + ", first " + std::to_string(s.first) + ")");
      // Every card is different
      std::array<int, 52> seen{};
      for(auto c : s.card) Check(seen[c]++ == 0, "full razz test deck");
      // Abstraction v2: valid information sets; the same states give the same v1 betting; the features
      for(auto ab : {RAZZ::RazzAbstraction::v2(), RAZZ::RazzAbstraction::v3()}) {
        G g2(p, eq4, late, ab);
        Check(g2.name() != g.name() and g2.num_infosets() > g.num_infosets(), "full razz v2 layout");
        std::mt19937_64 r2(8);
        for(int i = 0; i < 20000; i++) {
          auto a = g2.deal(r2);
          while(not g2.is_terminal(a)) {
            Check(g2.infoset(a) < g2.num_infosets(), "full razz v2 infoset index out of range");
            Check(g2.infoset(a) == g2.infoset_fresh(a), "full razz v2: cached and fresh information sets differ");
            g2.apply(a, int(r2() % uint64_t(g2.num_actions(a))));
          }
        }
        std::array<uint8_t, 13> own{}, opp{};
        for(int r : {0, 1, 2, 3, 12}) own[r]++;   // A234K: made
        opp[4] = 1; opp[10] = 1;                    // a 5 (an out) and a J showing
        Check(G::late_feature(own, opp) == 3 + 1, "full razz v2 feature: made, one dead out");
        own = {}; for(int r : {0, 1, 12, 12, 11}) own[r]++;   // A2KKQ: drawing
        opp = {}; opp[2] = 2; opp[3] = 1;                       // two 3s and a 4 showing
        Check(G::late_feature(own, opp) == 0 + 2, "full razz v2 feature: drawing, two or more dead outs");
      }
      // v3 seventh-street low classes: 5-4-3-2-A is class 0, K-Q-J-T-9 is 44; all classes distinct and in range
      {
        auto cls = [](std::initializer_list<int> ranks) { std::array<uint8_t, 13> c{}; for(int r : ranks) c[r]++; return G::low_class7(c); };
        Check(cls({0, 1, 2, 3, 4, 12, 12}) == 0 and cls({8, 9, 10, 11, 12, 12, 12}) == 44 and cls({0, 1, 2, 12, 12, 12, 0}) == 45 + 9
              and cls({0, 0, 1, 1, 2, 2, 0}) == 55, "full razz v3 seventh-street classes");
        std::set<int> seen;
        for(int hi = 4; hi < 13; hi++) for(int sec = 3; sec < hi; sec++) { std::array<uint8_t, 13> c{}; c[0] = c[1] = c[2] = 1; c[sec] = 1; c[hi] = 1; if(sec > 2) seen.insert(G::low_class7(c)); }
        Check(seen.size() == 45 and *seen.rbegin() == 44, "full razz v3: made-low classes");
      }
      // A short solve, and save/load
      MCCFR::Solver<G> solver(g);
      solver.prune_after = 20000;
      solver.iterate(40000, 0, 6);
      const std::string path = "mccfr_full_test_strategy.mccfr";
      solver.save(path);
      MCCFR::Solver<G> loaded(g);
      loaded.load(path);
      std::remove(path.c_str());
      Check(loaded.iterations() == solver.iterations(), "full razz save/load");
      // Playing with the later streets solved on the fly (RazzResolve.h): valid strategies, solves happen
      {
        RAZZ::Resolver R(g, solver);
        R.iterations5 = 3; R.iterations6 = 5; R.threads = 2;
        int fifth = 0, sixth = 0;
        for(int hand = 0; hand < 60 and sixth < 2; hand++) {
          auto st = g.deal(rng);
          R.reset();
          bool saw5 = false, saw6 = false;
          while(not g.is_terminal(st)) {
            const auto pr = R.strategy(st);
            double tot = 0;
            for(double x : pr) { Check(x >= -1e-12, "resolver: negative probability"); tot += x; }
            Check(std::fabs(tot - 1) < 1e-9 and int(pr.size()) == g.num_actions(st), "resolver: probabilities do not sum to 1");
            saw5 = saw5 or st.street == 5; saw6 = saw6 or st.street == 6;
            std::discrete_distribution<int> pick(pr.begin(), pr.end());
            const int a = pick(rng);
            R.record(st, a);
            g.apply(st, a);
          }
          fifth += saw5; sixth += saw6;
        }
        Check(fifth >= 2 and sixth >= 2, "resolver: hands did not reach the solved streets");
      }
    }

    // Exact best-response gain against `sigma` for `br` in a small game whose deals can be listed (each with
    // probability 1 / deals.size()): policy iteration with exact counterfactual action values.
    template<class G>
    double ExactBestResponseGain(const G & g, const std::vector<typename G::State> & deals, const MCCFR::Solver<G> & sigma, int br) {
      using State = typename G::State;
      std::vector<int> dev(g.num_infosets(), -1);
      auto probs = [&](const State & s, int na) {
        std::vector<double> p = sigma.average_strategy(g.infoset(s), na);
        if(g.current_player(s) == br and dev[g.infoset(s)] >= 0) { std::fill(p.begin(), p.end(), 0.0); p[dev[g.infoset(s)]] = 1; }
        return p;
      };
      std::function<double(const State &)> value = [&](const State & s) -> double {
        if(g.is_terminal(s)) return g.utility(s, br);
        const int na = g.num_actions(s);
        const auto p = probs(s, na);
        double v = 0;
        for(int a = 0; a < na; a++) if(p[a] > 0) { State c = s; g.apply(c, a); v += p[a] * value(c); }
        return v;
      };
      auto total = [&]() { double v = 0; for(auto & d : deals) v += value(d); return v / double(deals.size()); };
      const double base = total();
      for(int round = 0; round < 50; round++) {
        std::vector<double> adv(g.num_infosets() * 3, 0.0);
        std::function<void(const State &, double)> walk = [&](const State & s, double reach) {
          if(g.is_terminal(s)) return;
          const int na = g.num_actions(s);
          const auto p = probs(s, na);
          if(g.current_player(s) == br) {
            std::vector<double> q(na);
            double vbase = 0;
            for(int a = 0; a < na; a++) { State c = s; g.apply(c, a); q[a] = value(c); vbase += p[a] * q[a]; }
            for(int a = 0; a < na; a++) adv[g.infoset(s) * 3 + a] += reach * (q[a] - vbase);
            for(int a = 0; a < na; a++) { State c = s; g.apply(c, a); walk(c, reach); }   // counterfactual: every own action
          } else for(int a = 0; a < na; a++) if(p[a] > 0) { State c = s; g.apply(c, a); walk(c, reach * p[a]); }
        };
        for(auto & d : deals) walk(d, 1.0);
        bool changed = false;
        for(size_t I = 0; I < g.num_infosets(); I++) {
          int best = -1; double bv = 1e-12;
          for(int a = 0; a < 3; a++) if(adv[I * 3 + a] > bv) { bv = adv[I * 3 + a]; best = a; }
          if(best >= 0 and best != dev[I]) { dev[I] = best; changed = true; }
        }
        if(not changed) break;
      }
      return total() - base;
    }

    // The Monte Carlo best response gets close to the exact best response (Leduc), and never above it
    inline void TestMonteCarloBestResponse() {
      using G = MCCFR::LeducStateGame;
      G g;
      MCCFR::Solver<G> s(g);
      s.iterate(200000, 1, 9);
      std::vector<G::State> deals;
      for(int a = 0; a < 6; a++) for(int b = 0; b < 6; b++) for(int c = 0; c < 6; c++) if(a != b and a != c and b != c) deals.push_back(G::State{{a, b, c}, "", ""});
      for(int br = 0; br < 2; br++) {
        const double exact = ExactBestResponseGain(g, deals, s, br);
        auto sigma = [&](const G::State & st, int na, double * out) { auto p = s.average_strategy(g.infoset(st), na); std::copy(p.begin(), p.end(), out); };
        MCCFR::MonteCarloBR<G> mc(g, br, sigma, [&](const G::State & st) { return g.infoset(st); }, g.num_infosets(), 3);
        MCCFR::MonteCarloBR<G>::Round r;
        for(int k = 0; k < 3; k++) r = mc.round(1000000, 400000, 2, 10 + k);
        Check(exact > 0.01, "Leduc exact best-response gain " + std::to_string(exact));
        Check(r.gain > 0.6 * exact and r.gain < exact + 4 * r.gain_error + 1e-3,
              "Monte Carlo best response (player " + std::to_string(br) + ") gains " + std::to_string(r.gain) + " +- " + std::to_string(r.gain_error) + ", exact " + std::to_string(exact));
      }
    }

    // Seventh street solved exactly: exploitability falls towards 0; uniform ranges are symmetric in a mirrored spot
    inline void TestSeventhStreetSubgame() {
      RAZZ::RazzFullParams p;
      const auto later = RAZZ::StreetGraph::Build(false, p.cap);
      RAZZ::SeventhStreetSubgame::Spot spot;
      spot.ups = {{{1, 4, 6, 12}, {2, 3, 9, 9}}};   // 2 5 7 K vs 3 4 T T
      spot.contribution = 6.2;
      spot.first = 0;
      std::array<std::vector<double>, 2> L{std::vector<double>(91, 1.0), std::vector<double>(91, 1.0)};
      L[1][0] = 5;                                    // the opponent likes AA a little more
      RAZZ::SeventhStreetSubgame sg(p, later, spot, L);
      sg.solve(50);
      const double e50 = sg.evaluate(sg.average()).exploitability;
      sg.solve(250);
      const auto r = sg.evaluate(sg.average());
      Check(e50 > 0 and r.exploitability < e50 / 3 and r.exploitability < 0.01, "seventh-street subgame exploitability " + std::to_string(e50) + " -> " + std::to_string(r.exploitability));
      // A uniform strategy is much more exploitable
      auto uniform = [&](int, int t, int, double * out) { const int na = int(sg.nodes()[t].actions.size()); for(int a = 0; a < na; a++) out[a] = 1.0 / na; };
      Check(sg.evaluate(uniform).exploitability > 20 * r.exploitability, "seventh-street subgame: uniform play should be exploitable");
      // Ranges: hands containing upcards that are all gone are left out (three tens: only two are left)
      Check(sg.hand_index(1, {9, 9, 9}) < 0 and sg.hand_index(0, {0, 0, 0}) >= 0, "seventh-street subgame ranges");
    }

    // RankRemovalKernel: showdown and fold sums with exact card removal against the direct O(M^2) sums
    inline void TestRankRemovalKernel() {
      std::mt19937_64 rng(7);
      for(int trial = 0; trial < 3; trial++) {
        std::array<int, 13> n;
        for(auto & x : n) x = 4;
        for(int k = 0; k < 8; k++) n[size_t(rng() % 13)] = std::max(0, n[size_t(rng() % 13)] - 1);   // some cards showing
        std::vector<RAZZ::RankRemovalKernel::Counts> hands;
        std::vector<uint32_t> low0, low1;
        for(int a = 0; a < 13; a++) for(int b = a; b < 13; b++) for(int c = b; c < 13; c++) {
          RAZZ::RankRemovalKernel::Counts cnt{};
          cnt[size_t(a)]++; cnt[size_t(b)]++; cnt[size_t(c)]++;
          bool ok = true;
          for(int r = 0; r < 13; r++) ok = ok and cnt[size_t(r)] <= n[size_t(r)];
          if(not ok) continue;
          hands.push_back(cnt);
          low0.push_back(uint32_t(rng() % 50));   // strengths with ties
          low1.push_back(uint32_t(rng() % 50));
        }
        auto fall = [](int m, int t) { double w = 1; for(int i = 0; i < t; i++) w *= double(m - i); return m >= t ? w : 0.0; };
        RAZZ::RankRemovalKernel K(n, hands, low0, hands, low1);
        std::vector<double> v(hands.size());
        std::uniform_real_distribution<double> U(0, 1);
        for(auto & x : v) x = U(rng) < 0.3 ? 0.0 : U(rng);
        std::vector<double> sg, us;
        K.apply(v, &sg, &us);
        double worst = 0, scale = 0;
        for(size_t x = 0; x < hands.size(); x++) {
          double s1 = 0, u1 = 0;
          for(size_t y = 0; y < hands.size(); y++) {
            double joint = 1, own = 1, opp = 1;
            for(int r = 0; r < 13; r++) {
              joint *= fall(n[size_t(r)], hands[x][size_t(r)] + hands[y][size_t(r)]);
              own *= fall(n[size_t(r)], hands[x][size_t(r)]);
              opp *= fall(n[size_t(r)], hands[y][size_t(r)]);
            }
            const double w = v[y] * joint / (own * opp);
            u1 += w;
            s1 += w * (low0[x] < low1[y] ? 1 : low0[x] > low1[y] ? -1 : 0);
          }
          worst = std::max({worst, std::abs(s1 - sg[x]), std::abs(u1 - us[x])});
          scale = std::max(scale, std::abs(u1));
        }
        Check(worst <= 1e-10 * scale, "RankRemovalKernel differs from the direct sum by " + std::to_string(worst));
      }
    }

    // Abstraction v4: information sets in range; on fourth street the opponent's exact upcards matter
    inline void TestRazzAbstractionV4() {
      RAZZ::RazzFullParams p;
      const auto & e4 = FourthStreetEquityForTests();
      const auto & late = LateStreetEquityForTests();
      const RAZZ::RazzFullGame g(p, e4, late, RAZZ::RazzAbstraction::v4()), g2(p, e4, late, RAZZ::RazzAbstraction::v2());
      Check(g.num_infosets() > g2.num_infosets(), "v4 should be larger than v2");
      std::mt19937_64 rng(5);
      std::map<size_t, std::pair<int, int>> seen;   // fourth-street information set -> the opponent's upcards
      for(int hand = 0; hand < 20000; hand++) {
        auto s = g.deal(rng);
        while(not g.is_terminal(s)) {
          const size_t I = g.infoset(s);
          Check(I < g.num_infosets(), "v4 information set out of range");
          if(s.street == 4) {
            const int o = 1 - g.current_player(s);
            std::pair<int, int> b{std::min(s.card[7 * o + 2] % 13, s.card[7 * o + 3] % 13), std::max(s.card[7 * o + 2] % 13, s.card[7 * o + 3] % 13)};
            auto [it, fresh] = seen.emplace(I, b);
            Check(fresh or it->second == b, "v4: one fourth-street information set for two opponent boards");
          }
          g.apply(s, int(rng() % size_t(g.num_actions(s))));
        }
      }
    }

    // Fifth street (RazzSubgame5.h): the exact value under uniform play against a simulation with real cards
    inline void TestFifthStreetSubgame() {
      RAZZ::RazzFullParams params;
      const auto later = RAZZ::StreetGraph::Build(false, params.cap);
      RAZZ::FifthStreetSubgame::Spot S;
      S.ups = {{{11, 8, 3}, {0, 12, 2}}};   // Q 9 4 vs A K 3
      S.contribution = 2.2; S.first = 0; S.bring_in = 0;
      std::mt19937_64 rng(3);
      std::uniform_real_distribution<double> U(0, 1);
      std::array<std::vector<double>, 2> L{std::vector<double>(91), std::vector<double>(91)};
      for(auto & l : L) for(auto & x : l) x = U(rng) < 0.6 ? 0.0 : U(rng);
      RAZZ::FifthStreetSubgame sg(params, later, S, L);
      const double exact = sg.value_now();
      const auto & H = EVALUATORS::GetRankCountHash();
      const auto & low7 = RAZZ::SevenCardLowTable();
      int pi[13][13];
      { int k = 0; for(int a = 0; a < 13; a++) for(int b = a; b < 13; b++, k++) pi[a][b] = pi[b][a] = k; }
      double maxL[2] = {0, 0};
      for(int p = 0; p < 2; p++) for(double x : L[size_t(p)]) maxL[p] = std::max(maxL[p], x);
      auto key = [](std::array<int, 13> cnt) {   // PokerCFR's acting order
        int maxc = 0, distinct = 0;
        for(int x : cnt) { maxc = std::max(maxc, x); distinct += x > 0; }
        long long v = (4 - distinct) * 10 + maxc;
        for(int c = 4; c >= 1; c--) for(int r = 12; r >= 0; r--) if(cnt[size_t(r)] == c) v = v * 14 + r + 1;
        for(int k = distinct; k < 4; k++) v *= 14;
        return v;
      };
      const int N = 400000;
      double sum = 0, sum2 = 0;
      std::array<int, 13> up{};
      for(int p = 0; p < 2; p++) for(int r : S.ups[size_t(p)]) up[size_t(r)]++;
      for(int it = 0; it < N; ) {
        std::vector<int> d;
        std::array<int, 13> used{};
        for(int c = 0; c < 52; c++) { const int r = c % 13; if(used[size_t(r)] < up[size_t(r)]) { used[size_t(r)]++; continue; } d.push_back(c); }
        std::shuffle(d.begin(), d.end(), rng);
        bool ok = true;   // the down pairs by likelihood (rejection); the rest uniformly
        for(int p = 0; p < 2; p++) if(U(rng) * maxL[p] >= L[size_t(p)][size_t(pi[d[size_t(2 * p)] % 13][d[size_t(2 * p + 1)] % 13])]) ok = false;
        if(not ok) continue;
        it++;
        double c[2] = {S.contribution, S.contribution};
        int folder = -1;
        for(int street = 5; street <= 6 and folder < 0; street++) {
          int first = S.first;
          if(street == 6) {
            std::array<int, 13> c0{}, c1{};
            for(int r : S.ups[0]) c0[size_t(r)]++;
            for(int r : S.ups[1]) c1[size_t(r)]++;
            c0[size_t(d[4] % 13)]++; c1[size_t(d[5] % 13)]++;
            const long long k0 = key(c0), k1 = key(c1);
            first = k0 != k1 ? (k0 < k1 ? 0 : 1) : 1 - S.bring_in;
          }
          for(int gnode = 0; ; ) {
            const auto & nd = later.nodes[size_t(gnode)];
            const int actor = nd.actor == 0 ? first : 1 - first;
            const size_t a = size_t(rng() % nd.actions.size());
            const char ch = nd.actions[a];
            const double top = std::max(c[0], c[1]);
            if(ch == 'f') { folder = actor; break; }
            if(ch == 'b' or ch == 'r') c[actor] = top + params.big_bet;
            if(ch == 'c') c[actor] = top;
            if(nd.next[a] < 0) break;
            gnode = nd.next[a];
          }
        }
        double u0;
        if(folder >= 0) u0 = folder == 0 ? -c[0] : c[1];
        else {
          uint32_t lo[2];
          for(int p = 0; p < 2; p++) {
            std::array<uint8_t, 13> all{};
            for(int r : S.ups[size_t(p)]) all[size_t(r)]++;
            for(int k : {2 * p, 2 * p + 1, 4 + p, 6 + p}) all[size_t(d[size_t(k)] % 13)]++;
            lo[p] = low7[H.hash(all, 7)];
          }
          u0 = lo[0] < lo[1] ? c[1] : lo[0] > lo[1] ? -c[0] : 0.0;
        }
        sum += u0; sum2 += u0 * u0;
      }
      const double mean = sum / N, se = std::sqrt((sum2 / N - mean * mean) / N);
      Check(std::fabs(exact - mean) < 4.5 * se, "fifth-street subgame: value " + std::to_string(exact) + ", simulation " + std::to_string(mean) + " +- " + std::to_string(se));
      // Solving changes the value and gives valid fifth-street strategies
      sg.threads = 2;
      sg.solve(3);
      double pr[3];
      sg.strategy5(0, sg.range(0)[0].k, pr);
      const int na = int(sg.nodes5()[0].actions.size());
      double tot = 0;
      for(int a = 0; a < na; a++) tot += pr[a];
      Check(std::fabs(tot - 1) < 1e-9, "fifth-street subgame strategy");
    }

    // Sixth + seventh street solved exactly: exploitability falls; the value is consistent with the 7th-street solver
    inline void TestSixthStreetSubgame() {
      RAZZ::RazzFullParams p;
      const auto later = RAZZ::StreetGraph::Build(false, p.cap);
      RAZZ::SixthStreetSubgame::Spot spot;
      spot.ups = {{{1, 4, 6, 12}, {2, 3, 9, 9}}};
      spot.contribution = 4.2;
      spot.first = 0;
      std::array<std::vector<double>, 2> L{std::vector<double>(91, 1.0), std::vector<double>(91, 1.0)};
      for(int k = 0; k < 91; k += 7) L[0][k] = 0.1;
      RAZZ::SixthStreetSubgame sg(p, later, spot, L);
      sg.solve(10);
      const double e10 = sg.evaluate(sg.average()).exploitability;
      sg.solve(50);
      const double e60 = sg.evaluate(sg.average()).exploitability;
      Check(e10 > 0 and e60 < e10 / 3 and e60 < 0.05, "sixth-street subgame exploitability " + std::to_string(e10) + " -> " + std::to_string(e60));
      // Hands on seventh street: every (pair, seventh card) that is possible
      size_t expected = 0;
      for(const auto & q : sg.range6(1)) for(int c = 0; c < 13; c++) {
        int left = 4 - (c == 2) - (c == 3) - 2 * (c == 9) - (c == 1) - (c == 4) - (c == 6) - (c == 12) - (c == q.a) - (c == q.b);
        expected += left > 0;
      }
      Check(sg.range7(1).size() == expected, "sixth-street subgame: seventh-street hands");
    }

    inline void RunCFRTests() {
      std::cout << "\n===============================================================\n";
      std::cout << "Running CFR tests\n";
      std::cout << "===============================================================\n";
      TestKuhn();
      std::cout << "CFR: Kuhn poker passed\n";
      TestLeduc();
      std::cout << "CFR: Leduc poker passed\n";
      TestRazzThirdStreet();
      std::cout << "CFR: razz third street passed\n";
      TestMCCFRToyGames();
      std::cout << "MCCFR: Kuhn and Leduc passed\n";
      TestRazzThirdFourth();
      std::cout << "MCCFR: razz 3rd+4th street passed\n";
      TestMCCFRPruning();
      std::cout << "MCCFR: pruning passed\n";
      TestRazzFull();
      std::cout << "MCCFR: full razz passed\n";
      TestMonteCarloBestResponse();
      std::cout << "Monte Carlo best response passed\n";
      TestSeventhStreetSubgame();
      std::cout << "Seventh-street subgame solving passed\n";
      TestRankRemovalKernel();
      std::cout << "Rank removal kernel passed\n";
      TestSixthStreetSubgame();
      std::cout << "Sixth-street subgame solving passed\n";
      TestFifthStreetSubgame();
      std::cout << "Fifth-street subgame solving passed\n";
      TestRazzAbstractionV4();
      std::cout << "Abstraction v4 passed\n";
    }
  }
}

#endif
