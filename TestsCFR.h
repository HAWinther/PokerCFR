#ifndef TESTS_CFR_HEADER
#define TESTS_CFR_HEADER

// Tests of the CFR solver: games with known solutions, and sanity checks of third-street razz

#include <cmath>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <string>

#include "CFR.h"
#include "CFRToyGames.h"
#include "RazzCFR.h"
#include "MCCFR.h"
#include "MCCFRToyGames.h"
#include "RazzMCCFR.h"
#include "RazzFullMCCFR.h"

namespace TESTS {
  namespace CFRTests {

    inline void Check(bool ok, const std::string & what) {
      if(not ok) throw std::runtime_error("Test Failed: CFR: " + what);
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
      RAZZ::EquityTable4v2 eq;
      eq.compute(50, 0, false);   // coarse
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
      RAZZ::EquityTable4v2 eq4;
      eq4.compute(50, 0, false);       // coarse
      RAZZ::LateEquityTable late;
      late.compute(200000, 0, 200, false);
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
    }
  }
}

#endif
