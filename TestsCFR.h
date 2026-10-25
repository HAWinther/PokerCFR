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
    }
  }
}

#endif
