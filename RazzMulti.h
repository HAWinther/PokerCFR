#ifndef RAZZMULTI_HEADER
#define RAZZMULTI_HEADER

//=====================================================================================
// Limit razz for 2 to 7 players: the rules (no strategy). The base for multi-player solving.
//
// Seats 0 .. N-1, in clockwise order (seat 0 is the first seat left of the dealer).
//   - Each player antes, gets two down cards and an upcard. The highest upcard (K high, A low; equal ranks:
//     spades > hearts > diamonds > clubs) brings in (a forced small bet) or completes to a small bet.
//   - Third street: from the bring-in, clockwise. Each player may fold, call, or complete (raise once completed).
//     If everyone just calls the bring-in, the round ends (the bring-in has no option).
//   - Fourth to seventh street: the best (lowest) board showing acts first (unpaired before paired, then the
//     highest card, the next, ...; equal boards: the first of them clockwise from seat 0). Check or bet; then
//     clockwise. Small bets on 3rd and 4th street, big bets on 5th to 7th; at most `cap` bets a street.
//   - Seventh-street card face down. Folding leaves the hand; the last player in wins the pot. Otherwise the best
//     A-5 low of seven cards wins (straights and flushes do not count); equal lows split the pot.
// With 8 players the deck runs out; that needs the community-card rule and is not supported.
//=====================================================================================

#include <algorithm>
#include <array>
#include <cstdint>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "Evaluator.h"
#include "RazzCFR.h"
#include "RazzFullMCCFR.h"

namespace RAZZ {

  class RazzMultiGame {
    public:
      static constexpr int MAX_PLAYERS = 7;

      struct State {
        int n = 3;
        std::array<std::array<uint8_t, 7>, MAX_PLAYERS> card{};   // per seat: down, down, up3, up4, up5, up6, down7
        int street = 3;                    // 3..7; 8 = showdown
        int to_act = -1;                   // seat to act (-1: hand over)
        int bring_in = -1;                 // the seat that brings in
        int bets = 0;                      // bets and raises this street (the completion counts; the bring-in does not)
        double top = 0;                    // the highest contribution this street (what calling means)
        std::array<double, MAX_PLAYERS> c{};          // total contributions (antes included)
        std::array<double, MAX_PLAYERS> street_c{};   // contributions this street (bring-in included)
        uint32_t folded = 0;               // bit per seat
        uint32_t pending = 0;              // seats that still have to act this street
        int first = -1;                    // who acted first on this street
        int aggressor = -1;                // who bet or raised last on this street (bring-in excluded; -1: nobody)
        int initiative = -1;               // the last aggressor of the previous street
        // all actions, '/' between streets (a fixed buffer: states are copied a lot when solving)
        struct History {
          char a[200];
          uint8_t len = 0;
          bool empty() const { return len == 0; }
          void clear() { len = 0; }
          History & operator+=(char c) { if(len < sizeof a) a[len++] = c; return *this; }
          std::string str() const { return std::string(a, len); }
          bool operator==(const char * x) const { return str() == x; }
        } history;

        int active() const { int k = 0; for(int s = 0; s < n; s++) k += not (folded >> s & 1); return k; }
        bool in(int s) const { return not (folded >> s & 1); }
      };

      RazzMultiGame(const RazzFullParams & params, int players) : p(params), N(players) {
        if(N < 2 or N > MAX_PLAYERS) throw std::runtime_error("RazzMultiGame: 2 to 7 players");
      }
      int players() const { return N; }
      const RazzFullParams & params() const { return p; }
      std::string name() const {
        std::ostringstream s;
        s << "Razz, " << N << " players, limit (" << p.describe_full() << ")";
        return s.str();
      }

      static int rank(int card) { return card % 13; }
      static int suit_strength(int card) { static const int s[4] = {3, 2, 0, 1}; return s[card / 13]; }
      static int upcards(int street) { return std::min(street, 6) - 2; }

      State deal(std::mt19937_64 & rng) const {
        std::array<uint8_t, 52> d;
        for(int i = 0; i < 52; i++) d[i] = uint8_t(i);
        for(int k = 0; k < 7 * N; k++) {
          const int j = k + int((static_cast<unsigned __int128>(rng()) * uint64_t(52 - k)) >> 64);
          std::swap(d[k], d[j]);
        }
        State s;
        s.n = N;
        for(int seat = 0; seat < N; seat++) for(int k = 0; k < 7; k++) s.card[seat][k] = d[7 * seat + k];
        start(s);
        return s;
      }
      // Starts the hand with the cards already in s.card
      void start(State & s) const {
        s.n = N;
        s.street = 3;
        s.folded = 0;
        s.history.clear();
        for(int seat = 0; seat < N; seat++) { s.c[seat] = p.ante; s.street_c[seat] = 0; }
        int b = 0;
        for(int seat = 1; seat < N; seat++) {
          const int u = s.card[seat][2], v = s.card[b][2];
          if(rank(u) > rank(v) or (rank(u) == rank(v) and suit_strength(u) > suit_strength(v))) b = seat;
        }
        s.bring_in = b;
        s.bets = 0;
        s.top = 0;
        s.pending = all_in(s);
        s.to_act = b;
        s.first = b;
        s.aggressor = s.initiative = -1;
      }

      bool is_terminal(const State & s) const { return s.to_act < 0; }
      int current_player(const State & s) const { return s.to_act; }

      // The actions available: i bring-in, C complete, k check, b bet, c call, f fold, r raise
      std::string actions(const State & s) const {
        if(s.to_act < 0) return "";
        const int seat = s.to_act;
        if(s.street == 3 and s.history.empty()) return "iC";                 // the bring-in
        const bool facing = s.street_c[seat] < s.top - 1e-9;
        if(s.street == 3 and s.bets == 0) return facing ? "fcC" : "kC";       // only the bring-in so far
        if(not facing) return s.bets < p.cap ? "kb" : "k";
        return s.bets < p.cap ? "fcr" : "fc";
      }
      int num_actions(const State & s) const { return int(actions(s).size()); }
      char action_char(const State & s, int a) const { return actions(s)[size_t(a)]; }
      double bet_size(int street) const { return street <= 4 ? p.small_bet : p.big_bet; }

      void apply(State & s, int a) const { apply_char(s, action_char(s, a)); }
      void apply_char(State & s, char ch) const {
        const int seat = s.to_act;
        if(seat < 0 or actions(s).find(ch) == std::string::npos) throw std::runtime_error(std::string("RazzMultiGame: action ") + ch + " is not possible");
        s.history += ch;
        const uint32_t others = all_in(s) & ~(1u << seat);
        switch(ch) {
          case 'i': put(s, seat, p.bring_in); s.top = p.bring_in; s.pending = others; break;
          case 'C': put(s, seat, p.small_bet - s.street_c[seat]); s.top = p.small_bet; s.bets = 1; s.pending = others; s.aggressor = seat; break;
          case 'b': case 'r': put(s, seat, s.top + bet_size(s.street) - s.street_c[seat]); s.top += bet_size(s.street); s.bets++; s.pending = others; s.aggressor = seat; break;
          case 'c': put(s, seat, s.top - s.street_c[seat]); s.pending &= ~(1u << seat); break;
          case 'k': s.pending &= ~(1u << seat); break;
          case 'f': s.folded |= 1u << seat; s.pending &= ~(1u << seat); break;
        }
        if(s.active() == 1) { s.to_act = -1; return; }
        if(s.pending) { s.to_act = next_pending(s, seat); return; }
        // The street is over
        s.street++;
        if(s.street == 8) { s.to_act = -1; return; }
        s.history += '/';
        s.bets = 0;
        s.top = 0;
        for(int x = 0; x < N; x++) s.street_c[x] = 0;
        s.pending = all_in(s);
        s.to_act = first_to_act(s);
        s.first = s.to_act;
        s.initiative = s.aggressor;
        s.aggressor = -1;
      }

      // Net result of seat `player` (winnings minus contributions)
      double utility(const State & s, int player) const {
        double pot = 0;
        for(int x = 0; x < N; x++) pot += s.c[x];
        if(s.active() == 1) return s.in(player) ? pot - s.c[player] : -s.c[player];
        uint32_t best = UINT32_MAX;
        std::vector<int> winners;
        for(int x = 0; x < N; x++) if(s.in(x)) {
          const uint32_t v = low(s, x);
          if(v < best) { best = v; winners.assign(1, x); }
          else if(v == best) winners.push_back(x);
        }
        const bool wins = std::find(winners.begin(), winners.end(), player) != winners.end();
        return (wins ? pot / double(winners.size()) : 0.0) - s.c[player];
      }

      uint32_t low(const State & s, int seat) const {
        std::array<uint8_t, NRANKS> cnt{};
        for(int k = 0; k < 7; k++) cnt[rank(s.card[seat][k])]++;
        return SevenCardLowTable()[EVALUATORS::GetRankCountHash().hash(cnt, 7)];
      }

      // The best (lowest) board among the players still in acts first; equal boards: the first clockwise from seat 0
      int first_to_act(const State & s) const {
        const int nup = upcards(s.street);
        int best = -1;
        long long best_key = 0;
        for(int seat = 0; seat < N; seat++) if(s.in(seat)) {
          const long long k = board_key(s, seat, nup);
          if(best < 0 or k < best_key) { best = seat; best_key = k; }
        }
        return best;
      }
      static long long board_key(const State & s, int seat, int nup) {
        std::array<int, NRANKS> cnt{};
        int maxc = 0;
        for(int k = 2; k < 2 + nup; k++) maxc = std::max(maxc, ++cnt[rank(s.card[seat][k])]);
        int distinct = 0;
        for(int c : cnt) distinct += c > 0;
        long long v = (nup - distinct) * 10 + maxc;
        for(int c = 4; c >= 1; c--) for(int r = NRANKS - 1; r >= 0; r--) if(cnt[r] == c) v = v * 14 + r + 1;
        for(int k = distinct; k < 4; k++) v *= 14;
        return v;
      }

    private:
      uint32_t all_in(const State & s) const { return ((1u << N) - 1) & ~s.folded; }
      static void put(State & s, int seat, double x) { s.c[seat] += x; s.street_c[seat] += x; }
      int next_pending(const State & s, int seat) const {
        for(int k = 1; k <= N; k++) { const int x = (seat + k) % N; if(s.pending >> x & 1) return x; }
        return -1;
      }

      RazzFullParams p;
      int N;
  };
}

#endif
