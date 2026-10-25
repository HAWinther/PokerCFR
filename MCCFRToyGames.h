#ifndef MCCFRTOYGAMES_HEADER
#define MCCFRTOYGAMES_HEADER

// Kuhn and Leduc poker in the state form used by MCCFR.h, to validate it against the exact solver (CFR.h).

#include <array>
#include <map>
#include <random>
#include <string>

namespace MCCFR {

  // A limit betting round as a small state machine. Histories are strings of k (check), b (bet), c (call),
  // f (fold), r (raise). `bets_allowed` = bet + raises per round.
  struct LimitRound {
    // Legal actions given the history of the round: returns a string of action characters
    static std::string actions(const std::string & h, int bets_allowed) {
      int bets = 0;
      for(char c : h) bets += (c == 'b' or c == 'r');
      const bool facing = not h.empty() and (h.back() == 'b' or h.back() == 'r');
      if(facing) return bets < bets_allowed ? "fcr" : "fc";
      return "kb";
    }
    static bool round_over(const std::string & h) {
      return h == "kk" or (not h.empty() and (h.back() == 'c' or h.back() == 'f'));
    }
    // Enumerates every history at which a player must act
    static void decision_histories(const std::string & h, int bets_allowed, std::map<std::string,int> & ids) {
      if(round_over(h)) return;
      ids.emplace(h, int(ids.size()));
      for(char a : actions(h, bets_allowed)) decision_histories(h + a, bets_allowed, ids);
    }
  };

  class KuhnStateGame {
    public:
      struct State { std::array<int,2> card; std::string h; };
      KuhnStateGame() { LimitRound::decision_histories("", 1, hist); }
      std::string name() const { return "Kuhn poker"; }
      size_t num_infosets() const { return 3 * hist.size(); }
      int max_actions() const { return 3; }
      State deal(std::mt19937_64 & rng) const {
        std::array<int,3> d{0, 1, 2};
        std::shuffle(d.begin(), d.end(), rng);
        return {{d[0], d[1]}, ""};
      }
      bool is_terminal(const State & s) const { return LimitRound::round_over(s.h); }
      int current_player(const State & s) const { return int(s.h.size() % 2); }
      int num_actions(const State & s) const { return int(LimitRound::actions(s.h, 1).size()); }
      void apply(State & s, int a) const { s.h += LimitRound::actions(s.h, 1)[a]; }
      double utility(const State & s, int player) const {
        double c[2] = {1, 1};
        for(size_t i = 0; i < s.h.size(); i++) if(s.h[i] == 'b' or s.h[i] == 'c') c[i % 2] += 1;
        double u0;
        if(s.h.back() == 'f') u0 = (s.h.size() - 1) % 2 == 0 ? -c[0] : c[1];
        else u0 = s.card[0] > s.card[1] ? c[1] : -c[0];
        return player == 0 ? u0 : -u0;
      }
      size_t infoset(const State & s) const { return size_t(s.card[current_player(s)]) * hist.size() + size_t(hist.at(s.h)); }
      // The infoset index of a hand and history (for comparisons)
      size_t infoset_of(int card, const std::string & h) const { return size_t(card) * hist.size() + size_t(hist.at(h)); }
    private:
      std::map<std::string,int> hist;
  };

  class LeducStateGame {
    public:
      // cards 0..5: rank = card / 2; round 1 history, then round 2 history
      struct State { std::array<int,3> card; std::string h1, h2; };
      LeducStateGame() {
        LimitRound::decision_histories("", 2, round);
      }
      std::string name() const { return "Leduc poker"; }
      // infoset: private rank (3) x [round 1: history | round 2: board rank (3) x round-1 line x round-2 history]
      size_t num_infosets() const { return 3 * (round.size() + 3 * round_lines() * round.size()); }
      int max_actions() const { return 3; }
      State deal(std::mt19937_64 & rng) const {
        std::array<int,6> d{0, 1, 2, 3, 4, 5};
        std::shuffle(d.begin(), d.end(), rng);
        return {{d[0], d[1], d[2]}, "", ""};
      }
      bool in_round2(const State & s) const { return LimitRound::round_over(s.h1) and s.h1.back() != 'f'; }
      bool is_terminal(const State & s) const {
        if(not in_round2(s)) return LimitRound::round_over(s.h1);
        return LimitRound::round_over(s.h2);
      }
      int current_player(const State & s) const { return int((in_round2(s) ? s.h2 : s.h1).size() % 2); }
      int num_actions(const State & s) const { return int(LimitRound::actions(in_round2(s) ? s.h2 : s.h1, 2).size()); }
      void apply(State & s, int a) const {
        std::string & h = in_round2(s) ? s.h2 : s.h1;
        h += LimitRound::actions(h, 2)[a];
      }
      double utility(const State & s, int player) const {
        double c[2] = {1, 1};
        int folder = -1;
        auto add = [&](const std::string & h, double size) {
          for(size_t i = 0; i < h.size(); i++) {
            const int p = int(i % 2);
            if(h[i] == 'b') c[p] = c[1-p] + size;
            else if(h[i] == 'r') c[p] = c[1-p] + size;
            else if(h[i] == 'c') c[p] = c[1-p];
            else if(h[i] == 'f') folder = p;
          }
        };
        add(s.h1, 2);
        if(folder < 0) add(s.h2, 4);
        double u0;
        if(folder >= 0) u0 = folder == 0 ? -c[0] : c[1];
        else {
          auto strength = [&](int card) { return card / 2 == s.card[2] / 2 ? 10 + card / 2 : card / 2; };
          const int a = strength(s.card[0]), b = strength(s.card[1]);
          u0 = a > b ? c[1] : (a < b ? -c[0] : 0.0);
        }
        return player == 0 ? u0 : -u0;
      }
      size_t infoset(const State & s) const {
        const int rank = s.card[current_player(s)] / 2;
        if(not in_round2(s)) return size_t(rank) * round.size() + size_t(round.at(s.h1));
        return 3 * round.size() + ((size_t(rank) * 3 + size_t(s.card[2] / 2)) * round_lines() + size_t(line_id(s.h1))) * round.size() + size_t(round.at(s.h2));
      }
    private:
      std::map<std::string,int> round;
      // round-1 lines that reach round 2 (end with a call or two checks)
      static size_t round_lines() { return 5; }
      static int line_id(const std::string & h) {
        if(h == "kk") return 0;
        if(h == "bc") return 1;
        if(h == "kbc") return 2;
        if(h == "brc") return 3;
        return 4;   // "kbrc"
      }
  };
}

#endif
