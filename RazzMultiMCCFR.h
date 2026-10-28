#ifndef RAZZMULTIMCCFR_HEADER
#define RAZZMULTIMCCFR_HEADER

//=====================================================================================
// Three-handed limit razz for Monte Carlo CFR (MCCFR.h): the rules of RazzMulti.h plus a card and betting
// abstraction. With three players there is no "unbeatable" target (see CFR.md); MCCFR still gives strong play
// in practice (as in Pluribus) and is judged by matches.
//
// Information sets: the street, how many players are still in (3 or 2), the betting state, and cards.
//   Betting state (121 values): the bring-in decision; else bets this street (0-4) x facing a bet x my place in
//   this street's order (1st, 2nd, 3rd) x who bet last this street (nobody, me, the player to my left, right).
//   Cards with all three in (opponents: "left" = next clockwise, "right"):
//     3rd street: my three cards exactly (455 rank sets) x each opponent's upcard in 8 groups;
//     4th-7th:    12 buckets of my chance against both (the geometric mean of the heads-up equities against each
//                 opponent's board) x my board (highest-card group, paired) x each opponent's board (highest group).
//   Cards with two left (the folder's cards stay dead but unknown):
//     3rd street: my three cards exactly x the opponent's upcard;
//     4th-7th:    16 equity buckets against the opponent's board x both boards (highest group, paired) x pot (3).
// About 12 million information sets.
//=====================================================================================

#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>
#include <string>

#include "RazzMulti.h"

namespace RAZZ {

  class Razz3Game {
    public:
      using State = RazzMultiGame::State;
      static constexpr int BSTATES = 121, B3 = 12, B2 = 16, POTS = 3;

      Razz3Game(const RazzFullParams & params, const EquityTable4v2 & equity4, const LateEquityTable & late)
        : rules(params, 3), E4(equity4), EL(late) {
        // key counts per (street, players in)
        keys[3][3] = 455 * 64;            keys[3][2] = 455 * 13;
        for(int st = 4; st <= 7; st++) { keys[st][3] = B3 * 14 * 7 * 7; keys[st][2] = B2 * 14 * 14 * POTS; }
        size_t at = 0;
        for(int st = 3; st <= 7; st++) for(int a = 2; a <= 3; a++) { start[st][a] = at; at += size_t(keys[st][a]) * BSTATES; }
        total = at;
      }

      std::string name() const { return rules.name() + ", abstraction m1 (" + std::to_string(B3) + "/" + std::to_string(B2) + " buckets)"; }
      int num_players() const { return 3; }
      size_t num_infosets() const { return total; }
      int max_actions() const { return 3; }
      const RazzMultiGame & game() const { return rules; }

      State deal(std::mt19937_64 & rng) const { return rules.deal(rng); }
      bool is_terminal(const State & s) const { return rules.is_terminal(s); }
      int current_player(const State & s) const { return rules.current_player(s); }
      int num_actions(const State & s) const { return rules.num_actions(s); }
      char action_char(const State & s, int a) const { return rules.action_char(s, a); }
      void apply(State & s, int a) const { rules.apply(s, a); }
      double utility(const State & s, int player) const { return rules.utility(s, player); }

      static int rank(int c) { return c % 13; }
      static int group8(int r) { static const int g[13] = {0, 0, 1, 2, 3, 4, 5, 6, 7, 7, 7, 7, 7}; return g[r]; }
      static int group7(int r) { static const int g[13] = {0, 0, 0, 0, 0, 1, 2, 3, 4, 4, 5, 5, 6}; return g[r]; }   // A-5, 6, 7, 8, 9-T, J-Q, K
      // A board of upcards: highest-card group x paired (14), or the group only (7)
      static int board14(const State & s, int seat, int nup) {
        int hi = 0; std::array<int, 13> cnt{}; bool paired = false;
        for(int k = 2; k < 2 + nup; k++) { const int r = rank(s.card[seat][k]); hi = std::max(hi, r); paired = paired or cnt[r]++ > 0; }
        return group7(hi) * 2 + (paired ? 1 : 0);
      }
      static int board7(const State & s, int seat, int nup) {
        int hi = 0;
        for(int k = 2; k < 2 + nup; k++) hi = std::max(hi, rank(s.card[seat][k]));
        return group7(hi);
      }

      // Heads-up equity of `seat`'s cards against `opp`'s upcards on this street (4th to 7th)
      float equity(const State & s, int seat, int opp) const {
        const int nup = RazzMultiGame::upcards(s.street);
        if(s.street == 4) {
          std::array<int, NRANKS> own{}, op{};
          for(int k = 0; k < 4; k++) own[rank(s.card[seat][k])]++;
          op[rank(s.card[opp][2])]++; op[rank(s.card[opp][3])]++;
          return E4(EquityTable4v2::index4(own), EquityTable4v2::index2(op));
        }
        const int known = s.street == 7 ? 7 : s.street;
        std::array<uint8_t, NRANKS> own{}, board{};
        for(int k = 0; k < known; k++) own[rank(s.card[seat][k])]++;
        for(int k = 2; k < 2 + nup; k++) board[rank(s.card[opp][k])]++;
        return EL(s.street, LowShape::shape(own, 5), LowShape::shape(board, 4));
      }

      int bstate(const State & s, int me) const {
        if(s.street == 3 and s.history.empty()) return 0;
        const int facing = s.street_c[me] < s.top - 1e-9 ? 1 : 0;
        const int order = (me - s.first + 3) % 3;
        const int aggr = s.aggressor < 0 ? 0 : s.aggressor == me ? 1 : (s.aggressor - me + 3) % 3 == 1 ? 2 : 3;
        return 1 + ((s.bets * 2 + facing) * 3 + order) * 4 + aggr;
      }

      size_t infoset(const State & s) const {
        const int me = s.to_act, left = (me + 1) % 3, right = (me + 2) % 3, act = s.active();
        const int nup = RazzMultiGame::upcards(s.street);
        size_t key;
        if(s.street == 3) {
          std::array<int, NRANKS> own{};
          for(int k = 0; k < 3; k++) own[rank(s.card[me][k])]++;
          const size_t mine = EVALUATORS::GetRankCountHash().hash(own, 3);
          if(act == 3) key = (mine * 8 + size_t(group8(rank(s.card[left][2])))) * 8 + size_t(group8(rank(s.card[right][2])));
          else { const int opp = s.in(left) ? left : right; key = mine * 13 + size_t(rank(s.card[opp][2])); }
        } else if(act == 3) {
          const float e = std::sqrt(std::max(0.0f, equity(s, me, left) * equity(s, me, right)));
          const int b = std::min(B3 - 1, int(e * B3));
          key = ((size_t(b) * 14 + size_t(board14(s, me, nup))) * 7 + size_t(board7(s, left, nup))) * 7 + size_t(board7(s, right, nup));
        } else {
          const int opp = s.in(left) ? left : right;
          const int b = std::min(B2 - 1, int(equity(s, me, opp) * B2));
          double pot = 0;
          for(int x = 0; x < 3; x++) pot += s.c[x];
          const int pl = pot < 4 ? 0 : pot < 12 ? 1 : 2;
          key = ((size_t(b) * 14 + size_t(board14(s, me, nup))) * 14 + size_t(board14(s, opp, nup))) * POTS + size_t(pl);
        }
        return start[s.street][act] + key * BSTATES + size_t(bstate(s, me));
      }

    private:
      RazzMultiGame rules;
      const EquityTable4v2 & E4;
      const LateEquityTable & EL;
      int keys[8][4] = {};
      size_t start[8][4] = {};
      size_t total = 0;
  };
}

#endif
