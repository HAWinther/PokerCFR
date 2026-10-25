#ifndef RAZZCFR_HEADER
#define RAZZCFR_HEADER

//=====================================================================================
// Heads-up limit razz for the CFR solver.
//
// Milestone 1: THIRD STREET. Each player gets two down cards and one up card; the player with the
// highest upcard (K high, A low) must bring in (or complete); then limit betting up to the cap. If the
// hand is not over after third street, the rest of the hand is settled by EQUITY: each player gets
// pot * (probability of having the better low after the remaining 4 cards each, at random).
//
// Suits never matter for a razz hand, so hands are described by ranks only; the probabilities of the
// deals (including card removal between the two players' hands) are exact. Two equal upcards bring in
// 50/50 (in a real game the suit decides).
//
// All amounts are in small bets: ante 0.2, bring-in 0.3, small bet 1 by default (RazzParams).
//=====================================================================================

#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "CFR.h"
#include "Card.h"
#include "Evaluator.h"
#include "EvaluatorA5Lowball.h"

namespace RAZZ {

  using CARDS::Card;
  constexpr int NRANKS = Card::NRANKS;
  inline const char * RANK_CHARS = "A23456789TJQK";

  //=====================================================================================
  // Fast A-5 low of 7 cards from rank counts (lower = better), built from ComputeRankingA5Lowball
  //=====================================================================================
  inline const std::vector<uint32_t> & SevenCardLowTable() {
    static const std::vector<uint32_t> table = [] {
      const auto & H = EVALUATORS::GetRankCountHash();
      std::vector<EVALUATORS::RANKING_TYPE> raw(H.size(7));
      EVALUATORS::ForEachRankCount(7, [&](const std::array<int, NRANKS> & counts) {
        auto cs = EVALUATORS::RepresentativeHand(counts);
        raw[H.hash(counts, 7)] = EVALUATORS::A5Lowball::ComputeRankingA5Lowball(cs.data(), 7);
      });
      // Dense ranks (smaller = better)
      std::vector<EVALUATORS::RANKING_TYPE> sorted = raw;
      std::sort(sorted.begin(), sorted.end());
      sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
      std::vector<uint32_t> t(raw.size());
      for(size_t i = 0; i < raw.size(); i++) t[i] = uint32_t(std::lower_bound(sorted.begin(), sorted.end(), raw[i]) - sorted.begin());
      return t;
    }();
    return table;
  }

  //=====================================================================================
  // Equity of a 3-card razz hand against another (ranks only), when each gets 4 more random cards.
  // Indexed by the rank-count hash of the 3 cards (455 x 455). Computed by Monte Carlo and cached.
  //=====================================================================================
  struct EquityTable3 {
    static constexpr int N = 455;
    std::vector<float> eq;          // eq[a * N + b] = P(a wins) + P(tie)/2; -1 if a and b cannot both be dealt
    int64_t samples = 0;

    float operator()(int a, int b) const { return eq[size_t(a) * N + b]; }

    static int index(const std::array<int, NRANKS> & counts) { return int(EVALUATORS::GetRankCountHash().hash(counts, 3)); }

    void compute(int64_t samples_per_pair, int threads = 0, bool progress = true) {
      samples = samples_per_pair;
      eq.assign(size_t(N) * N, -1.0f);
      const auto & H = EVALUATORS::GetRankCountHash();
      const auto & low7 = SevenCardLowTable();
      // All 3-card rank combinations
      std::vector<std::array<int, NRANKS>> hands(N);
      EVALUATORS::ForEachRankCount(3, [&](const std::array<int, NRANKS> & c) { hands[H.hash(c, 3)] = c; });
      int nthreads = threads > 0 ? threads : int(std::max(1u, std::thread::hardware_concurrency()));
      std::vector<std::thread> pool;
      auto work = [&](int t) {
        std::mt19937_64 rng(12345 + t);
        for(int a = t; a < N; a += nthreads) {
          if(progress and t == 0 and a % 45 == 0) std::cerr << "  razz equity table: " << a << " / " << N << "\n";
          for(int b = a; b < N; b++) {
            std::array<int, NRANKS> deck_counts;
            bool ok = true;
            for(int r = 0; r < NRANKS; r++) { deck_counts[r] = 4 - hands[a][r] - hands[b][r]; ok = ok and deck_counts[r] >= 0; }
            if(not ok) continue;
            if(a == b) { eq[size_t(a) * N + b] = 0.5f; continue; }   // identical hands: exactly 50% by symmetry
            std::array<uint8_t, 52> deck;
            int n = 0;
            for(int r = 0; r < NRANKS; r++) for(int k = 0; k < deck_counts[r]; k++) deck[n++] = uint8_t(r);
            double score = 0;
            for(int64_t s = 0; s < samples_per_pair; s++) {
              std::array<uint8_t, NRANKS> ca, cb;
              for(int r = 0; r < NRANKS; r++) { ca[r] = uint8_t(hands[a][r]); cb[r] = uint8_t(hands[b][r]); }
              for(int k = 0; k < 8; k++) {
                const int j = k + int((static_cast<unsigned __int128>(rng()) * uint64_t(n - k)) >> 64);
                std::swap(deck[k], deck[j]);
                (k < 4 ? ca : cb)[deck[k]]++;
              }
              const uint32_t va = low7[H.hash(ca, 7)], vb = low7[H.hash(cb, 7)];
              score += va < vb ? 1.0 : (va == vb ? 0.5 : 0.0);
            }
            const double e = score / double(samples_per_pair);
            eq[size_t(a) * N + b] = float(e);
            eq[size_t(b) * N + a] = float(1.0 - e);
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
      const char magic[8] = {'R','Z','E','Q','3','v','1','\0'};
      out.write(magic, 8);
      out.write(reinterpret_cast<const char *>(&samples), sizeof samples);
      out.write(reinterpret_cast<const char *>(eq.data()), std::streamsize(eq.size() * sizeof(float)));
    }
    bool load(const std::string & path) {
      std::ifstream in(path, std::ios::binary);
      if(not in) return false;
      char magic[8];
      in.read(magic, 8);
      if(std::string(magic, 7) != "RZEQ3v1") return false;
      in.read(reinterpret_cast<char *>(&samples), sizeof samples);
      eq.resize(size_t(N) * N);
      in.read(reinterpret_cast<char *>(eq.data()), std::streamsize(eq.size() * sizeof(float)));
      return bool(in);
    }
    // Reads the table from `path`, or computes it (samples_per_pair per pair of hands) and saves it there
    static EquityTable3 LoadOrCompute(const std::string & path, int64_t samples_per_pair = 40000, int threads = 0) {
      EquityTable3 t;
      if(t.load(path)) return t;
      std::cerr << "Computing the razz 3-card equity table (" << samples_per_pair << " samples per pair; saved to " << path << ")\n";
      t.compute(samples_per_pair, threads);
      t.save(path);
      return t;
    }
  };

  //=====================================================================================
  // Game parameters (in small bets)
  //=====================================================================================
  struct RazzParams {
    double ante = 0.2;
    double bring_in = 0.3;
    double small_bet = 1.0;
    int cap = 4;              // maximum number of bets per street (the completion is the first)

    std::string describe() const {
      std::ostringstream s;
      s << "ante " << ante << ", bring-in " << bring_in << ", small bet " << small_bet << ", cap " << cap;
      return s.str();
    }
  };

  //=====================================================================================
  // Third street
  //=====================================================================================
  class ThirdStreetGame : public CFR::Game {
    public:
      static constexpr int NHANDS = NRANKS * (NRANKS + 1) / 2;   // 91 pairs of down cards (ranks)

      ThirdStreetGame(const RazzParams & params, const EquityTable3 & equity) : p(params), E(equity) {
        if(params.cap < 1 or params.bring_in <= 0 or params.bring_in >= params.small_bet)
          throw std::runtime_error("RazzParams: need 0 < bring-in < small bet and cap >= 1");
        for(int r1 = 0; r1 < NRANKS; r1++) for(int r2 = r1; r2 < NRANKS; r2++) pairs.push_back({r1, r2});
        build();
      }

      std::string name() const override { return "Razz third street, heads-up limit (" + p.describe() + ")"; }
      const std::vector<CFR::Node> & tree() const override { return tree_; }
      int num_hands(int) const override { return NHANDS; }
      std::string hand_name(int, int hand) const override { return std::string{RANK_CHARS[pairs[hand][0]], RANK_CHARS[pairs[hand][1]]}; }
      const RazzParams & params() const { return p; }

      // The hand index of a pair of down-card ranks (0 = A ... 12 = K)
      int hand_index(int r1, int r2) const {
        if(r1 > r2) std::swap(r1, r2);
        for(int h = 0; h < NHANDS; h++) if(pairs[h][0] == r1 and pairs[h][1] == r2) return h;
        return -1;
      }
      // The subtree root for upcards (my = player 0's, theirs = player 1's); with equal upcards, `bring_in_player` chooses the branch
      int upcard_node(int up0, int up1, int bring_in_player = -1) const {
        int node = tree_[0].children[up0 * NRANKS + up1];
        if(tree_[node].type == CFR::Node::CHANCE) node = tree_[node].children[bring_in_player == 1 ? 1 : 0];
        return node;
      }
      // What happened at a terminal node: contributions (incl. antes) and who folded (-1 = showdown)
      struct TerminalInfo { double c0, c1; int folder; };
      TerminalInfo terminal_info(int terminal) const { return {terms[terminal].c0, terms[terminal].c1, terms[terminal].folder}; }

      // Probability of the deal (up0, up1, hand0, hand1)
      double deal_probability(int up0, int up1, int h0, int h1) const { return groups[up0 * NRANKS + up1].P[h0 * NHANDS + h1]; }
      // Equity of player 0's three cards against player 1's
      double equity(int up0, int up1, int h0, int h1) const {
        std::array<int, NRANKS> a{}, b{};
        a[pairs[h0][0]]++; a[pairs[h0][1]]++; a[up0]++;
        b[pairs[h1][0]]++; b[pairs[h1][1]]++; b[up1]++;
        return E(EquityTable3::index(a), EquityTable3::index(b));
      }

      void terminal_values(int t, int player, const double * opp, double * values) const override {
        const Terminal & T = terms[t];
        const Group & G = groups[T.group];
        const double c = player == 0 ? T.c0 : T.c1, c_opp = player == 0 ? T.c1 : T.c0;
        for(int h = 0; h < NHANDS; h++) {
          double v = 0;
          for(int o = 0; o < NHANDS; o++) {
            const size_t i = player == 0 ? size_t(h) * NHANDS + o : size_t(o) * NHANDS + h;
            const double prob = G.P[i];
            if(prob == 0) continue;
            double u;
            if(T.folder >= 0) u = T.folder == player ? -c : c_opp;
            else {
              const double e0 = G.EQ[i], e = player == 0 ? e0 : 1.0 - e0;
              u = (c + c_opp) * e - c;    // share of the pot minus what the player put in
            }
            v += opp[o] * prob * u;
          }
          values[h] = v * T.weight;
        }
      }

    private:
      struct Group { std::vector<double> P, EQ; };          // per upcard pair: P(deal), equity of player 0
      struct Terminal { int group; double c0, c1; int folder; double weight; };
      RazzParams p;
      const EquityTable3 & E;
      std::vector<std::array<int,2>> pairs;
      std::vector<Group> groups;
      std::vector<Terminal> terms;
      std::vector<CFR::Node> tree_;

      int add(CFR::Node n) { tree_.push_back(std::move(n)); return int(tree_.size()) - 1; }
      int terminal(int group, double c0, double c1, int folder, double weight, const std::string & h) {
        CFR::Node n;
        n.type = CFR::Node::TERMINAL;
        n.terminal = int(terms.size());
        n.history = h;
        terms.push_back({group, c0, c1, folder, weight});
        return add(n);
      }

      // Facing a bet: player `p` to act, `bets` made so far, contributions c[0], c[1]
      int betting(int group, double weight, int player, double c0, double c1, int bets, const std::string & h) {
        const int id = add(CFR::Node{});
        CFR::Node n;
        n.type = CFR::Node::DECISION;
        n.player = player;
        n.history = h;
        const double top = std::max(c0, c1);
        n.labels.push_back("fold");
        n.children.push_back(terminal(group, c0, c1, player, weight, h + " fold"));
        n.labels.push_back("call");
        n.children.push_back(terminal(group, top, top, -1, weight, h + " call"));
        if(bets < p.cap) {
          const double raised = top + p.small_bet;
          n.labels.push_back(bets == 0 ? "complete" : "raise");
          n.children.push_back(betting(group, weight, 1 - player, player == 0 ? raised : c0, player == 1 ? raised : c1, bets + 1,
                                       h + (bets == 0 ? " complete" : " raise")));
        }
        tree_[id] = n;
        return id;
      }

      // The bring-in decision of player b
      int third_street(int group, double weight, int b, const std::string & h) {
        const int id = add(CFR::Node{});
        CFR::Node n;
        n.type = CFR::Node::DECISION;
        n.player = b;
        n.history = h;
        const double a = p.ante;
        const double bi0 = b == 0 ? a + p.bring_in : a, bi1 = b == 1 ? a + p.bring_in : a;
        const double cp0 = b == 0 ? a + p.small_bet : a, cp1 = b == 1 ? a + p.small_bet : a;
        n.labels = {"bring-in", "complete"};
        // After a bring-in the other player can fold, call the bring-in or complete (bets = 0: the bring-in is not a bet)
        n.children.push_back(betting(group, weight, 1 - b, bi0, bi1, 0, h + " bring-in"));
        n.children.push_back(betting(group, weight, 1 - b, cp0, cp1, 1, h + " complete"));
        tree_[id] = n;
        return id;
      }

      void build() {
        // Deal probabilities per upcard pair
        groups.resize(NRANKS * NRANKS);
        for(int u0 = 0; u0 < NRANKS; u0++) {
          for(int u1 = 0; u1 < NRANKS; u1++) {
            Group & G = groups[u0 * NRANKS + u1];
            G.P.assign(NHANDS * NHANDS, 0.0);
            G.EQ.assign(NHANDS * NHANDS, 0.0);
            std::array<int, NRANKS> left;
            left.fill(4);
            const double p_up = 4.0 / 52 * (u1 == u0 ? 3.0 : 4.0) / 51;
            left[u0]--; left[u1]--;
            for(int h0 = 0; h0 < NHANDS; h0++) {
              const int a = pairs[h0][0], b = pairs[h0][1];
              const double ways0 = a == b ? left[a] * (left[a] - 1) / 2.0 : double(left[a]) * left[b];
              if(ways0 <= 0) continue;
              const double p0 = ways0 / (50.0 * 49 / 2);
              left[a]--; left[b]--;
              for(int h1 = 0; h1 < NHANDS; h1++) {
                const int c = pairs[h1][0], d = pairs[h1][1];
                const double ways1 = c == d ? left[c] * (left[c] - 1) / 2.0 : double(left[c]) * left[d];
                if(ways1 <= 0) continue;
                G.P[h0 * NHANDS + h1] = p_up * p0 * ways1 / (48.0 * 47 / 2);
                G.EQ[h0 * NHANDS + h1] = equity(u0, u1, h0, h1);
              }
              left[a]++; left[b]++;
            }
          }
        }
        // The public tree: upcards, then (on equal upcards) who brings in, then third-street betting
        tree_.push_back(CFR::Node{});
        CFR::Node root;
        root.type = CFR::Node::CHANCE;
        for(int u0 = 0; u0 < NRANKS; u0++) {
          for(int u1 = 0; u1 < NRANKS; u1++) {
            const int group = u0 * NRANKS + u1;
            const std::string h = std::string("up ") + RANK_CHARS[u0] + " vs " + RANK_CHARS[u1] + ":";
            root.labels.push_back(h);
            if(u0 != u1) {
              // The highest upcard (K high, A low) brings in
              root.children.push_back(third_street(group, 1.0, u0 > u1 ? 0 : 1, h + (u0 > u1 ? " P0 brings in;" : " P1 brings in;")));
            } else {
              const int id = add(CFR::Node{});
              CFR::Node tie;
              tie.type = CFR::Node::CHANCE;
              tie.history = h;
              tie.labels = {"P0 brings in", "P1 brings in"};
              tie.children.push_back(third_street(group, 0.5, 0, h + " P0 brings in;"));
              tie.children.push_back(third_street(group, 0.5, 1, h + " P1 brings in;"));
              tree_[id] = tie;
              root.children.push_back(id);
            }
          }
        }
        tree_[0] = root;
      }
  };
}

#endif
