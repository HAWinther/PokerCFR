#ifndef RAZZFULLMCCFR_HEADER
#define RAZZFULLMCCFR_HEADER

//=====================================================================================
// Heads-up limit razz, ALL streets (3rd to 7th) with betting, for Monte Carlo CFR (MCCFR.h).
//
// Rules: 3rd street two down cards and one upcard; 4th, 5th, 6th street one upcard each; 7th street one
// down card. The highest upcard brings in (K high, A low; equal ranks: spades > hearts > diamonds > clubs).
// From 4th street on, the best (lowest) showing hand acts first (unpaired before paired, then the highest
// card, ...; on equal boards the player who did not bring in). Small bets on 3rd and 4th street, big bets
// (2 small bets by default) on 5th to 7th, at most `cap` bets per street.
//
// Information sets (what a strategy depends on):
//   3rd street - exact: own down ranks, own upcard, opponent's upcard, who brought in, the betting.
//   4th street - own 4 cards as an equity bucket against the opponent's 2 upcards; both boards (highest card,
//                paired); who brought in; the exact third-street line; who acts first; the betting.
//   5th-7th    - own cards as an equity bucket for their LOW SHAPE (number of distinct ranks up to 5, the
//                highest and second highest of the lowest distinct ranks) against the opponent's board shape;
//                both boards as a coarse class (highest card group, paired); the pot (7 levels); who had the
//                initiative on the previous street; who acts first; the betting on this street.
//=====================================================================================

#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "Evaluator.h"
#include "RazzCFR.h"
#include "RazzMCCFR.h"

namespace RAZZ {

  //=====================================================================================
  // Low shape of a set of cards: the lowest min(5, distinct) distinct ranks, described by how many there are
  // (n), the highest (hi) and the second highest (sec) of them. Index = (n-1)*169 + hi*13 + sec.
  //=====================================================================================
  struct LowShape {
    static constexpr int NOWN = 5 * 169, NBOARD = 4 * 169;
    static int shape(const std::array<uint8_t, NRANKS> & counts, int max_n) {
      int n = 0, hi = 0, sec = 0;
      for(int r = 0; r < NRANKS and n < max_n; r++) if(counts[r]) { sec = hi; hi = r; n++; }
      if(n == 1) sec = hi;
      return (n - 1) * 169 + hi * 13 + sec;
    }
    static int coarse(int shape) { return shape / 13; }   // drops `sec`: (n-1)*13 + hi
  };

  //=====================================================================================
  // Equity of a low shape against a board shape on 5th, 6th and 7th street (both players' remaining cards
  // random, no further betting), estimated by simulating random deals. Rare shapes are shrunk toward the
  // coarse shapes (without the second highest card), as if the coarse estimate counted `shrink` extra deals.
  //=====================================================================================
  struct LateEquityTable {
    std::array<std::vector<float>, 3> eq;    // [street - 5][own_shape * NBOARD + board_shape]
    int64_t deals = 0;

    float operator()(int street, int own, int board) const { return eq[street - 5][size_t(own) * LowShape::NBOARD + board]; }

    void compute(int64_t ndeals, int threads = 0, double shrink = 200, bool progress = true) {
      deals = ndeals;
      const auto & H = EVALUATORS::GetRankCountHash();
      const auto & low7 = SevenCardLowTable();
      const int nthreads = threads > 0 ? threads : int(std::max(1u, std::thread::hardware_concurrency()));
      const size_t nfine = size_t(LowShape::NOWN) * LowShape::NBOARD, ncoarse = size_t(LowShape::NOWN / 13) * (LowShape::NBOARD / 13);
      // counts and wins per thread: fine and coarse keys for the 3 streets
      std::vector<std::vector<double>> fw(nthreads * 3, std::vector<double>(nfine, 0)), fc(nthreads * 3, std::vector<double>(nfine, 0));
      std::vector<std::vector<double>> cw(nthreads * 3, std::vector<double>(ncoarse, 0)), cc(nthreads * 3, std::vector<double>(ncoarse, 0));
      std::vector<std::thread> pool;
      auto work = [&](int t) {
        std::mt19937_64 rng(4242 + t);
        for(int64_t d = t; d < ndeals; d += nthreads) {
          if(progress and t == 0 and d % (ndeals / 10 + 1) < nthreads) std::cerr << "  razz late-street equity: " << d / (ndeals / 100 + 1) << "%\n";
          std::array<uint8_t, 52> deck;
          for(int i = 0; i < 52; i++) deck[i] = uint8_t(i % 13);
          for(int k = 0; k < 14; k++) {
            const int j = k + int((static_cast<unsigned __int128>(rng()) * uint64_t(52 - k)) >> 64);
            std::swap(deck[k], deck[j]);
          }
          // player p: deck[7p .. 7p+6] = down, down, up3, up4, up5, up6, down7
          std::array<uint8_t, NRANKS> all[2]{};
          for(int p = 0; p < 2; p++) for(int k = 0; k < 7; k++) all[p][deck[7 * p + k]]++;
          const uint32_t v0 = low7[H.hash(all[0], 7)], v1 = low7[H.hash(all[1], 7)];
          const double win0 = v0 < v1 ? 1.0 : (v0 == v1 ? 0.5 : 0.0);
          for(int street = 5; street <= 7; street++) {
            const int known = street == 7 ? 7 : street, nup = std::min(street, 6) - 2;   // upcards: indices 2 .. nup+1
            for(int p = 0; p < 2; p++) {
              std::array<uint8_t, NRANKS> own{}, board{};
              for(int k = 0; k < known; k++) own[deck[7 * p + k]]++;
              for(int k = 2; k < 2 + nup; k++) board[deck[7 * (1 - p) + k]]++;
              const int so = LowShape::shape(own, 5), sb = LowShape::shape(board, 4);
              const double w = p == 0 ? win0 : 1.0 - win0;
              const int i = t * 3 + street - 5;
              fw[i][size_t(so) * LowShape::NBOARD + sb] += w; fc[i][size_t(so) * LowShape::NBOARD + sb] += 1;
              const size_t ci = size_t(LowShape::coarse(so)) * (LowShape::NBOARD / 13) + LowShape::coarse(sb);
              cw[i][ci] += w; cc[i][ci] += 1;
            }
          }
        }
      };
      for(int t = 1; t < nthreads; t++) pool.emplace_back(work, t);
      work(0);
      for(auto & th : pool) th.join();
      for(int s = 0; s < 3; s++) {
        eq[s].assign(nfine, 0.5f);
        for(size_t k = 0; k < nfine; k++) {
          // Fine estimate shrunk toward the coarse one: (wins + m * coarse) / (count + m)
          double w = 0, c = 0;
          for(int t = 0; t < nthreads; t++) { w += fw[t * 3 + s][k]; c += fc[t * 3 + s][k]; }
          const size_t own = k / LowShape::NBOARD, board = k % LowShape::NBOARD;
          const size_t ci = size_t(LowShape::coarse(int(own))) * (LowShape::NBOARD / 13) + LowShape::coarse(int(board));
          double w2 = 0, c2 = 0;
          for(int t = 0; t < nthreads; t++) { w2 += cw[t * 3 + s][ci]; c2 += cc[t * 3 + s][ci]; }
          const double coarse = (w2 + 0.5) / (c2 + 1);
          eq[s][k] = float((w + shrink * coarse) / (c + shrink));
        }
      }
    }

    void save(const std::string & path) const {
      std::ofstream out(path, std::ios::binary);
      if(not out) throw std::runtime_error("Cannot write " + path);
      const char magic[8] = {'R','Z','L','A','T','v','2','\0'};
      out.write(magic, 8);
      out.write(reinterpret_cast<const char *>(&deals), sizeof deals);
      for(auto & e : eq) out.write(reinterpret_cast<const char *>(e.data()), std::streamsize(e.size() * sizeof(float)));
    }
    bool load(const std::string & path) {
      std::ifstream in(path, std::ios::binary);
      if(not in) return false;
      char magic[8];
      in.read(magic, 8);
      if(std::string(magic, 7) != "RZLATv2") return false;
      in.read(reinterpret_cast<char *>(&deals), sizeof deals);
      for(auto & e : eq) {
        e.resize(size_t(LowShape::NOWN) * LowShape::NBOARD);
        in.read(reinterpret_cast<char *>(e.data()), std::streamsize(e.size() * sizeof(float)));
      }
      return bool(in);
    }
    static LateEquityTable LoadOrCompute(const std::string & path, int64_t deals = 100000000, int threads = 0) {
      LateEquityTable t;
      if(t.load(path)) return t;
      std::cerr << "Computing the razz late-street equity table (" << deals << " simulated deals; saved to " << path << ")\n";
      t.compute(deals, threads);
      t.save(path);
      return t;
    }
  };

  //=====================================================================================
  struct RazzFullParams : RazzParams {
    double big_bet = 2.0;
    std::string describe_full() const {
      std::ostringstream s;
      s << describe() << ", big bet " << big_bet;
      return s.str();
    }
  };

  //=====================================================================================
  // The card abstraction of fourth to seventh street
  //   v1: 20 fourth-street buckets; 16 late-street buckets
  //   v2: 30 / 24 buckets, and on fifth and sixth street two more features of your hand:
  //       made - you already have five different ranks (a made low) or not (still drawing);
  //       dead - how many of the cards you could improve with (ranks A-8 you do not hold) show on the
  //              opponent's board: 0, 1, 2 or more.
  //=====================================================================================
  //   v3: v2 with 32 buckets on fifth and sixth street, and on seventh street your exact low class instead of an
  //       equity bucket (made lows: the highest two cards; four-card lows: the highest card; 56 classes), with
  //       the opponent's four upcards as (different ranks, highest-card group).
  //   v4: v2 with a finer fourth street (fifth to seventh street are solved on the fly in play): 40 buckets and the
  //       opponent's two upcards exactly (91 pairs of ranks instead of 26 classes: highest card, paired or not).
  struct RazzAbstraction {
    int buckets4 = 20, late_buckets = 16;
    bool late_features = false;
    bool classes7 = false;
    int opp_boards4 = 26;           // fourth street: the opponent's upcards as 26 classes, or 91 (exact pairs of ranks)
    static RazzAbstraction v1() { return {}; }
    static RazzAbstraction v2() { return {30, 24, true, false}; }
    static RazzAbstraction v3() { return {30, 32, true, true}; }
    static RazzAbstraction v4() { return {40, 24, true, false, 91}; }
    static RazzAbstraction named(const std::string & n) {
      if(n == "v1") return v1();
      if(n == "v2") return v2();
      if(n == "v3") return v3();
      if(n == "v4") return v4();
      throw std::runtime_error("Unknown abstraction " + n + " (v1, v2, v3 or v4)");
    }
    std::string describe() const {
      std::ostringstream s;
      if(not late_features) s << "abstraction v1 (" << buckets4 << "/" << late_buckets << " buckets)";
      else if(opp_boards4 == 91) s << "abstraction v4 (" << buckets4 << "/" << late_buckets << " buckets, the opponent's fourth-street board exactly, made/dead-cards features)";
      else if(not classes7) s << "abstraction v2 (" << buckets4 << "/" << late_buckets << " buckets, made/dead-cards features)";
      else s << "abstraction v3 (" << buckets4 << "/" << late_buckets << " buckets, made/dead-cards features, seventh-street low classes)";
      return s.str();
    }
    // Number of card keys on seventh street with classes7
    static constexpr int CLASSES7 = 56, BOARDS7 = 21;
    // Number of hand features on a late street (1 = none)
    int features(int street) const { return late_features and street < 7 ? 6 : 1; }
  };

  class RazzFullGame {
    public:
      struct State {
        std::array<uint8_t, 14> card;    // player p: card[7p .. 7p+6] = down, down, up3, up4, up5, up6, down7
        uint8_t street = 3;              // 3..7; 8 = showdown
        int8_t node = 0;
        int8_t first = 0;                // first to act on this street (3rd: the bring-in)
        int8_t bring_in = 0;
        int8_t line3 = -1;               // the third-street line (on 4th street)
        int8_t initiative = -1;          // last bettor/raiser on the previous street (-1: nobody)
        int8_t aggressor = -1;           // last bettor/raiser on this street
        int8_t folder = -1;
        float c[2] = {0, 0};             // contributions incl. antes
        float street_start = 0;          // each player's contribution at the start of the street
        uint32_t low[2] = {0, 0};        // final 7-card low values (computed at the deal)
        uint32_t card_key[2] = {0, 0};   // per player, the card part of the information set on this street
      };

      static constexpr int BOARD_CLASSES = 14, POT_LEVELS = 7;

      RazzFullGame(const RazzFullParams & params, const EquityTable4v2 & equity4, const LateEquityTable & late, RazzAbstraction abstraction = RazzAbstraction::v1())
        : p(params), E4(equity4), EL(late), ab(abstraction), nbuckets4(abstraction.buckets4) {
        third = StreetGraph::Build(true, p.cap);
        later = StreetGraph::Build(false, p.cap);
        n3 = third.nodes.size();
        nl = later.nodes.size();
        lines3 = third.line_id.size();
        int k = 0;
        for(int a = 0; a < NRANKS; a++) for(int b = a; b < NRANKS; b++) pair_index[a][b] = pair_index[b][a] = k++;
        size3 = size_t(91) * 13 * 13 * 2 * n3;
        size4 = size_t(nbuckets4) * 26 * size_t(abstraction.opp_boards4) * 2 * lines3 * 2 * nl;
        start_of[3] = 0;
        start_of[4] = size3;
        start_of[5] = size3 + size4;
        for(int st = 5; st <= 7; st++) {
          const size_t keys = st == 7 and ab.classes7 ? size_t(RazzAbstraction::CLASSES7) * RazzAbstraction::BOARDS7 * BOARD_CLASSES
                                                      : size_t(ab.late_buckets) * ab.features(st) * BOARD_CLASSES * BOARD_CLASSES;
          start_of[st + 1] = start_of[st] + keys * POT_LEVELS * 3 * 2 * nl;
        }
      }

      std::string name() const {
        std::ostringstream s;
        s << "Razz, all streets, heads-up limit (" << p.describe_full() << "), " << ab.describe();
        return s.str();
      }
      size_t num_infosets() const { return start_of[8]; }
      const RazzAbstraction & abstraction() const { return ab; }
      int max_actions() const { return 3; }
      const RazzFullParams & params() const { return p; }
      const StreetGraph & graph(int street) const { return street == 3 ? third : later; }

      static int rank(int card) { return card % 13; }
      static int suit_strength(int card) { static const int s[4] = {3, 2, 0, 1}; return s[card / 13]; }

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

      void start(State & s) const {
        const int u0 = s.card[2], u1 = s.card[9];
        s.bring_in = (rank(u0) > rank(u1) or (rank(u0) == rank(u1) and suit_strength(u0) > suit_strength(u1))) ? 0 : 1;
        s.first = s.bring_in;
        s.street = 3;
        s.node = 0;
        s.c[0] = s.c[1] = float(p.ante);
        s.street_start = float(p.ante);
        s.folder = -1;
        s.initiative = s.aggressor = -1;
        s.line3 = -1;
        const auto & H = EVALUATORS::GetRankCountHash();
        const auto & low7 = SevenCardLowTable();
        for(int pl = 0; pl < 2; pl++) {
          std::array<uint8_t, NRANKS> a{};
          for(int k = 0; k < 7; k++) a[rank(s.card[7 * pl + k])]++;
          s.low[pl] = low7[H.hash(a, 7)];
        }
        update_card_keys(s);
      }

      // The card part of each player's information set (computed once per street)
      void update_card_keys(State & s) const {
        for(int pl = 0; pl < 2; pl++) {
          const int op = 1 - pl;
          const uint8_t * mine = &s.card[7 * pl];
          const uint8_t * theirs = &s.card[7 * op];
          if(s.street == 3) {
            s.card_key[pl] = uint32_t((pair_index[rank(mine[0])][rank(mine[1])] * 13 + rank(mine[2])) * 13 + rank(theirs[2]));
          } else if(s.street == 4) {
            std::array<int, NRANKS> own{}, opp{};
            for(int k = 0; k < 4; k++) own[rank(mine[k])]++;
            opp[rank(theirs[2])]++; opp[rank(theirs[3])]++;
            const int bucket = bucket4(own, opp);
            const int opp_board = ab.opp_boards4 == 91 ? pair_index[rank(theirs[2])][rank(theirs[3])] : RazzThirdFourthGame::board_class(rank(theirs[2]), rank(theirs[3]));
            s.card_key[pl] = uint32_t((bucket * 26 + RazzThirdFourthGame::board_class(rank(mine[2]), rank(mine[3]))) * ab.opp_boards4 + opp_board);
          } else if(s.street <= 7) {
            const int known = s.street == 7 ? 7 : s.street, nup = upcards(s.street);
            std::array<uint8_t, NRANKS> own{}, board{};
            for(int k = 0; k < known; k++) own[rank(mine[k])]++;
            for(int k = 2; k < 2 + nup; k++) board[rank(theirs[k])]++;
            if(s.street == 7 and ab.classes7) {
              s.card_key[pl] = uint32_t((low_class7(own) * RazzAbstraction::BOARDS7 + board7(board)) * BOARD_CLASSES + board_class14(mine, nup));
              continue;
            }
            const int bucket = late_bucket(s.street, LowShape::shape(own, 5), LowShape::shape(board, 4));
            const int feature = ab.features(s.street) > 1 ? late_feature(own, board) : 0;
            s.card_key[pl] = uint32_t(((bucket * ab.features(s.street) + feature) * BOARD_CLASSES + board_class14(mine, nup)) * BOARD_CLASSES + board_class14(theirs, nup));
          }
        }
      }

      bool is_terminal(const State & s) const { return s.street >= 8 or s.folder >= 0; }
      int current_player(const State & s) const { return graph(s.street).nodes[s.node].actor == 0 ? s.first : 1 - s.first; }
      int num_actions(const State & s) const { return int(graph(s.street).nodes[s.node].actions.size()); }
      char action_char(const State & s, int a) const { return graph(s.street).nodes[s.node].actions[a]; }
      double bet_size(int street) const { return street <= 4 ? p.small_bet : p.big_bet; }

      void apply(State & s, int a) const {
        const auto & g = graph(s.street);
        const auto & n = g.nodes[s.node];
        const int pl = current_player(s);
        const char act = n.actions[a];
        const float top = std::max(s.c[0], s.c[1]);
        switch(act) {
          case 'i': s.c[pl] = float(p.ante + p.bring_in); break;
          case 'C': s.c[pl] = float(p.ante + p.small_bet); s.aggressor = int8_t(pl); break;
          case 'b': case 'r': s.c[pl] = top + float(bet_size(s.street)); s.aggressor = int8_t(pl); break;
          case 'c': s.c[pl] = top; break;
          case 'f': s.folder = int8_t(pl); return;
          default: break;
        }
        const int next = n.next[a];
        if(next >= 0) { s.node = int8_t(next); return; }
        // End of the street
        if(s.street == 3) s.line3 = int8_t(third.line_id.at(third.sequence[s.node] + act));
        s.initiative = s.aggressor;
        s.aggressor = -1;
        s.street++;
        s.node = 0;
        s.street_start = s.c[0];
        if(s.street <= 7) { s.first = int8_t(first_to_act(s)); update_card_keys(s); }
      }

      double utility(const State & s, int player) const {
        double u0;
        if(s.folder >= 0) u0 = s.folder == 0 ? -s.c[0] : s.c[1];
        else {
          const uint32_t va = s.low[0], vb = s.low[1];
          u0 = va < vb ? s.c[1] : (va > vb ? -s.c[0] : 0.0);
        }
        return player == 0 ? u0 : -u0;
      }

      // Number of upcards each player shows on a street
      static int upcards(int street) { return std::min(street, 6) - 2; }

      size_t infoset(const State & s) const {
        const int pl = current_player(s);
        const size_t key = s.card_key[pl];
        const int i_brought_in = s.bring_in == pl ? 1 : 0;
        const int i_first = s.first == pl ? 1 : 0;
        if(s.street == 3) return (key * 2 + i_brought_in) * n3 + size_t(s.node);
        if(s.street == 4) return size3 + (((key * 2 + i_brought_in) * lines3 + size_t(s.line3)) * 2 + i_first) * nl + size_t(s.node);
        const int initiative = s.initiative < 0 ? 0 : (s.initiative == pl ? 1 : 2);
        const size_t idx = (((key * POT_LEVELS + pot_level(s.street_start)) * 3 + initiative) * 2 + i_first) * nl + size_t(s.node);
        return start_of[s.street] + idx;
      }

      // The information set computed from the cards (for states advanced by another abstraction of the same game)
      size_t infoset_fresh(State s) const { update_card_keys(s); return infoset(s); }

      // v2 hand features on fifth and sixth street: made (5 different ranks) x dead outs (0, 1, 2+) -> 0..5
      static int late_feature(const std::array<uint8_t, NRANKS> & own, const std::array<uint8_t, NRANKS> & opp_board) {
        int distinct = 0, dead = 0;
        for(int r = 0; r < NRANKS; r++) distinct += own[r] > 0;
        for(int r = 0; r <= 7; r++) if(not own[r]) dead += opp_board[r];
        return (distinct >= 5 ? 3 : 0) + std::min(dead, 2);
      }

      // v3, seventh street: your low class (0..55). Made lows (5 different ranks): the 5th and 4th lowest ranks
      // (45 classes); four different ranks: the 4th lowest (10); fewer: 1 class.
      static int low_class7(const std::array<uint8_t, NRANKS> & own) {
        int d[NRANKS], n = 0;
        for(int r = 0; r < NRANKS; r++) if(own[r]) d[n++] = r;
        if(n >= 5) { const int hi = d[4], sec = d[3]; return (hi - 4) * (hi - 3) / 2 + (sec - 3); }
        if(n == 4) return 45 + (d[3] - 3);
        return 55;
      }
      // v3, seventh street: the opponent's four upcards: different ranks (4, 3, 2 or fewer) x highest-card group
      static int board7(const std::array<uint8_t, NRANKS> & board) {
        static const int group[13] = {0, 0, 0, 0, 0, 1, 2, 3, 4, 4, 5, 5, 6};
        int n = 0, hi = 0;
        for(int r = 0; r < NRANKS; r++) if(board[r]) { n++; hi = r; }
        return (n >= 4 ? 0 : n == 3 ? 1 : 2) * 7 + group[hi];
      }

      // A board of upcards (indices 2 .. 2+nup-1 of a player's cards): group of the highest card x paired -> 0..13
      static int board_class14(const uint8_t * cards, int nup) {
        int hi = 0;
        std::array<uint8_t, NRANKS> cnt{};
        bool paired = false;
        for(int k = 2; k < 2 + nup; k++) { const int r = rank(cards[k]); hi = std::max(hi, r); paired = paired or cnt[r]++ > 0; }
        static const int group[13] = {0, 0, 0, 0, 0, 1, 2, 3, 4, 4, 5, 5, 6};   // A-5, 6, 7, 8, 9-T, J-Q, K
        return group[hi] * 2 + (paired ? 1 : 0);
      }
      static int pot_level(float c) {
        static const float limits[POT_LEVELS - 1] = {1.0f, 2.0f, 3.5f, 5.5f, 8.5f, 13.0f};
        int l = 0;
        while(l < POT_LEVELS - 1 and c > limits[l] + 1e-4f) l++;
        return l;
      }

      // The best (lowest) showing hand acts first; equal boards: the player who did not bring in
      int first_to_act(const State & s) const {
        const int nup = upcards(s.street);
        auto key = [&](int pl) {
          std::array<int, NRANKS> cnt{};
          int maxc = 0;
          for(int k = 2; k < 2 + nup; k++) maxc = std::max(maxc, ++cnt[rank(s.card[7 * pl + k])]);
          int distinct = 0;
          for(int c : cnt) distinct += c > 0;
          // category (pairs are worse), then the ranks from the most repeated / highest down
          long long v = (nup - distinct) * 10 + maxc;
          for(int c = 4; c >= 1; c--) for(int r = NRANKS - 1; r >= 0; r--) if(cnt[r] == c) v = v * 14 + r + 1;
          for(int k = distinct; k < 4; k++) v *= 14;   // same number of digits for every board
          return v;
        };
        const long long k0 = key(0), k1 = key(1);
        if(k0 != k1) return k0 < k1 ? 0 : 1;
        return 1 - s.bring_in;
      }

      // The layout of the information-set numbers (for exporting the strategy, e.g. to the strategy explorer)
      struct Layout { size_t n3, nl, lines3; std::array<size_t, 9> start; };   // start[street]: first information set of the street; start[8] = total
      Layout layout() const { return {n3, nl, lines3, start_of}; }
      const EquityTable4v2 & equity4() const { return E4; }
      const LateEquityTable & late_equity() const { return EL; }
      int bucket4(const std::array<int, NRANKS> & own4, const std::array<int, NRANKS> & opp2) const {
        const float e = E4(EquityTable4v2::index4(own4), EquityTable4v2::index2(opp2));
        return std::min(nbuckets4 - 1, std::max(0, int(e * float(nbuckets4))));
      }
      int late_bucket(int street, int own_shape, int board_shape) const {
        const float e = EL(street, own_shape, board_shape);
        return std::min(ab.late_buckets - 1, std::max(0, int(e * float(ab.late_buckets))));
      }

    private:
      RazzFullParams p;
      const EquityTable4v2 & E4;
      const LateEquityTable & EL;
      RazzAbstraction ab;
      int nbuckets4;
      StreetGraph third, later;
      size_t n3 = 0, nl = 0, lines3 = 0, size3 = 0, size4 = 0;
      std::array<size_t, 9> start_of{};
      int pair_index[NRANKS][NRANKS];
  };
}

#endif
