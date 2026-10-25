#ifndef RAZZMCCFR_HEADER
#define RAZZMCCFR_HEADER

//=====================================================================================
// Heads-up limit razz with betting on THIRD and FOURTH street, for Monte Carlo CFR (MCCFR.h).
// Fifth to seventh street are dealt out without betting (showdown with the actual 7-card lows).
//
// Rules: two down cards and one upcard each; the highest upcard brings in (K high, A low; equal ranks:
// the higher suit, spades > hearts > diamonds > clubs); bring-in or complete, then raises to the cap.
// Fourth street: one more upcard each; the better (lower) showing hand acts first (unpaired beats paired,
// then compare the highest card, then the second; on equal boards the player who did not bring in acts
// first); bets of one small bet, up to the cap.
//
// Information sets (what a player's strategy can depend on):
//   third street  - EXACT: own down-card ranks, own upcard, opponent's upcard, who brought in, the betting.
//   fourth street - ABSTRACTED: own 4 cards as one of `equity_buckets` buckets of equity against the
//                   opponent's two upcards (rest of the hand random); each board (2 upcards) as its highest
//                   card and whether it is paired; who brought in on third; the third-street betting line;
//                   who acts first; the fourth-street betting.
//=====================================================================================

#include <array>
#include <cstdint>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "Evaluator.h"
#include "RazzCFR.h"   // RazzParams, SevenCardLowTable

namespace RAZZ {

  //=====================================================================================
  // Equity of 4 cards (ranks) against 2 known upcards of the opponent (the rest random, to 7 cards each)
  //=====================================================================================
  struct EquityTable4v2 {
    static constexpr int N4 = 1820, N2 = 91;
    std::vector<float> eq;     // eq[own4 * N2 + opp2]; -1 if impossible
    int64_t samples = 0;

    static int index4(const std::array<int, NRANKS> & counts) { return int(EVALUATORS::GetRankCountHash().hash(counts, 4)); }
    static int index2(const std::array<int, NRANKS> & counts) { return int(EVALUATORS::GetRankCountHash().hash(counts, 2)); }
    float operator()(int own4, int opp2) const { return eq[size_t(own4) * N2 + opp2]; }

    void compute(int64_t samples_per_entry, int threads = 0, bool progress = true) {
      samples = samples_per_entry;
      eq.assign(size_t(N4) * N2, -1.0f);
      const auto & H = EVALUATORS::GetRankCountHash();
      const auto & low7 = SevenCardLowTable();
      std::vector<std::array<int, NRANKS>> h4(N4), h2(N2);
      EVALUATORS::ForEachRankCount(4, [&](const std::array<int, NRANKS> & c) { h4[H.hash(c, 4)] = c; });
      EVALUATORS::ForEachRankCount(2, [&](const std::array<int, NRANKS> & c) { h2[H.hash(c, 2)] = c; });
      const int nthreads = threads > 0 ? threads : int(std::max(1u, std::thread::hardware_concurrency()));
      std::vector<std::thread> pool;
      auto work = [&](int t) {
        std::mt19937_64 rng(777 + t);
        for(int a = t; a < N4; a += nthreads) {
          if(progress and t == 0 and a % 182 == 0) std::cerr << "  razz 4th-street equity table: " << a << " / " << N4 << "\n";
          for(int b = 0; b < N2; b++) {
            std::array<int, NRANKS> left;
            bool ok = true;
            for(int r = 0; r < NRANKS; r++) { left[r] = 4 - h4[a][r] - h2[b][r]; ok = ok and left[r] >= 0; }
            if(not ok) continue;
            std::array<uint8_t, 52> deck;
            int n = 0;
            for(int r = 0; r < NRANKS; r++) for(int k = 0; k < left[r]; k++) deck[n++] = uint8_t(r);
            double score = 0;
            for(int64_t s = 0; s < samples_per_entry; s++) {
              std::array<uint8_t, NRANKS> ca, cb;
              for(int r = 0; r < NRANKS; r++) { ca[r] = uint8_t(h4[a][r]); cb[r] = uint8_t(h2[b][r]); }
              // opponent: 2 down + 3 more; we: 3 more
              for(int k = 0; k < 8; k++) {
                const int j = k + int((static_cast<unsigned __int128>(rng()) * uint64_t(n - k)) >> 64);
                std::swap(deck[k], deck[j]);
                (k < 3 ? ca : cb)[deck[k]]++;
              }
              const uint32_t va = low7[H.hash(ca, 7)], vb = low7[H.hash(cb, 7)];
              score += va < vb ? 1.0 : (va == vb ? 0.5 : 0.0);
            }
            eq[size_t(a) * N2 + b] = float(score / double(samples_per_entry));
          }
        }
      };
      for(int t = 1; t < nthreads; t++) pool.emplace_back(work, t);
      work(0);
      for(auto & th : pool) th.join();
    }

    void save(const std::string & path) const {
      std::ofstream out(path, std::ios::binary);
      if(not out) throw std::runtime_error("Cannot write " + path);
      const char magic[8] = {'R','Z','E','Q','4','v','1','\0'};
      out.write(magic, 8);
      out.write(reinterpret_cast<const char *>(&samples), sizeof samples);
      out.write(reinterpret_cast<const char *>(eq.data()), std::streamsize(eq.size() * sizeof(float)));
    }
    bool load(const std::string & path) {
      std::ifstream in(path, std::ios::binary);
      if(not in) return false;
      char magic[8];
      in.read(magic, 8);
      if(std::string(magic, 7) != "RZEQ4v1") return false;
      in.read(reinterpret_cast<char *>(&samples), sizeof samples);
      eq.resize(size_t(N4) * N2);
      in.read(reinterpret_cast<char *>(eq.data()), std::streamsize(eq.size() * sizeof(float)));
      return bool(in);
    }
    static EquityTable4v2 LoadOrCompute(const std::string & path, int64_t samples_per_entry = 4000, int threads = 0) {
      EquityTable4v2 t;
      if(t.load(path)) return t;
      std::cerr << "Computing the razz 4th-street equity table (" << samples_per_entry << " samples per entry; saved to " << path << ")\n";
      t.compute(samples_per_entry, threads);
      t.save(path);
      return t;
    }
  };

  //=====================================================================================
  // Betting of one street as a small graph. Actions:
  //   i bring-in, C complete, k check, b bet, c call, f fold, r raise
  //=====================================================================================
  struct StreetGraph {
    struct BetNode { int actor; std::string actions; std::vector<int> next; };   // next: node id, END (-1) or FOLD (-2)
    static constexpr int END = -1, FOLD = -2;
    std::vector<BetNode> nodes;
    std::vector<std::string> sequence;          // the actions leading to each node
    std::map<std::string, int> line_id;          // sequences that end the street with a call / checks (hand continues)

    static StreetGraph Build(bool third_street, int cap) {
      StreetGraph g;
      g.add(third_street ? "" : "", third_street, cap);
      return g;
    }

    int add(const std::string & seq, bool third, int cap) {
      const int id = int(nodes.size());
      nodes.push_back({});
      sequence.push_back(seq);
      int bets = 0;
      for(char c : seq) bets += (c == 'C' or c == 'b' or c == 'r');
      const char last = seq.empty() ? ' ' : seq.back();
      std::string actions;
      if(third and seq.empty()) actions = "iC";
      else if(last == 'i') actions = "fcC";
      else if(last == 'C' or last == 'b' or last == 'r') actions = bets < cap ? "fcr" : "fc";
      else actions = "kb";   // fourth street, nothing to call
      BetNode n{int(seq.size() % 2), actions, {}};
      for(char a : actions) {
        const std::string s = seq + a;
        if(a == 'f') n.next.push_back(FOLD);
        else if(a == 'c' or (a == 'k' and last == 'k')) { line_id.emplace(s, int(line_id.size())); n.next.push_back(END); }
        else n.next.push_back(add(s, third, cap));
      }
      nodes[id] = n;
      return id;
    }
  };

  class RazzThirdFourthGame {
    public:
      struct State {
        std::array<uint8_t, 14> card;   // p0: down, down, up3 | p1: down, down, up3 | up4 p0, up4 p1 | run-out p0 x3 | run-out p1 x3
        uint8_t street = 3;             // 3, 4; 5 = showdown
        int8_t node = 0;                // node in the street's betting graph
        int8_t first = 0;               // the player who acts first on this street (3rd: the bring-in)
        int8_t bring_in = 0;
        int8_t line3 = -1;              // third-street line (when on 4th street)
        int8_t folder = -1;
        float c[2] = {0, 0};            // contributions incl. antes
      };

      RazzThirdFourthGame(const RazzParams & params, const EquityTable4v2 & equity, int equity_buckets = 20)
        : p(params), E(equity), nbuckets(equity_buckets) {
        third = StreetGraph::Build(true, p.cap);
        fourth = StreetGraph::Build(false, p.cap);
        n3 = third.nodes.size();
        n4 = fourth.nodes.size();
        lines3 = third.line_id.size();
        int k = 0;
        for(int a = 0; a < NRANKS; a++) for(int b = a; b < NRANKS; b++) pair_index[a][b] = pair_index[b][a] = k++;
        size3 = size_t(91) * 13 * 13 * 2 * n3;
        size4 = size_t(nbuckets) * 26 * 26 * 2 * lines3 * 2 * n4;
      }

      std::string name() const {
        std::ostringstream s;
        s << "Razz 3rd+4th street, heads-up limit (" << p.describe() << "), 4th-street equity buckets " << nbuckets;
        return s.str();
      }
      size_t num_infosets() const { return size3 + size4; }
      int max_actions() const { return 3; }
      const RazzParams & params() const { return p; }
      const StreetGraph & third_graph() const { return third; }
      const StreetGraph & fourth_graph() const { return fourth; }

      static int rank(int card) { return card % 13; }
      static int suit_strength(int card) { static const int s[4] = {3, 2, 0, 1}; return s[card / 13]; }   // s h c d -> spades highest

      State deal(std::mt19937_64 & rng) const {
        std::array<uint8_t, 52> d;
        for(int i = 0; i < 52; i++) d[i] = uint8_t(i);
        for(int k = 0; k < 14; k++) {
          const int j = k + int((static_cast<unsigned __int128>(rng()) * uint64_t(52 - k)) >> 64);
          std::swap(d[k], d[j]);
        }
        State s;
        for(int k = 0; k < 14; k++) s.card[k] = d[k];
        start(s);
        return s;
      }

      // Sets up third street for a state whose cards are filled in
      void start(State & s) const {
        const int u0 = s.card[2], u1 = s.card[5];
        s.bring_in = (rank(u0) > rank(u1) or (rank(u0) == rank(u1) and suit_strength(u0) > suit_strength(u1))) ? 0 : 1;
        s.first = s.bring_in;
        s.street = 3;
        s.node = 0;
        s.c[0] = s.c[1] = float(p.ante);
        s.folder = -1;
      }

      bool is_terminal(const State & s) const { return s.street >= 5 or s.folder >= 0; }
      int current_player(const State & s) const {
        const auto & g = s.street == 3 ? third : fourth;
        return g.nodes[s.node].actor == 0 ? s.first : 1 - s.first;
      }
      int num_actions(const State & s) const { return int((s.street == 3 ? third : fourth).nodes[s.node].actions.size()); }
      char action_char(const State & s, int a) const { return (s.street == 3 ? third : fourth).nodes[s.node].actions[a]; }

      void apply(State & s, int a) const {
        const auto & g = s.street == 3 ? third : fourth;
        const auto & n = g.nodes[s.node];
        const int pl = current_player(s);
        const char act = n.actions[a];
        const float top = std::max(s.c[0], s.c[1]);
        switch(act) {
          case 'i': s.c[pl] = float(p.ante + p.bring_in); break;
          case 'C': s.c[pl] = float(p.ante + p.small_bet); break;
          case 'b': case 'r': s.c[pl] = top + float(p.small_bet); break;
          case 'c': s.c[pl] = top; break;
          case 'f': s.folder = int8_t(pl); return;
          default: break;   // check
        }
        const int next = n.next[a];
        if(next >= 0) { s.node = int8_t(next); return; }
        // The street is over
        if(s.street == 3) {
          s.line3 = int8_t(third.line_id.at(third.sequence[s.node] + act));
          s.street = 4;
          s.node = 0;
          s.first = int8_t(first_on_fourth(s));
        } else {
          s.street = 5;
        }
      }

      double utility(const State & s, int player) const {
        double u0;
        if(s.folder >= 0) u0 = s.folder == 0 ? -s.c[0] : s.c[1];
        else {
          const auto & H = EVALUATORS::GetRankCountHash();
          const auto & low7 = SevenCardLowTable();
          std::array<uint8_t, NRANKS> a{}, b{};
          for(int k : {0, 1, 2, 6, 8, 9, 10}) a[rank(s.card[k])]++;
          for(int k : {3, 4, 5, 7, 11, 12, 13}) b[rank(s.card[k])]++;
          const uint32_t va = low7[H.hash(a, 7)], vb = low7[H.hash(b, 7)];
          u0 = va < vb ? s.c[1] : (va > vb ? -s.c[0] : 0.0);
        }
        return player == 0 ? u0 : -u0;
      }

      size_t infoset(const State & s) const {
        const int pl = current_player(s), op = 1 - pl;
        const int d1 = rank(s.card[pl * 3]), d2 = rank(s.card[pl * 3 + 1]), up = rank(s.card[pl * 3 + 2]), oup = rank(s.card[op * 3 + 2]);
        const int i_brought_in = s.bring_in == pl ? 1 : 0;
        if(s.street == 3)
          return ((((size_t(pair_index[d1][d2]) * 13 + up) * 13 + oup) * 2 + i_brought_in) * n3 + size_t(s.node));
        // Fourth street
        const int up4 = rank(s.card[6 + pl]), oup4 = rank(s.card[6 + op]);
        std::array<int, NRANKS> own{}, opp{};
        own[d1]++; own[d2]++; own[up]++; own[up4]++;
        opp[oup]++; opp[oup4]++;
        float e = E(EquityTable4v2::index4(own), EquityTable4v2::index2(opp));
        int bucket = std::min(nbuckets - 1, std::max(0, int(e * float(nbuckets))));
        const int i_first = s.first == pl ? 1 : 0;
        return size3 + ((((((size_t(bucket) * 26 + board_class(up, up4)) * 26 + board_class(oup, oup4)) * 2 + i_brought_in) * lines3
                         + size_t(s.line3)) * 2 + i_first) * n4 + size_t(s.node));
      }

      // A board of two upcards: its highest card (K high) and whether it is paired -> 0..25
      static int board_class(int r1, int r2) { return std::max(r1, r2) * 2 + (r1 == r2 ? 1 : 0); }

      // Fourth street: the better (lower) showing hand acts first
      int first_on_fourth(const State & s) const {
        auto key = [&](int pl) {
          int a = rank(s.card[pl * 3 + 2]), b = rank(s.card[6 + pl]);
          if(a < b) std::swap(a, b);
          return (a == b ? 1000 : 0) + a * 13 + b;   // smaller = better
        };
        const int k0 = key(0), k1 = key(1);
        if(k0 != k1) return k0 < k1 ? 0 : 1;
        return 1 - s.bring_in;
      }

    private:
      RazzParams p;
      const EquityTable4v2 & E;
      int nbuckets;
      StreetGraph third, fourth;
      size_t n3 = 0, n4 = 0, lines3 = 0, size3 = 0, size4 = 0;
      int pair_index[NRANKS][NRANKS];
  };
}

#endif
