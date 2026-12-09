// cfr_razz_full: heads-up limit razz, betting on every street (3rd to 7th), solved with Monte Carlo CFR.
//
//   cfr_razz_full solve    [--iterations 100000000] [--out razz.mccfr] [--resume] [--report 10000000] [--threads T]
//                          [--prune-after 5000000] [--prune-threshold -300] [--discount-interval 0 --discount-until 0 (-1: always)] [--no-prune-from-street 8] [--report-deals 1000000] [--minutes M]
//   cfr_razz_full evaluate [--strategy razz.mccfr] [--br-iterations 20000000] [--deals 20000000]
//   cfr_razz_full compare  --strategy a.mccfr --vs b.mccfr [--vs-abstraction v2] [--deals 20000000]
//   cfr_razz_full br       [--strategy razz.mccfr] [--br-abstraction v2] [--rounds 3] [--samples 50000000] [--eval-deals 20000000]
//   cfr_razz_full query    [--strategy razz.mccfr] --down A3 --up 2 --opp-up K [--bring-in me|opp]
//                          [--line "i C c | b c"]   (with --up "2 5 7" --opp-up "K 9 Q" for later streets; 7th: --down A34)
//   cfr_razz_full export   [--strategy razz.mccfr] [--out razz_third_street.json]   (for the third-street charts in web/)
//   cfr_razz_full export-explorer [--strategy razz.mccfr] [--dir web/data/strategy]   (for the explorer and trainer in web/)
//   cfr_razz_full play     [--strategy razz.mccfr] [--hands N] [--seed S] [--resolve-from 5|6|8] [--iterations5 25] [--iterations6 120]
//   cfr_razz_full selfplay [--strategy razz.mccfr] [--hands N] [--seed S] [--resolve-from 5|6|8]
//     the bot: the blueprint on 3rd/4th street, fifth street solved on the fly (RazzSubgame5.h), sixth and seventh
//     street solved on the fly (RazzSubgame6.h); --resolve-from 6: from sixth street only; 8: the blueprint only
//
// Game options: --ante 0.2 --bring-in-amount 0.3 --small-bet 1 --big-bet 2 --cap 4 --abstraction v2|v1|v3|v4 (default v2) [--buckets N]
//               --equity4 data/razz4_equity.bin --late-equity data/razz_late_equity.bin
// Actions: i bring-in, C complete, k check, b bet, c call, f fold, r raise. Amounts are in small bets.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "MCCFR.h"
#include "RazzFullMCCFR.h"
#include "BestResponse.h"
#include "RazzResolve.h"

using RAZZ::RANK_CHARS;
using Game = RAZZ::RazzFullGame;
using Solver = MCCFR::Solver<Game>;

namespace {
  const char * STREET_NAMES[8] = {"", "", "", "Third street", "Fourth street", "Fifth street", "Sixth street", "Seventh street"};

  std::string get(const std::map<std::string, std::string> & o, const std::string & k, const std::string & def) {
    auto it = o.find(k);
    return it == o.end() ? def : it->second;
  }
  std::map<std::string, std::string> parse(int argc, char ** argv) {
    std::map<std::string, std::string> opt;
    for(int i = 2; i < argc; i++) {
      std::string a = argv[i];
      if(a.rfind("--", 0) != 0) throw std::runtime_error("Unexpected argument " + a);
      a = a.substr(2);
      if(a == "resume") { opt[a] = "1"; continue; }
      if(i + 1 >= argc) throw std::runtime_error("Missing value for --" + a);
      opt[a] = argv[++i];
    }
    return opt;
  }
  std::vector<int> ranks_of(const std::string & s) {
    const std::string ranks = RANK_CHARS;
    std::vector<int> r;
    for(char c : s) {
      if(c == ' ' or c == ',') continue;
      auto i = ranks.find(char(std::toupper(c)));
      if(i == std::string::npos) throw std::runtime_error(std::string("Unknown rank ") + c);
      r.push_back(int(i));
    }
    return r;
  }
  std::string fmt(double x, int prec = 2) { std::ostringstream s; s << std::fixed << std::setprecision(prec) << x; return s.str(); }
  std::string action_name(char a) {
    switch(a) {
      case 'i': return "bring-in"; case 'C': return "complete"; case 'k': return "check"; case 'b': return "bet";
      case 'c': return "call"; case 'f': return "fold"; case 'r': return "raise";
    }
    return "?";
  }
  std::string card_string(int c) { return std::string{RANK_CHARS[c % 13], "shcd"[c / 13]}; }

  // A state where P0 holds `down` (2 or 3 ranks) and `up` (1-4 ranks) and P1 shows `oup`; all other cards are
  // filled in. Equal third-street upcards: suits make `bring_in` bring in.
  Game::State make_state(const Game & g, const std::vector<int> & down, const std::vector<int> & up, const std::vector<int> & oup, int bring_in) {
    if(up.empty() or up.size() > 4 or oup.size() != up.size() or down.size() < 2 or down.size() > 3) throw std::runtime_error("bad number of cards");
    std::vector<int> taken;
    auto take = [&](int r, int preferred_suit = -1) {
      for(int k = 0; k < 4; k++) {
        const int suit = preferred_suit >= 0 ? (preferred_suit + k) % 4 : k;
        const int c = suit * 13 + r;
        if(std::find(taken.begin(), taken.end(), c) == taken.end()) { taken.push_back(c); return c; }
      }
      throw std::runtime_error(std::string("More than four ") + RANK_CHARS[r] + "s");
    };
    Game::State s;
    std::fill(s.card.begin(), s.card.end(), uint8_t(255));
    // suits: s=0 h=1 c=2 d=3; strength spades > hearts > diamonds > clubs
    if(up[0] == oup[0]) { s.card[2] = uint8_t(take(up[0], bring_in == 0 ? 0 : 2)); s.card[9] = uint8_t(take(oup[0], bring_in == 0 ? 2 : 0)); }
    else { s.card[2] = uint8_t(take(up[0])); s.card[9] = uint8_t(take(oup[0])); }
    s.card[0] = uint8_t(take(down[0])); s.card[1] = uint8_t(take(down[1]));
    if(down.size() > 2) s.card[6] = uint8_t(take(down[2]));
    for(size_t k = 1; k < up.size() and k < 4; k++) s.card[2 + k] = uint8_t(take(up[k]));
    for(size_t k = 1; k < oup.size() and k < 4; k++) s.card[9 + k] = uint8_t(take(oup[k]));
    int next = 0;
    for(auto & c : s.card) if(c == 255) {
      while(std::find(taken.begin(), taken.end(), next) != taken.end()) next++;
      taken.push_back(next);
      c = uint8_t(next);
    }
    g.start(s);
    return s;
  }

  int apply_char(const Game & g, Game::State & s, char a) {
    for(int k = 0; k < g.num_actions(s); k++) if(g.action_char(s, k) == a) { g.apply(s, k); return k; }
    throw std::runtime_error(std::string("Action '") + a + "' (" + action_name(a) + ") is not possible here");
  }

  // Prints P0's strategy at every decision of the current street reachable from s
  void print_street(const Game & g, const Solver & solver, const Game::State & s, const std::string & seq, int street, double reach) {
    if(g.is_terminal(s) or s.street != street) return;
    const int na = g.num_actions(s);
    std::vector<double> st(na, 1.0);
    if(g.current_player(s) == 0) {
      st = solver.average_strategy(g.infoset(s), na);
      std::cout << "    " << std::left << std::setw(26) << (seq.empty() ? "(first action)" : seq) << std::right;
      for(int a = 0; a < na; a++) std::cout << "  " << action_name(g.action_char(s, a)) << " " << fmt(100 * st[a], 0) << "%";
      if(solver.visits(g.infoset(s)) == 0) std::cout << "   (never visited in training)";
      else if(reach < 1e-3) std::cout << "   (not reached with this hand)";
      std::cout << "\n";
    }
    for(int a = 0; a < na; a++) {
      Game::State c = s;
      g.apply(c, a);
      print_street(g, solver, c, seq + (seq.empty() ? "" : " ") + action_name(g.action_char(s, a)), street, reach * st[a]);
    }
  }

  int sample(const std::vector<double> & p, std::mt19937_64 & rng) {
    std::uniform_real_distribution<double> u(0, 1);
    double x = u(rng), acc = 0;
    for(size_t a = 0; a < p.size(); a++) { acc += p[a]; if(x < acc) return int(a); }
    return int(p.size()) - 1;
  }

  std::string show_hand(const Game::State & s, int pl, int street, bool hidden) {
    std::string out = "(";
    const uint8_t * c = &s.card[7 * pl];
    out += hidden ? "-- --" : card_string(c[0]) + " " + card_string(c[1]);
    out += ")";
    for(int k = 2; k < 2 + Game::upcards(std::min(street, 7)); k++) out += " " + card_string(c[k]);
    if(street >= 7) out += hidden ? " (--)" : " (" + card_string(c[6]) + ")";
    return out;
  }

  // Plays one hand; human = 0 (P0 is a person) or -1 (both seats bot)
  // The bot plays the blueprint on 3rd and 4th street and the on-the-fly solutions from 5th (or 6th) street on
  double play_hand(const Game & game, RAZZ::Resolver & resolver, std::mt19937_64 & rng, int human) {
    Game::State s = game.deal(rng);
    resolver.reset();
    int street = 0;
    while(not game.is_terminal(s)) {
      if(s.street != street) {
        street = s.street;
        std::cout << STREET_NAMES[street] << ":  " << (human == 0 ? "You" : "P0") << ": " << show_hand(s, 0, street, false) << "    "
                  << (human == 0 ? "Bot" : "P1") << ": " << show_hand(s, 1, street, human == 0) << "    pot " << fmt(s.c[0] + s.c[1]) << "\n";
        if(street >= resolver.from_street and street <= 6) {
          resolver.strategy(s);   // starts the solve for this street
          if(not resolver.last_solve.empty()) std::cout << "  (" << resolver.last_solve << " in " << fmt(resolver.last_solve_seconds, 1) << " s)\n";
        }
      }
      const int na = game.num_actions(s), pl = game.current_player(s);
      int a;
      if(pl == human) {
        std::cout << "  Your action:";
        for(int k = 0; k < na; k++) std::cout << "  " << k + 1 << ") " << action_name(game.action_char(s, k));
        std::cout << "  > " << std::flush;
        std::string line;
        if(not std::getline(std::cin, line)) { std::cout << "\n"; std::exit(0); }
        a = std::atoi(line.c_str()) - 1;
        if(a < 0 or a >= na) { std::cout << "  Choose 1-" << na << "\n"; continue; }
      } else {
        a = sample(resolver.strategy(s), rng);
        std::cout << "  " << (human == 0 ? "Bot" : (pl == 0 ? "P0" : "P1")) << ": " << action_name(game.action_char(s, a)) << "\n";
      }
      resolver.record(s, a);
      game.apply(s, a);
    }
    const double u = game.utility(s, 0);
    const std::string me = human == 0 ? "You" : "P0", bot = human == 0 ? "The bot" : "P1";
    if(s.folder >= 0) std::cout << (s.folder == 0 ? me : bot) << " folds: " << (u >= 0 ? "+" : "") << fmt(u) << " for " << me << "\n";
    else {
      std::cout << "Showdown:\n  " << me << ": " << show_hand(s, 0, 8, false) << "\n  " << (human == 0 ? "Bot" : "P1") << ": " << show_hand(s, 1, 8, false) << "\n  "
                << (u > 0 ? me + " wins " : (u < 0 ? bot + " wins " : "Split ")) << "(" << (u >= 0 ? "+" : "") << fmt(u) << " for " << me << ")\n";
    }
    return u;
  }

  // Third-street strategy of every hand, as JSON for the third-street charts in web/.
  // For each spot (your upcard, the opponent's upcard, who brings in) and each of your decision points:
  // for the 91 down-card pairs (ranks a <= b, in order), the action probabilities and how often you get there
  // with that hand (your own actions only), in per mille; -1 = never visited in training.
  void export_third(const Game & g, const Solver & solver, std::ostream & out) {
    const auto & graph = g.graph(3);
    out << "{\"game\":\"" << g.name() << "\",\"iterations\":" << solver.iterations() << ",\"ranks\":\"" << RANK_CHARS << "\",\"nodes\":[";
    for(size_t n = 0; n < graph.nodes.size(); n++)
      out << (n ? "," : "") << "{\"seq\":\"" << graph.sequence[n] << "\",\"actor\":" << graph.nodes[n].actor << ",\"actions\":\"" << graph.nodes[n].actions << "\"}";
    out << "],\"spots\":{";
    bool first_spot = true;
    for(int u = 0; u < 13; u++) for(int o = 0; o < 13; o++) for(int bi = 0; bi < 2; bi++) {
      if(u != o and bi != (u > o ? 0 : 1)) continue;
      // node -> per hand: probabilities and reach
      std::map<int, std::vector<int>> probs, reach;
      int hand = 0;
      for(int a = 0; a < 13; a++) for(int b = a; b < 13; b++, hand++) {
        Game::State s0 = make_state(g, {a, b}, {u}, {o}, bi);
        std::function<void(const Game::State &, double)> walk = [&](const Game::State & s, double r) {
          if(g.is_terminal(s) or s.street != 3) return;
          const int na = g.num_actions(s);
          std::vector<double> st(na, 1.0);
          if(g.current_player(s) == 0) {
            const size_t I = g.infoset(s);
            st = solver.average_strategy(I, na);
            auto & P = probs[s.node];
            auto & R = reach[s.node];
            if(P.empty()) { P.assign(91 * na, 0); R.assign(91, 0); }
            for(int k = 0; k < na; k++) P[hand * na + k] = int(std::lround(1000 * st[k]));
            R[hand] = solver.visits(I) == 0 ? -1 : int(std::lround(1000 * r));
          }
          for(int k = 0; k < na; k++) {
            Game::State c = s;
            g.apply(c, k);
            walk(c, g.current_player(s) == 0 ? r * st[k] : r);
          }
        };
        walk(s0, 1.0);
      }
      out << (first_spot ? "" : ",") << "\"" << u << "," << o << "," << bi << "\":{";
      first_spot = false;
      bool first_node = true;
      for(auto & [n, P] : probs) {
        out << (first_node ? "" : ",") << "\"" << n << "\":{\"p\":[";
        first_node = false;
        for(size_t k = 0; k < P.size(); k++) out << (k ? "," : "") << P[k];
        out << "],\"r\":[";
        for(size_t k = 0; k < reach[n].size(); k++) out << (k ? "," : "") << reach[n][k];
        out << "]}";
      }
      out << "}";
    }
    out << "}}\n";
  }

  // Everything the pages in web/ (explorer, trainer) need to follow a hand street by street:
  // the betting graphs, the information-set layout, the card-abstraction tables and the average strategy.
  //   manifest.json  game, stakes, graphs, layout
  //   bucket4.bin    uint8 [i4 * 91 + i2]: fourth-street bucket; i4 / i2 number the sorted 4 / 2 rank multisets
  //                  in lexicographic order (2 ranks: the usual pair order a <= b)
  //   late.bin       uint8 [(street - 5) * 845 * 676 + own_shape * 676 + board_shape]: 5th-7th street bucket
  //   s3.bin .. s7.bin  uint8, 3 per information set of that street: the action probabilities x 250
  //                  (255 in the first byte: never visited in training)
  void write_bytes(const std::string & path, const std::vector<uint8_t> & b) {
    std::ofstream out(path, std::ios::binary);
    if(not out) throw std::runtime_error("Cannot write " + path);
    out.write(reinterpret_cast<const char *>(b.data()), std::streamsize(b.size()));
  }
  void export_explorer(const Game & g, const Solver & solver, const std::string & dir) {
    std::filesystem::create_directories(dir);
    const auto L = g.layout();
    const auto & P = g.params();
    // Graphs
    auto graph_json = [](const RAZZ::StreetGraph & gr) {
      std::ostringstream o;
      o << "{\"nodes\":[";
      for(size_t n = 0; n < gr.nodes.size(); n++) {
        o << (n ? "," : "") << "{\"actor\":" << gr.nodes[n].actor << ",\"actions\":\"" << gr.nodes[n].actions << "\",\"seq\":\"" << gr.sequence[n] << "\",\"next\":[";
        for(size_t k = 0; k < gr.nodes[n].next.size(); k++) o << (k ? "," : "") << gr.nodes[n].next[k];
        o << "]}";
      }
      o << "],\"lines\":{";
      bool first = true;
      for(auto & [seq, id] : gr.line_id) { o << (first ? "" : ",") << "\"" << seq << "\":" << id; first = false; }
      o << "}}";
      return o.str();
    };
    {
      std::ofstream m(dir + "/manifest.json");
      m << "{\"format\":1,\"game\":\"" << g.name() << "\",\"iterations\":" << solver.iterations()
        << ",\"params\":{\"ante\":" << P.ante << ",\"bring_in\":" << P.bring_in << ",\"small_bet\":" << P.small_bet << ",\"big_bet\":" << P.big_bet << ",\"cap\":" << P.cap << "}"
        << ",\"layout\":{\"n3\":" << L.n3 << ",\"nl\":" << L.nl << ",\"lines3\":" << L.lines3 << ",\"start\":[" << L.start[3] << "," << L.start[4] << ","
        << L.start[5] << "," << L.start[6] << "," << L.start[7] << "," << L.start[8] << "],\"buckets4\":" << g.abstraction().buckets4
        << ",\"opp_boards4\":" << g.abstraction().opp_boards4 << ",\"late_buckets\":" << g.abstraction().late_buckets << ",\"late_features\":" << (g.abstraction().late_features ? "true" : "false") << ",\"classes7\":" << (g.abstraction().classes7 ? "true" : "false")
        << ",\"board_classes\":" << Game::BOARD_CLASSES << ",\"pot_levels\":" << Game::POT_LEVELS << "}"
        << ",\"graphs\":{\"third\":" << graph_json(g.graph(3)) << ",\"later\":" << graph_json(g.graph(4)) << "}}\n";
    }
    // Fourth-street buckets
    std::vector<std::array<int, 13>> m4, m2;
    std::function<void(std::vector<int> &, int, int, std::vector<std::array<int, 13>> &)> multisets = [&](std::vector<int> & cur, int from, int k, std::vector<std::array<int, 13>> & out) {
      if(int(cur.size()) == k) { std::array<int, 13> c{}; for(int r : cur) c[r]++; out.push_back(c); return; }
      for(int r = from; r < 13; r++) {
        if(std::count(cur.begin(), cur.end(), r) >= 4) continue;
        cur.push_back(r); multisets(cur, r, k, out); cur.pop_back();
      }
    };
    { std::vector<int> cur; multisets(cur, 0, 4, m4); }
    { std::vector<int> cur; multisets(cur, 0, 2, m2); }
    std::vector<uint8_t> b4(m4.size() * m2.size());
    for(size_t i = 0; i < m4.size(); i++) for(size_t j = 0; j < m2.size(); j++) b4[i * m2.size() + j] = uint8_t(g.bucket4(m4[i], m2[j]));
    write_bytes(dir + "/bucket4.bin", b4);
    // Late-street buckets
    const size_t NO = RAZZ::LowShape::NOWN, NB = RAZZ::LowShape::NBOARD;
    std::vector<uint8_t> bl(3 * NO * NB);
    for(int st = 5; st <= 7; st++) for(size_t o = 0; o < NO; o++) for(size_t b = 0; b < NB; b++)
      bl[(st - 5) * NO * NB + o * NB + b] = uint8_t(g.late_bucket(st, int(o), int(b)));
    write_bytes(dir + "/late.bin", bl);
    // Strategy per street
    for(int st = 3; st <= 7; st++) {
      const size_t begin = L.start[st], end = L.start[st + 1];
      const auto & gr = g.graph(st);
      const size_t nn = gr.nodes.size();
      std::vector<uint8_t> b((end - begin) * 3, 0);
      for(size_t I = begin; I < end; I++) {
        const int na = int(gr.nodes[(I - begin) % nn].actions.size());
        uint8_t * out = &b[(I - begin) * 3];
        if(solver.visits(I) == 0) { out[0] = 255; continue; }
        const auto p = solver.average_strategy(I, na);
        for(int a = 0; a < na; a++) out[a] = uint8_t(std::lround(250 * p[a]));
      }
      write_bytes(dir + "/s" + std::to_string(st) + ".bin", b);
    }
  }
}

int main(int argc, char ** argv) {
  if(argc < 2) {
    std::cerr << "Usage:\n"
                 "  cfr_razz_full solve    [--iterations 100000000] [--out razz.mccfr] [--resume] [--report 10000000] [--threads T]\n"
                 "                         [--prune-after 5000000] [--prune-threshold -300] [--discount-interval 0 --discount-until 0 (-1: always)] [--no-prune-from-street 8] [--report-deals 1000000] [--minutes M]\n"
                 "  cfr_razz_full evaluate [--strategy razz.mccfr] [--br-iterations 20000000] [--deals 20000000]\n"
                 "  cfr_razz_full compare  --strategy a.mccfr --vs b.mccfr [--vs-abstraction v2] [--deals 20000000]\n"
                 "  cfr_razz_full br       [--strategy razz.mccfr] [--br-abstraction v2] [--rounds 3] [--samples 50000000] [--eval-deals 20000000]\n"
                 "  cfr_razz_full query    [--strategy razz.mccfr] --down A3 --up 2 --opp-up K [--bring-in me|opp] [--line \"i C c | b c\"]\n"
                 "                         later streets: --up \"2 5 7\" --opp-up \"K 9 Q\"; seventh street: --down A34\n"
                 "  cfr_razz_full export   [--strategy razz.mccfr] [--out razz_third_street.json]   (for the third-street charts in web/)\n"
                 "  cfr_razz_full export-explorer [--strategy razz.mccfr] [--dir web/data/strategy]   (for the explorer and trainer in web/)\n"
                 "  cfr_razz_full play     [--strategy razz.mccfr] [--hands N] [--seed S] [--resolve-from 5|6|8] [--iterations5 25] [--iterations6 120]\n"
                 "  cfr_razz_full selfplay [--strategy razz.mccfr] [--hands N] [--seed S] [--resolve-from 5|6|8]\n"
                 "Game options: --ante 0.2 --bring-in-amount 0.3 --small-bet 1 --big-bet 2 --cap 4 --abstraction v2|v1|v3|v4 (default v2) [--buckets N]\n"
                 "              --equity4 data/razz4_equity.bin --late-equity data/razz_late_equity.bin\n"
                 "Actions: i bring-in, C complete, k check, b bet, c call, f fold, r raise; streets separated by |\n";
    return 1;
  }
  try {
    const std::string cmd = argv[1];
    const auto opt = parse(argc, argv);
    RAZZ::RazzFullParams params;
    params.ante = std::stod(get(opt, "ante", "0.2"));
    params.bring_in = std::stod(get(opt, "bring-in-amount", "0.3"));
    params.small_bet = std::stod(get(opt, "small-bet", "1"));
    params.big_bet = std::stod(get(opt, "big-bet", "2"));
    params.cap = std::stoi(get(opt, "cap", "4"));
    const auto equity4 = RAZZ::EquityTable4v2::LoadOrCompute(get(opt, "equity4", "data/razz4_equity.bin"));
    const auto late = RAZZ::LateEquityTable::LoadOrCompute(get(opt, "late-equity", "data/razz_late_equity.bin"));
    auto abstraction = RAZZ::RazzAbstraction::named(get(opt, "abstraction", "v2"));
    if(opt.count("buckets")) abstraction.buckets4 = std::stoi(get(opt, "buckets", "20"));
    Game game(params, equity4, late, abstraction);
    Solver solver(game);
    const int threads = std::stoi(get(opt, "threads", "0"));
    const std::string file = get(opt, cmd == "solve" ? "out" : "strategy", "razz.mccfr");

    if(cmd == "solve") {
      if(opt.count("resume")) { solver.load(file); std::cout << "Resuming from " << file << " (" << solver.iterations() << " iterations)\n"; }
      const int64_t iterations = std::stoll(get(opt, "iterations", "100000000"));
      const int64_t report = std::stoll(get(opt, "report", "10000000"));
      solver.prune_after = std::stoll(get(opt, "prune-after", "5000000"));
      solver.prune_threshold = std::stof(get(opt, "prune-threshold", "-300"));
      solver.discount_interval = std::stoll(get(opt, "discount-interval", "0"));
      solver.discount_until = std::stoll(get(opt, "discount-until", "0"));
      const int no_prune_from = std::stoi(get(opt, "no-prune-from-street", "8"));
      if(no_prune_from <= 7) solver.prune_allowed = [no_prune_from](const Game::State & s) { return s.street < no_prune_from; };
      std::cout << game.name() << ": " << game.num_infosets() << " information sets\n";
      const int64_t report_deals = std::stoll(get(opt, "report-deals", "1000000"));
      const double max_minutes = std::stod(get(opt, "minutes", "0"));   // stop after this much training time (0: no limit)
      double train_seconds = 0;
      for(int64_t done = 0; done < iterations and (max_minutes <= 0 or train_seconds < 60 * max_minutes); ) {
        int64_t step = std::min(report, iterations - done);
        if(max_minutes > 0) {   // do not overrun the time limit by much: estimate the rate from the iterations so far
          const int64_t left = train_seconds > 0 ? int64_t(double(done) / train_seconds * (60 * max_minutes - train_seconds)) + 1 : 1000000;
          step = std::min(step, std::max<int64_t>(left, 1000000));
        }
        const auto t0 = std::chrono::steady_clock::now();
        solver.iterate(step, threads);
        train_seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        done += step;
        std::cout << "  iteration " << std::setw(11) << solver.iterations() << ": " << fmt(train_seconds, 0) << " s of training ("
                  << fmt(double(done) / train_seconds / 1000, 0) << "k iterations/s)";
        if(report_deals > 0) {
          auto [v, e] = Solver::evaluate(game, solver, solver, report_deals, threads, 3, true);
          std::cout << ", self-play value for P0 " << fmt(v, 4) << " +- " << fmt(e, 4);
        }
        std::cout << "\n" << std::flush;
        solver.save(file);
      }
      std::cout << "Saved the strategy to " << file << "\n";
    }
    else if(cmd == "evaluate") {
      solver.load(file);
      const int64_t brn = std::stoll(get(opt, "br-iterations", "20000000")), deals = std::stoll(get(opt, "deals", "20000000"));
      std::cout << game.name() << "\n  " << solver.iterations() << " iterations\n  training best responses (" << brn << " iterations each) ...\n" << std::flush;
      const auto e = solver.approximate_exploitability(brn, deals, threads, 7, true);
      std::cout << "  self-play value for P0:   " << fmt(e.value, 4) << " +- " << fmt(e.value_error, 4) << " small bets per hand (about 0: the game is symmetric)\n"
                << "  best response gain vs P1: " << fmt(e.gain_vs_p1, 4) << " +- " << fmt(e.gain_error, 4) << "\n"
                << "  best response gain vs P0: " << fmt(e.gain_vs_p0, 4) << " +- " << fmt(e.gain_error, 4) << "\n"
                << "  exploitability >=         " << fmt(e.lower_bound(), 4) << " small bets per hand"
                << " (a lower bound: the best responses are trained by sampling and use the same card abstraction)\n";
    }
    else if(cmd == "compare") {
      // Head-to-head; the other strategy may use another abstraction (--vs-abstraction)
      solver.load(file);
      auto other_ab = RAZZ::RazzAbstraction::named(get(opt, "vs-abstraction", get(opt, "abstraction", "v2")));
      Game other_game(params, equity4, late, other_ab);
      Solver other(other_game);
      other.load(get(opt, "vs", ""));
      const bool same = other_game.name() == game.name();
      using SP = MCCFR::StatePolicies<Game>;
      SP::Policy mine = [&](const Game::State & s, int na, double * out) { solver.average_strategy(game.infoset(s), na, out); };
      SP::Policy theirs = [&](const Game::State & s, int na, double * out) { other.average_strategy(same ? other_game.infoset(s) : other_game.infoset_fresh(s), na, out); };
      const int64_t deals = std::stoll(get(opt, "deals", "20000000"));
      auto [a, ea] = SP::evaluate(game, mine, theirs, deals, threads, 11);   // file as P0
      auto [b, eb] = SP::evaluate(game, theirs, mine, deals, threads, 11);   // file as P1
      const double gain = 0.5 * (a - b);
      std::cout << file << " (" << game.abstraction().describe() << ", " << solver.iterations() << " iterations) vs " << get(opt, "vs", "")
                << " (" << other_ab.describe() << ", " << other.iterations() << " iterations):\n"
                << "  " << (gain >= 0 ? "+" : "") << fmt(gain, 4) << " +- " << fmt(0.5 * std::sqrt(ea * ea + eb * eb), 4) << " small bets per hand for " << file << "\n";
    }
    else if(cmd == "br") {
      // Monte Carlo best response (policy iteration; BestResponse.h): a lower bound on the exploitability.
      // --br-abstraction: the information the best response uses (default: the strategy's own abstraction)
      solver.load(file);
      auto br_ab = RAZZ::RazzAbstraction::named(get(opt, "br-abstraction", get(opt, "abstraction", "v2")));
      Game br_game(params, equity4, late, br_ab);
      const bool same = br_game.name() == game.name();
      const int rounds = std::stoi(get(opt, "rounds", "3"));
      const int64_t samples = std::stoll(get(opt, "samples", "50000000")), eval_deals = std::stoll(get(opt, "eval-deals", "20000000"));
      using SP = MCCFR::StatePolicies<Game>;
      SP::Policy sigma = [&](const Game::State & s, int na, double * out) { solver.average_strategy(game.infoset(s), na, out); };
      std::cout << game.name() << ", " << solver.iterations() << " iterations\n  best response with " << br_ab.describe() << ": "
                << rounds << " rounds of " << samples << " sampled hands, gains measured on " << eval_deals << " fresh hands\n" << std::flush;
      double total = 0, total_err2 = 0;
      std::vector<double> breakdown(45, 0.0);
      for(int pl = 0; pl < 2; pl++) {
        MCCFR::MonteCarloBR<Game> mc(game, pl, sigma, [&](const Game::State & s) { return same ? br_game.infoset(s) : br_game.infoset_fresh(s); }, br_game.num_infosets(), 3);
        mc.z = std::stod(get(opt, "z", "2"));
        // Where the gain comes from: street x your low cards (A-8, different ranks) x what the responder does instead
        mc.num_categories = 5 * 3 * 3;
        mc.category = [&](const Game::State & s, int a) {
          const int pl = game.current_player(s), known = std::min<int>(s.street, 7);
          std::array<int, 13> c{};
          for(int k = 0; k < known; k++) c[s.card[7 * pl + k] % 13]++;
          int lows = 0;
          for(int r = 0; r <= 7; r++) lows += c[r] > 0;
          const int type = lows >= 5 ? 0 : lows == 4 ? 1 : 2;
          const char ch = game.action_char(s, a);
          const int kind = (ch == 'C' or ch == 'b' or ch == 'r') ? 0 : ch == 'f' ? 2 : 1;
          return ((s.street - 3) * 3 + type) * 3 + kind;
        };
        MCCFR::MonteCarloBR<Game>::Round r;
        for(int k = 0; k < rounds; k++) {
          const auto t0 = std::chrono::steady_clock::now();
          r = mc.round(samples, eval_deals, threads, uint64_t(100 * pl + k + 1));
          std::cout << "  best response as player " << pl << ", round " << k + 1 << ": gain " << fmt(r.gain, 4) << " +- " << fmt(r.gain_error, 4)
                    << " small bets/hand (" << r.deviations << " information sets changed, " << fmt(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), 0) << " s)\n" << std::flush;
        }
        total += r.gain / 2; total_err2 += r.gain_error * r.gain_error / 4;
        for(size_t c = 0; c < r.by_category.size(); c++) breakdown[c] += r.by_category[c] / 2;
      }
      std::cout << "  exploitability >= " << fmt(total, 4) << " +- " << fmt(std::sqrt(total_err2), 4) << " small bets per hand\n";
      // Breakdown (average of the two seats, last round)
      std::vector<int> order(45);
      for(int k = 0; k < 45; k++) order[k] = k;
      std::sort(order.begin(), order.end(), [&](int x, int y) { return breakdown[x] > breakdown[y]; });
      static const char * TYPE[3] = {"made low (5+ cards A-8)", "4 low cards", "3 or fewer low cards"};
      static const char * KIND[3] = {"bets/raises instead", "checks/calls instead", "folds instead"};
      std::cout << "  where the gain comes from (street, the responder's hand, what it does differently):\n";
      for(int k : order) {
        if(breakdown[k] < 0.02 * total) break;
        std::cout << "    " << std::setw(6) << fmt(breakdown[k], 4) << "  " << std::setw(3) << fmt(100 * breakdown[k] / total, 0) << "%  "
                  << STREET_NAMES[3 + k / 9] << ", " << TYPE[(k / 3) % 3] << ", " << KIND[k % 3] << "\n";
      }
    }
    else if(cmd == "export") {
      solver.load(file);
      const std::string out_path = get(opt, "out", "razz_third_street.json");
      std::ofstream out(out_path);
      if(not out) throw std::runtime_error("Cannot write " + out_path);
      export_third(game, solver, out);
      std::cout << "Wrote the third-street strategy to " << out_path << " (for web/: web/data/third_street.json, then gzip and web/src/build.py)\n";
    }
    else if(cmd == "export-explorer") {
      solver.load(file);
      const std::string dir = get(opt, "dir", "web/data/strategy");
      export_explorer(game, solver, dir);
      std::cout << "Wrote the strategy explorer data to " << dir << "/ (for web/: web/data/strategy, then gzip and web/src/build.py)\n";
    }
    else if(cmd == "query") {
      solver.load(file);
      for(const char * k : {"down", "up", "opp-up"}) if(not opt.count(k)) throw std::runtime_error(std::string("query needs --") + k);
      const auto down = ranks_of(get(opt, "down", "")), up = ranks_of(get(opt, "up", "")), oup = ranks_of(get(opt, "opp-up", ""));
      if(up.empty() or up.size() > 4 or up.size() != oup.size()) throw std::runtime_error("--up and --opp-up need the same number (1-4) of upcards");
      const int street = up.size() == 4 and down.size() == 3 ? 7 : int(up.size()) + 2;
      if(down.size() != (street == 7 ? 3u : 2u)) throw std::runtime_error("--down needs two ranks (three on seventh street, e.g. A34)");
      const int bring_in = up[0] != oup[0] ? (up[0] > oup[0] ? 0 : 1) : (get(opt, "bring-in", "me") == "me" ? 0 : 1);
      Game::State s = make_state(game, down, up, oup, bring_in);
      // the betting on earlier streets
      std::istringstream acts(get(opt, "line", ""));
      std::string a, history;
      while(acts >> a) {
        if(a == "|") { if(not history.empty()) history += " |"; continue; }
        apply_char(game, s, a[0]);
        history += " " + action_name(a[0]);
      }
      if(game.is_terminal(s)) throw std::runtime_error("the line ends the hand");
      if(s.street != street) throw std::runtime_error("--line reaches " + std::string(STREET_NAMES[s.street]) + ", but the cards given are for "
                                                      + STREET_NAMES[street] + " (give complete lines for the earlier streets, separated by |)");
      std::cout << game.name() << "\n" << STREET_NAMES[street] << ".  You: " << show_hand(s, 0, street, false) << "   Opponent: " << show_hand(s, 1, street, true)
                << "\n  " << (s.bring_in == 0 ? "you brought in" : "the opponent brought in");
      if(street > 3) std::cout << "; " << (s.first == 0 ? "you act first" : "the opponent acts first") << "; pot " << fmt(s.c[0] + s.c[1]);
      if(not history.empty()) std::cout << "\n  betting so far:" << history;
      std::cout << "\n" << (street == 3 ? "  (exact information sets)\n" : "  (abstracted information sets)\n");
      print_street(game, solver, s, "", street, 1.0);
    }
    else if(cmd == "play" or cmd == "selfplay") {
      solver.load(file);
      RAZZ::Resolver resolver(game, solver);
      resolver.from_street = std::stoi(get(opt, "resolve-from", "5"));
      resolver.iterations5 = std::stoi(get(opt, "iterations5", "25"));
      resolver.iterations6 = std::stoi(get(opt, "iterations6", "120"));
      if(opt.count("threads") and threads > 0) resolver.threads = threads;
      const int hands = std::stoi(get(opt, "hands", "10"));
      std::mt19937_64 rng(std::stoull(get(opt, "seed", std::to_string(std::random_device{}()))));
      double total = 0;
      std::cout << game.name() << "\n" << (cmd == "play" ? "You are P0, the bot plays the MCCFR strategy." : "The strategy plays both seats.")
                << " Amounts in small bets.\n";
      for(int hand = 1; hand <= hands; hand++) {
        std::cout << "\n=== Hand " << hand << " ===\n";
        total += play_hand(game, resolver, rng, cmd == "play" ? 0 : -1);
        std::cout << "Total after " << hand << " hands: " << (total >= 0 ? "+" : "") << fmt(total) << " for " << (cmd == "play" ? "you" : "P0") << "\n";
      }
    }
    else throw std::runtime_error("Unknown command " + cmd + " (solve, evaluate, br, compare, query, export, export-explorer, play or selfplay)");
  } catch(std::exception & e) {
    std::cerr << "Error: " << e.what() << "\n";
    return 1;
  }
  return 0;
}
