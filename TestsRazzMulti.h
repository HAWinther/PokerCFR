#ifndef TESTS_RAZZMULTI_HEADER
#define TESTS_RAZZMULTI_HEADER

// Tests of the multi-player razz rules (RazzMulti.h)

#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>

#include <unordered_map>

#include "RazzMulti.h"
#include "RazzMultiMCCFR.h"

namespace TESTS {
  namespace RazzMultiTests {

    inline void Check(bool ok, const std::string & what) {
      if(not ok) throw std::runtime_error("Test Failed: multi-player razz: " + what);
    }
    using G = RAZZ::RazzMultiGame;
    inline uint8_t C(int rank, int suit) { return uint8_t(suit * 13 + rank); }   // suits s=0 h=1 c=2 d=3

    // Random play: zero-sum, contributions add up, pots within the limits, every street reached
    inline void TestRandomPlay() {
      RAZZ::RazzFullParams p;
      for(int n = 2; n <= 7; n++) {
        G g(p, n);
        std::mt19937_64 rng(100 + n);
        int reached[9] = {}, showdowns = 0;
        for(int i = 0; i < 20000; i++) {
          auto s = g.deal(rng);
          int steps = 0;
          while(not g.is_terminal(s)) {
            reached[s.street]++;
            const auto acts = g.actions(s);
            Check(not acts.empty() and s.in(s.to_act), "a player who folded is to act");
            // fold less often, so that hands go on
            char ch = acts[rng() % acts.size()];
            if(ch == 'f' and rng() % 3) ch = acts[1];
            g.apply_char(s, ch);
            Check(++steps < 200, "the hand does not end");
          }
          double total = 0, pot = 0;
          for(int x = 0; x < n; x++) { total += g.utility(s, x); pot += s.c[x]; }
          Check(std::fabs(total) < 1e-9, std::to_string(n) + " players: not zero-sum");
          Check(pot <= n * (p.ante + p.cap * (2 * p.small_bet + 3 * p.big_bet)) + 1e-9, "pot too large");
          if(s.active() > 1) {
            showdowns++;
            // everyone still in put in the same amount
            double c = -1;
            for(int x = 0; x < n; x++) if(s.in(x)) { Check(c < 0 or std::fabs(s.c[x] - c) < 1e-9, "unequal contributions at a showdown"); c = s.c[x]; }
          }
        }
        for(int st = 3; st <= 7; st++) Check(reached[st] > 0, std::to_string(n) + " players: street " + std::to_string(st) + " never reached");
        Check(showdowns > 0, "no showdowns");
      }
    }

    // A fixed 3-player deal: seat 0 (A 2) 5 ..., seat 1 (3 4) K-hearts ..., seat 2 (6 7) K-spades ...
    inline G::State Deal3(const G & g) {
      G::State s;
      s.card[0] = {C(0, 0), C(1, 0), C(4, 0), C(5, 0), C(2, 1), C(8, 0), C(9, 0)};     // A2 | 5 6 3 9 | T
      s.card[1] = {C(2, 0), C(3, 0), C(12, 1), C(6, 1), C(7, 1), C(10, 1), C(11, 1)};   // 34 | K 7 8 J | Q
      s.card[2] = {C(5, 2), C(6, 2), C(12, 0), C(3, 2), C(9, 2), C(10, 2), C(11, 2)};   // 67 | K 4 T J | Q
      g.start(s);
      return s;
    }

    inline void TestRules() {
      RAZZ::RazzFullParams p;
      G g(p, 3);
      // Bring-in: two kings, the king of spades (seat 2) brings in
      auto s = Deal3(g);
      Check(s.bring_in == 2 and s.to_act == 2 and g.actions(s) == "iC", "bring-in by suit");
      // Everyone calls the bring-in: the round ends without the bring-in acting again
      g.apply_char(s, 'i');
      Check(s.to_act == 0 and g.actions(s) == "fcC", "after the bring-in, seat 0 may fold, call or complete");
      g.apply_char(s, 'c');
      g.apply_char(s, 'c');
      Check(s.street == 4, "everyone called the bring-in: fourth street");
      // Fourth street: boards 56, K7, K4: seat 0 acts first
      Check(s.to_act == 0 and g.actions(s) == "kb", "fourth street: the best board acts first");
      // A completion makes the bring-in act again
      s = Deal3(g);
      g.apply_char(s, 'i'); g.apply_char(s, 'C');
      Check(s.to_act == 1 and g.actions(s) == "fcr", "after a completion");
      g.apply_char(s, 'f');
      Check(s.to_act == 2 and g.actions(s) == "fcr", "the bring-in acts again after a completion");
      g.apply_char(s, 'c');
      Check(s.street == 4 and s.active() == 2 and std::fabs(s.c[2] - (p.ante + p.small_bet)) < 1e-9, "the bring-in called the completion");
      // Cap: bet + 3 raises, then only call or fold
      s = Deal3(g);
      for(char ch : std::string("iCrrr")) g.apply_char(s, ch);
      Check(g.actions(s) == "fc", "cap of 4 bets on third street");
      // Checked around on fourth street; a bet on fifth street is a big bet
      s = Deal3(g);
      for(char ch : std::string("icckkk")) g.apply_char(s, ch);
      Check(s.street == 5 and s.history == "icc/kkk/", "fourth street checked around");
      Check(s.to_act == 0, "fifth street: 563 acts before K78 and K4T");
      const double before = s.c[0];
      g.apply_char(s, 'b');
      Check(std::fabs(s.c[0] - before - p.big_bet) < 1e-9 and s.to_act == 1 and g.actions(s) == "fcr", "a big bet on fifth street");
    }

    inline void TestShowdown() {
      RAZZ::RazzFullParams p;
      G g(p, 3);
      // Three equal 7-lows split the pot: 7-5-4-3-2 for everyone (different suits), seat 0 also holds a king
      G::State s;
      s.card[0] = {C(1, 0), C(2, 0), C(3, 0), C(4, 0), C(6, 0), C(12, 0), C(12, 1)};
      s.card[1] = {C(1, 1), C(2, 1), C(3, 1), C(4, 1), C(6, 1), C(11, 0), C(11, 1)};
      s.card[2] = {C(1, 2), C(2, 2), C(3, 2), C(4, 2), C(6, 2), C(10, 0), C(10, 1)};
      g.start(s);
      while(not g.is_terminal(s)) g.apply_char(s, g.actions(s).find('c') != std::string::npos ? 'c' : g.actions(s)[0]);
      Check(s.active() == 3, "nobody folded");
      Check(std::fabs(g.utility(s, 0)) < 1e-9 and std::fabs(g.utility(s, 1)) < 1e-9, "equal lows split the pot");
    }

    // Two players: the same betting and results as the heads-up game, except who acts first on equal boards
    inline void TestHeadsUpAgreement() {
      RAZZ::RazzFullParams p;
      G g(p, 2);
      RAZZ::EquityTable4v2 eq4;
      eq4.compute(10, 0, false);
      RAZZ::LateEquityTable late;
      late.compute(20000, 0, 200, false);
      RAZZ::RazzFullGame h(p, eq4, late);
      std::mt19937_64 rng(7);
      int compared = 0;
      for(int i = 0; i < 20000; i++) {
        auto a = h.deal(rng);
        G::State s;
        for(int x = 0; x < 2; x++) for(int k = 0; k < 7; k++) s.card[x][k] = a.card[size_t(7 * x + k)];
        g.start(s);
        bool tie = false;
        while(not h.is_terminal(a)) {
          if(a.street >= 4 and a.node == 0 and G::board_key(s, 0, G::upcards(a.street)) == G::board_key(s, 1, G::upcards(a.street))) { tie = true; break; }
          Check(g.current_player(s) == h.current_player(a), "heads-up: the same player acts");
          const int na = h.num_actions(a), k = int(rng() % uint64_t(na));
          const char ch = h.action_char(a, k);
          Check(g.actions(s).find(ch) != std::string::npos, "heads-up: the same actions");
          h.apply(a, k);
          g.apply_char(s, ch);
        }
        if(tie) continue;
        Check(g.is_terminal(s), "heads-up: the hand ends at the same time");
        Check(std::fabs(g.utility(s, 0) - h.utility(a, 0)) < 1e-4, "heads-up: the same result");
        compared++;
      }
      Check(compared > 15000, "heads-up comparison");
    }

    // The three-handed abstraction: information sets in range, and the same actions everywhere in one
    inline void TestThreeHandedAbstraction() {
      RAZZ::RazzFullParams p;
      RAZZ::EquityTable4v2 eq4;
      eq4.compute(10, 0, false);
      RAZZ::LateEquityTable late;
      late.compute(20000, 0, 200, false);
      RAZZ::Razz3Game g(p, eq4, late);
      std::unordered_map<size_t, std::string> seen;
      std::mt19937_64 rng(9);
      for(int i = 0; i < 30000; i++) {
        auto s = g.deal(rng);
        while(not g.is_terminal(s)) {
          const size_t I = g.infoset(s);
          Check(I < g.num_infosets(), "three-handed information set out of range");
          const auto acts = g.game().actions(s);
          auto it = seen.emplace(I, acts).first;
          Check(it->second == acts, "three-handed information set with different actions");
          g.apply(s, int(rng() % uint64_t(g.num_actions(s))));
        }
      }
    }

    inline void RunRazzMultiTests() {
      std::cout << "\n===============================================================\n";
      std::cout << "Running multi-player razz tests\n";
      std::cout << "===============================================================\n";
      TestRules();
      std::cout << "Multi-player razz: rules passed\n";
      TestShowdown();
      std::cout << "Multi-player razz: showdown passed\n";
      TestRandomPlay();
      std::cout << "Multi-player razz: random play (2 to 7 players) passed\n";
      TestHeadsUpAgreement();
      std::cout << "Multi-player razz: agrees with the heads-up game passed\n";
      TestThreeHandedAbstraction();
      std::cout << "Multi-player razz: three-handed abstraction passed\n";
    }
  }
}

#endif
